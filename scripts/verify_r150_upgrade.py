"""Rehearse the exact personal beta upgrade on isolated portable hosts."""
import importlib
import json
import os
import subprocess
import tempfile
from pathlib import Path

upgrade = importlib.import_module("host-discogger-upgrade")
pkg = upgrade.package_host
root = Path(os.environ["RUNNER_TEMP"]).resolve()
old_hash = "02cd6046a80e18a79ba9646da8f82397d63a242ac0d91cf4eb857d1c9485fced"
old_dll = {"Win32":"19a06f3cad0559843a5263cdebc8135cdc360ca7c5583744da75eeab6115704a",
           "x64":"06070d19ad78f0bbc50b3780ac836f0fe31e447c33ced7b9f9cc6c4194378ea0"}
source = root / "discogger-download"
records = json.loads((source / "records.json").read_text())
pkg.require(len(records)==2 and {r["architecture"] for r in records}==set(old_dll), "missing host")
for r in records:
    arch = r["architecture"]
    old = pkg.unpack(root/"PREVIOUS.zip",old_hash,old_dll[arch],r["database_sha256"],arch)
    new = pkg.unpack(source/r["file"],r["package_sha256"],r["dll_sha256"],r["database_sha256"],arch)
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        host = Path(tmp)/"host"
        pkg.no_host()
        subprocess.run([str(pkg.installer_path(root,arch)), "/S", f"/D={host}"], check=True, timeout=60)
        exe = host/"foobar2000.exe"
        pkg.require(pkg.pe_machine(exe)==upgrade.MACHINES[arch],"wrong host")
        (host/"portable_mode_enabled").touch(exist_ok=True)
        folders, dbs, mirrors = pkg.native_package_layout(host,arch)
        for db in dbs:
            db.parent.mkdir(exist_ok=True,parents=True)
        upgrade.exercise_upgrade(exe,folders,dbs,old,new,seed_mirrors=mirrors)
    print(arch,"R150_UPGRADE_R140_PASS",flush=True)
