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
old_hash = "acb3f40a8a8c2e5db1f053c0b9069b05092cf3f61ffcef5af94235ee31f99277"
old_dll = {"Win32":"6c3ea199a7123db0123558fc6d75c522614f8c9789752fa94be40aaff30d5173",
           "x64":"4e2fab56813945135f1b553de8dd5e7382416b3e19d1028cbd09d8e791f56e3e"}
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
    print(arch,"R159_UPGRADE_R150_PASS",flush=True)
