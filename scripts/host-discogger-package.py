"""Runner-local clean package startup/restart qualification, no user profiles or uploads."""
from contextlib import closing
import ctypes
import struct
import hashlib
import os
import re
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import time
import zipfile
from host_startup_guard import (wait_for_ready, startup_guard_selftest,
                                describe_native_window, is_main_title)
from host_package_layout import (native_package_layout, write_seed_mirrors, verify_seed_mirrors,
                                 seed_paths, layout_selftest)

MEMBERS = ("foo_discogger.dll", "foo_discogs_help.html", "titleformat_help.css", "foo_discogger.dll.db")
DB = MEMBERS[-1]
INSTALLERS = {
    "Win32": ("510579ab8eafc35076f8aba665081fcb32d3411bb272914b6d1badb1f0b7a236", "user-components"),
    "x64": ("96a88d75997dc5649e5396d14c314c2462d9df518c00334ba8b39aaaf2bd7d7d", "user-components-x64"),
}
SENTINEL = ("Discogger synthetic restart credit", None, "runner only", "%artist%")


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def installer_path(runner, arch, pins=INSTALLERS):
    require(arch in pins, "unknown installer architecture")
    expected_hash, _ = pins[arch]
    require(re.fullmatch(r"[0-9a-f]{64}", expected_hash) is not None, "invalid installer SHA-256 pin: " + arch)
    cache = runner / "foobar2000-verified-installer-v1"
    path = cache / f"{arch}-2.26.5-{expected_hash}.exe"
    require(path.is_file() and not path.is_symlink() and path.resolve(strict=True) == path.absolute(),
            "pinned host installer missing or linked: " + arch)
    require(digest(path.read_bytes()) == expected_hash, "pinned host installer hash mismatch: " + arch)
    return path


def verify_installer_cache():
    require(os.name == "nt" and os.environ.get("GITHUB_ACTIONS") == "true", "Windows runner only")
    runner = Path(os.environ["RUNNER_TEMP"]).resolve(strict=True)
    # The shared smoke action pins its own baseline. Stage the tested host
    # independently, verify bytes before publishing to the job-local cache.
    import urllib.request
    cache = runner / "foobar2000-verified-installer-v1"
    cache.mkdir(exist_ok=True)
    require(not cache.is_symlink() and cache.resolve(strict=True) == cache.absolute(), "unsafe host cache")
    for arch, (expected, _) in INSTALLERS.items():
        path = cache / f"{arch}-2.26.5-{expected}.exe"
        if not path.exists():
            suffix = "-x64" if arch == "x64" else ""
            url = f"https://www.foobar2000.org/files/foobar2000{suffix}_v2.26.5.exe"
            with urllib.request.urlopen(url, timeout=60) as response:
                body = response.read(64 * 1024 * 1024)
            require(digest(body) == expected, "host download hash mismatch")
            with path.open("xb") as output:
                output.write(body)
        installer_path(runner, arch)
        print(f"DISCOGGER_PACKAGE_INSTALLER_{arch}=PASS", flush=True)


X64_DLL = "x64/" + MEMBERS[0]


def unpack(path, expected_archive, expected_dll, expected_db, arch):
    require(arch in ("Win32", "x64"), "unsupported architecture")
    require(digest(path.read_bytes()) == expected_archive, "package hash mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.namelist() == [*MEMBERS, X64_DLL] and archive.testzip() is None, "invalid package inventory")
        data = {name: archive.read(name) for name in MEMBERS}
        alternate = archive.read(X64_DLL)
        require(data[MEMBERS[0]] and alternate and alternate != data[MEMBERS[0]], "missing or duplicate DLL")
        if arch == "x64":
            data[MEMBERS[0]] = alternate
    require(all(data.values()), "empty package member")
    require(digest(data[MEMBERS[0]]) == expected_dll and digest(data[DB]) == expected_db,
            "package member hash mismatch")
    return data


def materialize(folder, data):
    folder.mkdir(parents=True, exist_ok=False)
    for name in MEMBERS:
        with (folder / name).open("xb") as stream:
            stream.write(data[name])
        require((folder / name).read_bytes() == data[name], "package extraction readback mismatch")


def credit_rows(path):
    with closing(sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)) as db:
        require(db.execute("PRAGMA quick_check").fetchall() == [("ok",)], "profile SQLite integrity failure")
        return db.execute('SELECT id,name,tagtype,"desc",titleformat FROM def_credit ORDER BY id').fetchall()


def add_credit(path):
    with closing(sqlite3.connect(path)) as db:
        db.execute('INSERT INTO def_credit(name,tagtype,"desc",titleformat) VALUES(?,?,?,?)', SENTINEL)
        db.commit()
    rows = credit_rows(path)
    require(sum(tuple(row[1:]) == SENTINEL for row in rows) == 1, "synthetic credit was not persisted")
    return rows


def pe_machine(path):
    with path.open("rb") as stream:
        header = stream.read(64)
        require(len(header) == 64 and header[:2] == b"MZ", "invalid host DOS header")
        offset = struct.unpack_from("<I", header, 60)[0]
        require(64 <= offset <= path.stat().st_size - 6, "invalid host PE offset")
        stream.seek(offset)
        pe = stream.read(6)
        require(pe[:4] == b"PE\0\0", "invalid host PE header")
        return struct.unpack_from("<H", pe, 4)[0]


def ps(command):
    return subprocess.check_output(["pwsh", "-NoProfile", "-NonInteractive", "-Command",
        "$ErrorActionPreference='Stop'; " + command], text=True, timeout=20).strip().splitlines()


def process_ids(name, invoke=ps):
    require(re.fullmatch(r"[A-Za-z0-9_-]+", name) is not None, "invalid process name")
    # Get-Process -Name reports absence as a nonterminating error. Even with
    # SilentlyContinue the pwsh CLI can return exit 1. Enumerate successfully
    # first, then filter; an empty result is a valid observation, not an error.
    rows = invoke("Get-Process -ErrorAction Stop | Where-Object {$_.ProcessName -ieq '" + name +
                  "'} | ForEach-Object {$_.Id}; exit 0")
    require(all(row.isascii() and row.isdecimal() and int(row) > 0 for row in rows),
            "invalid process enumeration output")
    return rows


def require_process_absent(name, invoke=ps):
    require(not process_ids(name, invoke), "unrelated or surviving process: " + name)


def no_host():
    require_process_absent("foobar2000")


def process_guard_selftest():
    require(os.name == "nt" and os.environ.get("GITHUB_ACTIONS") == "true", "Windows runner only")
    no_host()  # No player should be running in this independent baseline job.
    require(process_ids("pwsh"), "current PowerShell process was not enumerated")
    try:
        require_process_absent("pwsh")
    except RuntimeError as exc:
        require(str(exc) == "unrelated or surviving process: pwsh", "unexpected process refusal")
    else:
        raise AssertionError("running process was not refused")
    try:
        ps("throw 'synthetic process enumeration failure'")
    except subprocess.CalledProcessError:
        pass
    else:
        raise AssertionError("real PowerShell command failure was suppressed")
    print("PASS: native Windows process guard distinguishes absence, presence and command failure")


def windows(pid):
    from ctypes import wintypes as w
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    callback_type = ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    user32.EnumWindows.argtypes = [callback_type, w.LPARAM]
    user32.EnumWindows.restype = w.BOOL
    user32.GetWindowThreadProcessId.argtypes = [w.HWND, ctypes.POINTER(w.DWORD)]
    user32.IsWindowVisible.argtypes = [w.HWND]
    user32.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, ctypes.c_int]
    user32.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, ctypes.c_int]
    user32.GetClassNameW.restype = ctypes.c_int
    result = []
    @callback_type
    def collect(hwnd, _):
        owner = w.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            title = ctypes.create_unicode_buffer(1024)
            user32.GetWindowTextW(hwnd, title, len(title))
            if title.value:
                result.append((hwnd, title.value))
            else:
                kind = ctypes.create_unicode_buffer(128)
                if user32.GetClassNameW(hwnd, kind, len(kind)) and kind.value == '#32770':
                    result.append((hwnd, '<untitled dialog>'))
        return True
    require(user32.EnumWindows(collect, 0), "native window enumeration failed")
    return result


def close_window(hwnd):
    from ctypes import wintypes as w
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
    user32.PostMessageW.restype = w.BOOL
    require(user32.PostMessageW(hwnd, 0x0010, 0, 0), "could not close isolated host dialog")


def responsive(hwnd):
    from ctypes import wintypes as w
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.IsWindowEnabled.argtypes = [w.HWND]
    user32.IsWindowEnabled.restype = w.BOOL
    if not user32.IsWindowEnabled(hwnd):
        return False
    result = ctypes.c_size_t()
    user32.SendMessageTimeoutW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM, w.UINT, w.UINT, ctypes.POINTER(ctypes.c_size_t)]
    user32.SendMessageTimeoutW.restype = w.LPARAM
    return bool(user32.SendMessageTimeoutW(hwnd, 0, 0, 0, 2, 3000, ctypes.byref(result)))


def verified_loaded_module(modules, folders, expected_dll):
    require(len(modules) == 1, "missing or duplicate loaded Discogger DLL")
    module = Path(modules[0]).resolve(strict=True)
    allowed_modules = [(p / MEMBERS[0]).resolve(strict=True) for p in folders]
    require(module in allowed_modules, "host loaded DLL outside extracted package")
    require(module.is_file() and digest(module.read_bytes()) == expected_dll,
            "loaded package DLL hash mismatch")
    return allowed_modules.index(module)


def observed_database(databases):
    present = []
    for path in databases:
        require(not path.is_symlink(), "linked portable profile database")
        if path.exists():
            require(path.is_file() and path.resolve(strict=True) == path.absolute(),
                    "invalid portable profile database location")
            present.append(path)
    require(len(present) <= 1, "ambiguous portable profile database")
    return present[0] if present else None


def wait_for_startup(proc, databases, expect_error, timeout=50, *, allow_setup=True):
    return wait_for_ready(proc, databases, expect_error, windows=windows,
                          close_window=close_window, responsive=responsive,
                          observed_database=observed_database, timeout=timeout,
                          allow_setup=allow_setup)


def startup_wait_selftest():
    # Exercise the original wait loop with deterministic OS/clock boundaries.
    # Actual Win32/x64 foobar startup is separately required by package CI.
    from unittest.mock import patch
    database = Path("synthetic-profile") / DB
    main = [(10, "foobar2000")]
    chooser = (11, "Quick Appearance Setup")
    init_error = (12, "foo_discogger initialization")
    cases = 0

    def scenario(view, *, expected=None, expect_error=False, responsive_now=lambda t: True,
                 db_now=lambda t: database, exit_at=None, minimum=2):
        nonlocal cases
        class Clock:
            now = 0.0
            def monotonic(self):
                return self.now
            def sleep(self, duration):
                self.now += duration
        clock = Clock()
        class Process:
            pid = 123
            def poll(self):
                return 1 if exit_at is not None and clock.now >= exit_at else None
        closed = []
        def list_windows(pid):
            require(pid == 123, "foreign process enumerated")
            return view(clock.now)
        def close(hwnd):
            require(hwnd in (11, 12), "unrelated window closed")
            closed.append(hwnd)
        replacements = dict(windows=list_windows, close_window=close,
                            responsive=lambda hwnd: responsive_now(clock.now),
                            observed_database=lambda _: db_now(clock.now))
        with patch.dict(globals(), replacements), patch.object(time, "monotonic", clock.monotonic), patch.object(time, "sleep", clock.sleep):
            try:
                actual = wait_for_startup(Process(), [database], expect_error, timeout=12)
            except RuntimeError as exc:
                require(expected is not None and str(exc) == expected, "unexpected startup refusal: " + str(exc))
            else:
                require(expected is None and actual == database and clock.now >= minimum, "premature startup success")
        cases += 1
        return closed

    scenario(lambda t: main)
    # Both reproduce the real bug: a responsive main window/DB underneath
    # setup must not pass after the old fixed two-second sleep.
    require(scenario(lambda t: main + [chooser] if t < 4 else main, minimum=6), "chooser not dismissed")
    require(scenario(lambda t: main + [chooser] if 1 <= t < 4 else main, minimum=6), "late chooser not dismissed")
    scenario(lambda t: main + [chooser] if t < 1 or 2 <= t < 4 else main, minimum=6)
    scenario(lambda t: main + [chooser], expected="appearance setup still blocks native host")
    scenario(lambda t: main + [chooser, chooser], expected="ambiguous appearance setup dialog")
    scenario(lambda t: main + [init_error], expected="unexpected Discogger initialization error")
    require(scenario(lambda t: main + [init_error] if t < 1 else main, expect_error=True, minimum=3) == [12], "initialization error dismissal changed")
    scenario(lambda t: main, expect_error=True, expected="expected native startup state not observed")
    scenario(lambda t: main + [init_error, init_error], expected="ambiguous initialization dialog")
    scenario(lambda t: [(13, "foobar2000 has crashed")], expected="native host crash dialog")
    scenario(lambda t: main, exit_at=1, expected="native host exited during startup")
    scenario(lambda t: main, responsive_now=lambda t: False, expected="expected native startup state not observed")
    scenario(lambda t: main, db_now=lambda t: None, expected="expected native startup state not observed")
    scenario(lambda t: main, db_now=lambda t: database if t < 1 else Path("other-profile") / DB,
             expected="profile database location changed during startup")
    print(f"PASS: original package startup wait loop ({cases} delayed-modal/ready/fail-closed cases)")
    startup_guard_selftest()


def start_and_check(exe, folders, databases, expected_dll, expect_error=False, *, inspect=None):
    no_host()
    require(inspect is None or not expect_error, "cannot inspect expected-error host")
    prior_database = observed_database(databases)
    if expect_error:
        require(prior_database is not None, "missing damaged database fixture")
    proc = subprocess.Popen([str(exe)], cwd=exe.parent)
    try:
        installed = wait_for_startup(proc, databases, expect_error)
        modules = ps(f"(Get-Process -Id {proc.pid}).Modules | Where-Object {{$_.ModuleName -ieq 'foo_discogger.dll'}} | ForEach-Object {{$_.FileName}}")
        # foobar2000 may load a module from the installation root while its
        # SDK profile API resolves configuration into the profile subdirectory.
        # Verify the two independently, then keep the observed DB identity stable.
        module_index = verified_loaded_module(modules, folders, expected_dll)
        require(installed is not None, "missing portable profile database")
        require(prior_database is None or installed == prior_database, "profile database relocated")
        print(f"DISCOGGER_PACKAGE_LAYOUT module_root={module_index} database_root={databases.index(installed)} expected_error={expect_error}", flush=True)
        if inspect is not None:
            # The module inventory query can overlap a late host startup dialog.
            # Require a second continuous modal-free interval at the GUI boundary.
            require(wait_for_startup(proc, databases, False, timeout=15, allow_setup=False) == installed,
                    "profile changed before native mapping inspection")
            try:
                inspect(proc)
            except Exception:
                # A popup may arrive after readiness; preserve the original
                # refusal and capture only bounded static runner-owned text.
                try:
                    pending = [(hwnd, title) for hwnd, title in windows(proc.pid) if not is_main_title(title)]
                    for hwnd, title in pending[:4]:
                        print("DISCOGGER_MAPPING_WINDOW_DIAGNOSTIC " + describe_native_window(proc.pid, hwnd, title), flush=True)
                except Exception as diagnostic_error:
                    print("DISCOGGER_MAPPING_WINDOW_DIAGNOSTIC unavailable: " + type(diagnostic_error).__name__, flush=True)
                raise
            require(proc.poll() is None, "native host exited during mapping inspection")
            modules = ps(f"(Get-Process -Id {proc.pid}).Modules | Where-Object {{$_.ModuleName -ieq 'foo_discogger.dll'}} | ForEach-Object {{$_.FileName}}")
            require(verified_loaded_module(modules, folders, expected_dll) == module_index, "native mapping inspection changed module identity")
            require(observed_database(databases) == installed, "native mapping inspection changed profile identity")
            require(wait_for_startup(proc, databases, False, timeout=15, allow_setup=False) == installed,
                    "profile changed after native mapping inspection")
        subprocess.run([str(exe), "/exit"], cwd=exe.parent, check=True, timeout=20)
        require(proc.wait(timeout=25) == 0, "native host did not shut down cleanly")
        no_host()
        require(observed_database(databases) == installed, "profile database location changed during shutdown")
        return installed
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=10)


def exercise_profile(exe, folders, databases, data, dll_hash, start=start_and_check, *, seed_mirrors=()):
    seeds = seed_paths(folders, seed_mirrors, data)
    with tempfile.TemporaryDirectory(dir=exe.parent.parent) as fixture:
        source = Path(fixture) / DB
        source.write_bytes(data[DB])
        original_rows = credit_rows(source)
    print("DISCOGGER_PACKAGE_STAGE=first_start", flush=True)
    profile = start(exe, folders, databases, dll_hash)
    require(credit_rows(profile) == original_rows, "first-start credit definitions differ from package")
    custom_rows = add_credit(profile)
    # A reinstall/restart must not need the bundled seed when a valid profile exists.
    for seed in seeds:
        seed.unlink()
    print("DISCOGGER_PACKAGE_STAGE=restart_without_seed", flush=True)
    require(start(exe, folders, databases, dll_hash) == profile, "profile location changed")
    require(credit_rows(profile) == custom_rows, "existing credit definitions lost on restart")
    for seed in seeds:
        with seed.open('xb') as stream:
            stream.write(data[DB])
    verify_seed_mirrors(seed_mirrors, data)
    # Simulate a missing database after a previous successful config initialization.
    # Only the disposable fixture is removed; this does not restore lost user data.
    profile.unlink()
    print("DISCOGGER_PACKAGE_STAGE=missing_database_recovery", flush=True)
    require(start(exe, folders, databases, dll_hash) == profile, "database recovery failed")
    require(credit_rows(profile) == original_rows, "recovered database differs from package seed")
    # Corrupt profile must be refused and left untouched, not silently replaced.
    damaged = b"synthetic invalid database"
    profile.write_bytes(damaged)
    print("DISCOGGER_PACKAGE_STAGE=damaged_database_refusal", flush=True)
    require(start(exe, folders, databases, dll_hash, expect_error=True) == profile,
            "damaged database location changed")
    require(profile.read_bytes() == damaged, "damaged existing database overwritten")
    for folder in folders:
        require(all((folder / n).read_bytes() == data[n] for n in MEMBERS), "extracted package member changed")
    verify_seed_mirrors(seed_mirrors, data)


def qualify_host(arch, package, archive_hash, dll_hash, db_hash):
    require(os.name == "nt" and os.environ.get("GITHUB_ACTIONS") == "true", "Windows runner only")
    require(not any(os.environ.get(key) for key in ("DISCOGS_OAUTH_ACCESS_TOKEN", "DISCOGS_OAUTH_TOKEN_SECRET", "DISCOGGER_QA_MEDIA_DIR")),
            "clean package host must not inherit live or QA state")
    runner = Path(os.environ["RUNNER_TEMP"]).resolve(strict=True)
    require(package.resolve(strict=True).is_relative_to(runner), "package outside runner temporary directory")
    data = unpack(package, archive_hash, dll_hash, db_hash, arch)
    installer = installer_path(runner, arch)
    no_host()
    with tempfile.TemporaryDirectory(prefix="discogger-clean-package-host-", dir=runner) as temp:
        host = Path(temp) / "host"
        subprocess.run([str(installer), "/S", f"/D={host}"], check=True, timeout=60)
        exe = host / "foobar2000.exe"
        require(exe.is_file(), "official host executable missing")
        require(pe_machine(exe) == (0x14C if arch == "Win32" else 0x8664), "wrong native host architecture")
        (host / "portable_mode_enabled").touch(exist_ok=True)
        folders, databases, seed_mirrors = native_package_layout(host, arch)
        for p in databases:
            p.parent.mkdir(parents=True, exist_ok=True)
            require(not p.exists(), "fresh host already contains Discogger database")
        for folder in folders:
            materialize(folder, data)
        write_seed_mirrors(seed_mirrors, data)
        exercise_profile(exe, folders, databases, data, dll_hash, seed_mirrors=seed_mirrors)
    print(f"DISCOGGER_CLEAN_PACKAGE_PROFILE_{arch}=PASS first_start restart_preservation missing_db_recovery corrupt_db_refusal")


def selftest():
    startup_wait_selftest()
    layout_selftest()
    # Synthetic cache fixtures: no installer downloads or executions.
    for arch, (sha, _) in INSTALLERS.items():
        require(re.fullmatch(r"[0-9a-f]{64}", sha) is not None, "invalid production installer pin: " + arch)
    with tempfile.TemporaryDirectory() as temp:
        runner = Path(temp).resolve()
        cache = runner / "foobar2000-verified-installer-v1"
        cache.mkdir()
        payloads = {arch: arch.encode("ascii") for arch in INSTALLERS}
        pins = {arch: (digest(data), INSTALLERS[arch][1]) for arch, data in payloads.items()}
        def rejects_installer(arch, selected, message):
            try:
                installer_path(runner, arch, selected)
            except RuntimeError as exc:
                require(message in str(exc), "unexpected installer rejection")
            else:
                raise AssertionError("unsafe installer accepted")
        for arch, (sha, directory) in pins.items():
            path = cache / f"{arch}-2.26.5-{sha}.exe"
            rejects_installer(arch, pins, "missing or linked")
            path.write_bytes(payloads[arch])
            assert installer_path(runner, arch, pins) == path
            path.write_bytes(b"corrupt")
            rejects_installer(arch, pins, "hash mismatch")
            path.write_bytes(payloads[arch])
            for malformed in (sha[:-1], sha + "c", "g" * 64):
                rejects_installer(arch, {arch: (malformed, directory)}, "invalid installer SHA-256")
            rejects_installer(arch, {arch: ("0" * 64, directory)}, "missing or linked")
        rejects_installer("unknown", pins, "unknown installer architecture")
    def absent(command):
        assert "Get-Process -ErrorAction Stop | Where-Object" in command
        assert "Get-Process -Name" not in command and "'foobar2000'" in command
        return []
    require_process_absent("foobar2000", absent)
    assert process_ids("foobar2000", lambda _: ["123", "456"]) == ["123", "456"]
    for result in (["123"], ["0"], ["not-a-pid"], ["-1"], ["１２３"]):
        try:
            require_process_absent("foobar2000", lambda _: result)
        except RuntimeError:
            pass
        else:
            raise AssertionError("present or invalid process evidence accepted")
    def failed_query(command):
        raise subprocess.CalledProcessError(1, command)
    try:
        require_process_absent("foobar2000", failed_query)
    except subprocess.CalledProcessError:
        pass
    else:
        raise AssertionError("failed process enumeration treated as absence")
    try:
        process_ids("bad';exit 0", lambda _: [])
    except RuntimeError:
        pass
    else:
        raise AssertionError("invalid process name accepted")
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        db = root / DB
        with closing(sqlite3.connect(db)) as conn:
            conn.execute('CREATE TABLE def_credit(id INTEGER PRIMARY KEY, name TEXT, tagtype TEXT, "desc" TEXT, titleformat TEXT)')
            conn.execute("INSERT INTO def_credit VALUES(1,'seed',NULL,NULL,'x')")
            conn.commit()
        original = credit_rows(db)
        data = {name: (db.read_bytes() if name == DB else name.encode()) for name in MEMBERS}
        package = root / "fixture.fb2k-component"
        def write_archive(entries):
            with zipfile.ZipFile(package, "w") as archive:
                for name, value in entries:
                    archive.writestr(name, value)
        entries64 = [*data.items(), (X64_DLL, b"native64")]
        write_archive(entries64)
        expected = (digest(package.read_bytes()), digest(data[MEMBERS[0]]), digest(data[DB]))
        assert unpack(package, *expected, "Win32") == data
        assert unpack(package, expected[0], digest(b"native64"), expected[2], "x64") == {**data, MEMBERS[0]: b"native64"}
        materialize(root / "extracted", data)
        assert all((root / "extracted" / n).read_bytes() == data[n] for n in MEMBERS)
        def rejects(args, arch="Win32"):
            try:
                unpack(package, *args, arch)
            except RuntimeError:
                return
            raise AssertionError("unsafe archive accepted")
        rejects(expected, "x64")
        rejects(expected, "arm64")
        for i in range(3):
            bad = list(expected)
            bad[i] = "0" * 64
            rejects(bad)
        for entries in (list(data.items()), entries64[:-2] + entries64[-1:], entries64 + [("../unexpected", b"x")],
                        [*data.items(), (X64_DLL, data[MEMBERS[0]])],
                        [(n, b"" if n == DB else b) for n, b in entries64]):
            write_archive(entries)
            rejects((digest(package.read_bytes()), *expected[1:]))
        pe = root / "host.exe"
        image = bytearray(512)
        image[:2] = b"MZ"
        struct.pack_into("<I", image, 60, 128)
        image[128:132] = b"PE\0\0"
        struct.pack_into("<H", image, 132, 0x8664)
        pe.write_bytes(image)
        assert pe_machine(pe) == 0x8664
        image[128] = 0
        pe.write_bytes(image)
        try:
            pe_machine(pe)
        except RuntimeError:
            pass
        else:
            raise AssertionError("corrupt host PE accepted")
        custom = add_credit(db)
        assert custom != original and credit_rows(db) == custom
        assert credit_rows(root / "extracted" / DB) == original
        # Module and profile roots are independent, including crossed layouts.
        layout = root / "layout"
        roots = (layout, layout / "profile")
        folders = [p / "user-components" / "foo_discogger" for p in roots]
        databases = [p / "configuration" / DB for p in roots]
        for folder in folders:
            materialize(folder, data)
        for path in databases:
            path.parent.mkdir(parents=True)
        def rejects_layout(action):
            try:
                action()
            except RuntimeError:
                return
            raise AssertionError("unsafe module or database evidence accepted")
        assert observed_database(databases) is None
        for i in range(2):
            databases[i].write_bytes(data[DB])
            for j in range(2):
                assert verified_loaded_module([str(folders[j] / MEMBERS[0])], folders, expected[1]) == j
                assert observed_database(databases) == databases[i]
            databases[1-i].write_bytes(data[DB])
            rejects_layout(lambda: observed_database(databases))
            for path in databases:
                path.unlink()
        outside = root / MEMBERS[0]
        outside.write_bytes(data[MEMBERS[0]])
        rejects_layout(lambda: verified_loaded_module([str(outside)], folders, expected[1]))
        rejects_layout(lambda: verified_loaded_module([], folders, expected[1]))
        rejects_layout(lambda: verified_loaded_module([str(folders[0] / MEMBERS[0])] * 2, folders, expected[1]))
        rejects_layout(lambda: verified_loaded_module([str(folders[0] / MEMBERS[0])], folders, "0" * 64))
        databases[0].mkdir()
        rejects_layout(lambda: observed_database(databases))
        databases[0].rmdir()
        # Exercise the actual sequence on SQLite files with a fake host boundary.
        # This is not a Windows or foobar2000 execution.
        def fixture_cycle(label, overwrite=False, repair_corrupt=False, single=False):
            cycle = root / label
            host = cycle / "host"
            host.mkdir(parents=True)
            mirrors = []
            if single:
                folders, databases, mirrors = native_package_layout(host, "Win32")
            else:
                folders = [host / "user-components" / "foo_discogger"]
                databases = [host / "configuration" / DB]
            for db in databases:
                db.parent.mkdir(parents=True, exist_ok=True)
            materialize(folders[0], data)
            write_seed_mirrors(mirrors, data)
            observed = []
            def fake_start(exe, dirs, dbs, dll_hash, expect_error=False):
                assert exe == host / "foobar2000.exe" and dirs == folders and dbs == databases
                assert dll_hash == expected[1]
                destination, source = (dbs[1], mirrors[0] / DB) if single else (dbs[0], dirs[0] / DB)
                require(len(list(host.rglob(MEMBERS[0]))) == 1, "duplicate simulated package DLL")
                observed.append((destination.exists(), source.exists(), expect_error))
                if expect_error:
                    assert destination.read_bytes() == b"synthetic invalid database"
                    if repair_corrupt:
                        destination.write_bytes(source.read_bytes())
                    return destination
                if not destination.exists():
                    destination.write_bytes(source.read_bytes())
                elif overwrite:
                    destination.write_bytes(data[DB])
                return destination
            exercise_profile(host / "foobar2000.exe", folders, databases, data, expected[1], start=fake_start, seed_mirrors=mirrors)
            assert observed == [(False, True, False), (True, False, False),
                                (False, True, False), (True, True, True)]
        fixture_cycle("positive-cycle")
        fixture_cycle("single-archive-crossed-profile", single=True)
        for name, changes in (("reset-profile", {"overwrite": True}),
                              ("replace-damaged", {"repair_corrupt": True}),
                              ("single-reset", {"overwrite": True, "single": True}),
                              ("single-replace-damaged", {"repair_corrupt": True, "single": True})):
            try:
                fixture_cycle(name, **changes)
            except RuntimeError:
                pass
            else:
                raise AssertionError("unsafe profile behavior passed")
    print("PASS: exact archive extraction, hash/inventory rejection, SQLite preservation and synthetic startup sequence/mutation checks")


if __name__ == "__main__":
    if sys.argv[1:] == ["--selftest"]:
        selftest()
    elif sys.argv[1:] == ["--process-selftest"]:
        process_guard_selftest()
    elif sys.argv[1:] == ["--verify-installer-cache"]:
        verify_installer_cache()
    else:
        require(len(sys.argv) == 6 and sys.argv[1] in INSTALLERS, "expected architecture, package, archive/DLL/database hashes")
        qualify_host(sys.argv[1], Path(sys.argv[2]), *sys.argv[3:])
