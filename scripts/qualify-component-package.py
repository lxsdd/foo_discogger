"""Runner-local install-package qualification; never uploads or retains packages."""
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import zipfile

MACHINES = {"Win32": 0x14C, "x64": 0x8664}
MEMBERS = ("foo_discogger.dll", "foo_discogs_help.html", "titleformat_help.css")
MARKERS = (b"DISCOGGER_QA_RUNNER", b"DISCOGGER_QA_MEDIA_DIR", b"DISCOGGER_NATIVE_JSON_ROLLBACK_QA")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def require(ok, message):
    if not ok:
        raise ValueError(message)


def qualify(root, component, manifest, sha, scratch):
    require(re.fullmatch(r"[0-9a-f]{40}", sha) is not None, "invalid source SHA")
    require(isinstance(manifest, list) and len(manifest) == 2, "expected two architecture records")
    records = {row["architecture"]: row for row in manifest}
    require(set(records) == set(MACHINES), "missing or duplicate architecture")
    help_files = {name: (root / name).read_bytes() for name in MEMBERS[1:]}
    require(all(help_files.values()), "empty help resource")
    results = []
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
        contents = {MEMBERS[0]: dll, **help_files}
        name = "foo_discogger_mod_" + ("x86" if arch == "Win32" else "x64") + ".fb2k-component"
        path = scratch / name
        with zipfile.ZipFile(path, "x", compression=zipfile.ZIP_STORED) as archive:
            for member in MEMBERS:
                archive.writestr(zipfile.ZipInfo(member, (1980, 1, 1, 0, 0, 0)), contents[member])
        with zipfile.ZipFile(path, "r") as archive:
            require(archive.namelist() == list(MEMBERS) and archive.testzip() is None, "invalid archive members/CRC")
            require(all(archive.read(member) == contents[member] for member in MEMBERS), "archive readback mismatch")
        results.append({"architecture": arch, "file": name, "source_sha": sha,
                        "dll_sha256": digest(dll), "package_sha256": digest(path.read_bytes())})
    return results


def selftest():
    sha = "a" * 40
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        component = root / "component"
        records = []
        for name in MEMBERS[1:]:
            (root / name).write_bytes(b"synthetic help")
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
        (root / MEMBERS[1]).write_bytes(b"")
        rejects(records)
    print("PASS: deterministic package/readback, source, architecture, hash, non-QA and resource rejection")


def main():
    if sys.argv[1:] == ["--selftest"]:
        selftest()
        return
    require(not sys.argv[1:] and os.environ.get("GITHUB_ACTIONS") == "true", "runner-only qualification")
    root = Path(__file__).resolve().parents[1]
    sha = os.environ["GITHUB_SHA"]
    require(subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip() == sha,
            "checkout differs from CI source")
    runner = Path(os.environ["RUNNER_TEMP"])
    component = runner / "discogger-sdk-probe" / "foobar2000" / "foo_discogger"
    manifest = json.loads((runner / "discogger-native-build-manifest.json").read_text(encoding="utf-8-sig"))
    with tempfile.TemporaryDirectory(prefix="discogger-package-qa-", dir=runner) as scratch:
        results = qualify(root, component, manifest, sha, Path(scratch))
    print(json.dumps(results, sort_keys=True))
    print("PASS: local archive layout and clean DLL readback; test packages removed, no distribution")


if __name__ == "__main__":
    main()
