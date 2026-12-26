"""Runner-local install-package qualification; never uploads or retains packages."""
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import re
import sqlite3
import struct
import subprocess
import sys
import tempfile
import zipfile

MACHINES = {"Win32": 0x14C, "x64": 0x8664}
DB_MEMBER = "foo_discogger.dll.db"
MEMBERS = ("foo_discogger.dll", "foo_discogs_help.html", "titleformat_help.css", DB_MEMBER)
DB_TABLES = {"credit_cat", "credit_cat_sub", "history_releases", "parsed_credit",
             "parsed_credit_det", "version", "def_credit", "credit"}
EMPTY_TABLES = ("history_releases", "parsed_credit", "parsed_credit_det")
MARKERS = (b"DISCOGGER_QA_RUNNER", b"DISCOGGER_QA_MEDIA_DIR", b"DISCOGGER_NATIVE_JSON_ROLLBACK_QA",
           b"DISCOGGER_NATIVE_PROFILE_MIGRATION_QA")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def require(ok, message):
    if not ok:
        raise ValueError(message)


def validate_database(path):
    # The source database is a pristine seed, not a user's profile database.
    # SQLite immutable mode must only be used on this static checkout/fixture.
    require(path.is_file() and not path.is_symlink(), "missing or linked database template")
    data = path.read_bytes()
    require(data.startswith(b"SQLite format 3\0"), "invalid database template signature")
    require(not any(Path(str(path) + suffix).exists() for suffix in ("-wal", "-shm", "-journal")),
            "database template has uncommitted sidecars")
    try:
        with closing(sqlite3.connect(path.resolve().as_uri() + "?mode=ro&immutable=1", uri=True)) as db:
            db.execute("PRAGMA trusted_schema=OFF")
            require(db.execute("PRAGMA quick_check").fetchall() == [("ok",)],
                    "database template integrity failure")
            tables = {name for (name,) in db.execute("SELECT name FROM sqlite_master WHERE type='table'")}
            require(DB_TABLES <= tables <= DB_TABLES | {"sqlite_sequence"},
                    "unexpected database template schema")
            for name in EMPTY_TABLES:
                require(db.execute(f"SELECT 1 FROM {name} LIMIT 1").fetchone() is None,
                        f"nonempty user-state table: {name}")
            for name in ("credit", "credit_cat", "def_credit", "version"):
                require(db.execute(f"SELECT 1 FROM {name} LIMIT 1").fetchone() is not None,
                        f"missing required seed data: {name}")
    except sqlite3.Error as exc:
        raise ValueError("unreadable SQLite database template") from exc
    require(path.read_bytes() == data, "database template changed during validation")
    return data


def qualify(root, component, manifest, sha, scratch):
    require(re.fullmatch(r"[0-9a-f]{40}", sha) is not None, "invalid source SHA")
    require(isinstance(manifest, list) and len(manifest) == 2, "expected two architecture records")
    records = {row["architecture"]: row for row in manifest}
    require(set(records) == set(MACHINES), "missing or duplicate architecture")
    if root.resolve() == Path(__file__).resolve().parents[1]:
        # Both the runner-only test and private download call this entry point.
        # Avoid checkout-dependent CRLF conversion of the shared resources.
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            resources = Path(tmp)
            for member in MEMBERS[1:]:
                (resources / member).write_bytes(subprocess.check_output(["git", "show", f"{sha}:{member}"], cwd=root))
            return build_archive(resources, component, records, sha, scratch)
    return build_archive(root, component, records, sha, scratch)


def build_archive(root, component, records, sha, scratch):
    help_files = {name: (root / name).read_bytes() for name in MEMBERS[1:-1]}
    require(all(help_files.values()), "empty help resource")
    help_files[DB_MEMBER] = validate_database(root / DB_MEMBER)
    results = []
    dlls = {}
    for arch, machine in MACHINES.items():
        row = records[arch]
        require(row["commit"] == sha and row["file"] == MEMBERS[0] and row.get("clean_nonqa") is True,
                "not an exact-source clean non-QA build")
        dll = (component / arch / "Release" / MEMBERS[0]).read_bytes()
        require(len(dll) == row["bytes"] and digest(dll) == row["sha256"], "DLL manifest mismatch")
        require(len(dll) >= 512 and dll[:2] == b"MZ", "invalid DOS header")
        pe = struct.unpack_from("<I", dll, 60)[0]
        require(64 <= pe <= len(dll) - 24 and dll[pe:pe+4] == b"PE\0\0", "invalid PE header")
        require(struct.unpack_from("<H", dll, pe + 4)[0] == machine, "incorrect PE machine")
        require(struct.unpack_from("<H", dll, pe + 22)[0] & 0x2000, "PE is not a DLL")
        require(not any(marker in dll or marker.decode().encode("utf-16le") in dll for marker in MARKERS),
                "runner-only marker in package input")
        dlls[arch] = dll

    contents = {MEMBERS[0]: dlls["Win32"], **help_files, "x64/" + MEMBERS[0]: dlls["x64"]}
    name = "foo_discogger_lxsdd_R114.fb2k-component"
    path = scratch / name
    with zipfile.ZipFile(path, "x", compression=zipfile.ZIP_STORED) as archive:
        for member, payload in contents.items():
            archive.writestr(zipfile.ZipInfo(member, (1980, 1, 1, 0, 0, 0)), payload)
    with zipfile.ZipFile(path, "r") as archive:
        require(archive.namelist() == list(contents) and archive.testzip() is None, "invalid archive members/CRC")
        require(all(archive.read(k) == v for k, v in contents.items()), "archive readback mismatch")
    package_hash = digest(path.read_bytes())
    for arch, dll in dlls.items():
        results.append({"architecture": arch, "file": name, "source_sha": sha,
                        "dll_sha256": digest(dll), "database_sha256": digest(help_files[DB_MEMBER]),
                        "package_sha256": package_hash})
    return results


def selftest():
    sha = "a" * 40
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        component = root / "component"
        records = []
        for name in MEMBERS[1:-1]:
            (root / name).write_bytes(b"synthetic help")
        database = root / DB_MEMBER
        def create_seed():
            database.unlink(missing_ok=True)
            with closing(sqlite3.connect(database)) as db:
                for name in sorted(DB_TABLES):
                    db.execute(f"CREATE TABLE {name} (id INTEGER PRIMARY KEY)")
                    if name not in EMPTY_TABLES:
                        db.execute(f"INSERT INTO {name} VALUES (1)")
                db.commit()
        create_seed()
        seed = database.read_bytes()
        for arch, machine in MACHINES.items():
            path = component / arch / "Release" / MEMBERS[0]
            path.parent.mkdir(parents=True)
            data = bytearray(512)
            data[:2] = b"MZ"
            struct.pack_into("<I", data, 60, 128)
            data[128:132] = b"PE\0\0"
            struct.pack_into("<H", data, 132, machine)
            struct.pack_into("<H", data, 150, 0x2000)
            path.write_bytes(data)
            records.append(dict(architecture=arch, commit=sha, file=MEMBERS[0], clean_nonqa=True,
                                sha256=digest(data), bytes=len(data)))
        def run(rows):
            with tempfile.TemporaryDirectory(dir=root) as scratch:
                return qualify(root, component, rows, sha, Path(scratch))
        require(run(records) == run(records), "package is not deterministic")
        require(database.read_bytes() == seed, "seed mutated by packaging")
        with tempfile.TemporaryDirectory(dir=root) as scratch:
            packages = qualify(root, component, records, sha, Path(scratch))
            require(len(packages) == 2 and len(list(Path(scratch).iterdir())) == 1, "expected one universal package")
            require(packages[0]["package_sha256"] == packages[1]["package_sha256"], "architecture package split")
            for package in packages:
                with zipfile.ZipFile(Path(scratch) / package["file"]) as archive:
                    slot = ("x64/" if package["architecture"] == "x64" else "") + MEMBERS[0]
                    require(digest(archive.read(slot)) == package["dll_sha256"], "incorrect DLL slot")
                    require(archive.read(DB_MEMBER) == seed, "database absent or changed in archive")
                require(package["database_sha256"] == digest(seed), "database hash mismatch")
        bad = [records[:1], [records[0], records[0]],
               [{**records[0], "commit": "b" * 40}, records[1]],
               [{**records[0], "clean_nonqa": False}, records[1]],
               [{**records[0], "sha256": "0" * 64}, records[1]]]
        def rejects(rows):
            try:
                run(rows)
            except ValueError:
                return
            raise AssertionError("unsafe package accepted")
        for rows in bad:
            rejects(rows)
        path = component / "Win32" / "Release" / MEMBERS[0]
        original = path.read_bytes()
        for offset, value in [(132, b"\x64\x86"), (150, b"\0\0"), (200, MARKERS[0]),
                              (200, MARKERS[1].decode().encode("utf-16le"))]:
            data = bytearray(original)
            data[offset:offset+len(value)] = value
            path.write_bytes(data)
            rejects([{**records[0], "sha256": digest(data)}, records[1]])
        path.write_bytes(original)
        database.unlink()
        rejects(records)
        database.write_bytes(b"not a SQLite database")
        rejects(records)
        database.write_bytes(b"SQLite format 3\0" + bytes(1024))
        rejects(records)
        for name in EMPTY_TABLES:
            create_seed()
            with closing(sqlite3.connect(database)) as db:
                db.execute(f"INSERT INTO {name} VALUES (42)")
                db.commit()
            rejects(records)
        create_seed()
        with closing(sqlite3.connect(database)) as db:
            db.execute("DROP TABLE def_credit")
            db.commit()
        rejects(records)
        create_seed()
        with closing(sqlite3.connect(database)) as db:
            db.execute("CREATE TABLE unexpected_private_state (id INTEGER)")
            db.commit()
        rejects(records)
        create_seed()
        with closing(sqlite3.connect(database)) as db:
            db.execute("DELETE FROM credit")
            db.commit()
        rejects(records)
        create_seed()
        sidecar = Path(str(database) + "-wal")
        sidecar.write_bytes(b"uncommitted")
        rejects(records)
        sidecar.unlink()
        require(run(records), "valid seed failed after rejection cases")
        (root / MEMBERS[1]).write_bytes(b"")
        rejects(records)
    print("PASS: deterministic package/readback, source, architecture, hash, non-QA, SQLite seed and resource rejection")


def main():
    if sys.argv[1:] == ["--selftest"]:
        selftest()
        return
    upgrade = sys.argv[1:] == ["--upgrade"]
    require((upgrade or not sys.argv[1:]) and os.environ.get("GITHUB_ACTIONS") == "true", "runner-only qualification")
    root = Path(__file__).resolve().parents[1]
    sha = os.environ.get("SOURCE_SHA", os.environ["GITHUB_SHA"])
    require(subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip() == sha,
            "checkout differs from CI source")
    runner = Path(os.environ["RUNNER_TEMP"])
    component = runner / "discogger-sdk-probe" / "foobar2000" / "foo_discogger"
    manifest = json.loads((runner / "discogger-native-build-manifest.json").read_text(encoding="utf-8-sig"))
    with tempfile.TemporaryDirectory(prefix="discogger-package-qa-", dir=runner) as scratch:
        results = qualify(root, component, manifest, sha, Path(scratch))
        # A private delivery must be byte-identical to the package under host test.
        if upgrade:
            delivery = runner / "discogger-download"
            if delivery.exists():
                require(digest((delivery / results[0]["file"]).read_bytes()) == results[0]["package_sha256"],
                        "download differs from qualified universal package")
        # Test the clean DLL and SQLite sidecar extracted from the universal archive,
        # before temporary package cleanup. No QA DLL or independently seeded DB.
        # Select the actual archive or the predecessor-to-mod host cycle.
        for record in results:
            subprocess.run([sys.executable, str(root / "scripts/host-discogger-upgrade.py") if upgrade else str(root / "scripts/host-discogger-package.py"),
                            record["architecture"], str(Path(scratch) / record["file"]),
                            record["package_sha256"], record["dll_sha256"], record["database_sha256"]],
                           check=True, timeout=600)
        if (upgrade and os.getenv("GITHUB_EVENT_NAME") == "workflow_dispatch"
                and os.getenv("GITHUB_REPOSITORY") == "lxsdd/foo_discogger"
                and os.getenv("GITHUB_REF") == "refs/heads/chat/discogger-product-development"
                and os.getenv("GITHUB_ACTOR") == "lxsdd" and not delivery.exists()):
            delivery.mkdir()
            payload = (Path(scratch) / results[0]["file"]).read_bytes()
            require(digest(payload) == results[0]["package_sha256"], "qualified archive changed")
            (delivery / results[0]["file"]).write_bytes(payload)
            (delivery / "records.json").write_text(json.dumps(results))
    print(json.dumps(results, sort_keys=True))
    if upgrade:
        print("PASS: actual two-binary database upgrade checks; test packages removed, no distribution")
    else:
        print("PASS: local archive layout, clean DLL readback and native package profile checks; test packages removed, no distribution")


if __name__ == "__main__":
    main()
