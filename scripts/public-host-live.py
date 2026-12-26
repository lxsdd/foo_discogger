"""Manual public-runner QA. Only fixed synthetic media on disposable hosts."""
import ctypes, hashlib, importlib, json, os, re, subprocess, sys, tempfile, time, wave
from pathlib import Path

def check(ok, label):
    if not ok:
        raise RuntimeError(label)

env = os.environ
token = env.pop("QA_DISC_TOKEN", "")
check(__debug__ and env.get("GITHUB_EVENT_NAME") == "workflow_dispatch"
      and env.get("GITHUB_REPOSITORY") == "lxsdd/foo_discogger"
      and env.get("GITHUB_REF") == "refs/heads/chat/discogger-product-development"
      and env.get("GITHUB_ACTOR") == "lxsdd"
      and env.get("GITHUB_SHA") == env.get("REVIEWED_SHA")
      and env.get("RUNNER_ENVIRONMENT") == "github-hosted", "unauthorized context")
import warnings
warnings.filterwarnings("ignore")
from pywinauto import Desktop
from pywinauto.timings import Timings
from mutagen.flac import FLAC
Timings.fast()
pkg = importlib.import_module("host-discogger-package")
root = Path(env["RUNNER_TEMP"])
user = ctypes.windll.user32
desktop = Desktop(backend="win32")
stage = "start"

def wait(label, probe, seconds=35):
    global stage
    stage = label
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        value = probe()
        if value:
            return value
        time.sleep(.2)
    raise TimeoutError(label)

def by_id(w, cid):
    return next((x for x in w.descendants() if x.control_id()==cid and x.is_visible()), None)

def press(w, cid):
    b = wait("enabled-"+str(cid), lambda: by_id(w,cid))
    wait("ready-"+str(cid), b.is_enabled)
    b.post_message(245)

def run(record):
    arch = record["architecture"]
    pkg.no_host()
    folder = Path(tempfile.mkdtemp(dir=root))
    home = folder / "host"
    exe = home / "foobar2000.exe"
    subprocess.run([pkg.installer_path(root,arch),"/S","/D="+str(home)],check=True,timeout=60)
    (home/"portable_mode_enabled").touch()
    components, dbs, mirrors = pkg.native_package_layout(home,arch)
    data = pkg.unpack(root/"discogger-download"/record["file"],record["package_sha256"],
                      record["dll_sha256"],record["database_sha256"],arch)
    for db in dbs:
        db.parent.mkdir(exist_ok=True,parents=True)
    for target in components:
        pkg.materialize(target,data)
    pkg.write_seed_mirrors(mirrors,data)
    media = folder/"probe.flac"
    import soundfile as sf
    with sf.SoundFile(media, "w", samplerate=44100, channels=1, subtype="PCM_16") as out:
        for _ in range(300):
            out.buffer_write(bytes(88200),dtype="int16")
    tags=FLAC(media)
    tags["title"]="Via Balearia"
    tags["artist"]="Estiva"
    tags["album"]="Via Balearia"
    tags["tracknumber"]="1"
    tags["discogger_probe"]="retain"
    tags.save()
    audio=tags.info.md5_signature
    original=pkg.digest(media.read_bytes())
    def windows():
        return desktop.windows(process=proc.pid,visible_only=True)
    def dialog(cid):
        return next((w for w in windows() if user.GetDlgItem(w.handle,cid)),None)
    def start():
        nonlocal proc
        proc=subprocess.Popen([exe],cwd=home)
        main=wait("startup",lambda:next((w for w in windows() if w.window_text().startswith("foobar2000 v")),None))
        time.sleep(2)
        return main
    def account(mode):
        subprocess.Popen([exe,"/config"],cwd=home)
        pref=wait("preferences",lambda:next((w for w in windows() if "Preferences" in w.window_text()),None))
        tree=wait("navigation",lambda:pref.descendants(class_name="SysTreeView32"))[0]
        def locate(nodes):
            for item in nodes:
                label=item.text().lower().strip()
                if label=="discogger":
                    return item
                if label in ("tools","tagging","components","advanced"):
                    item.expand()
                    found=locate(item.children())
                    if found:
                        return found
        wait("settings",lambda:locate(tree.roots())).select()
        tabs=wait("tabs",lambda:by_id(pref,1112))
        tabs.set_focus()
        tabs.type_keys("{END}",set_foreground=False)
        for _ in range(9):
            time.sleep(.35)
            if by_id(pref,1123):
                break
            tabs.type_keys("{RIGHT}",set_foreground=False)
        edit=wait("account",lambda:by_id(pref,1123))
        check(edit.style() & 32,"unmasked")
        if mode=="enter":
            edit.set_edit_text(token)
            time.sleep(.5)
        if mode=="outage":
            from r112_recheck import outage
            outage(exe,arch,lambda:press(pref,1090),lambda message:message in by_id(pref,931).window_text(),wait)
        elif mode in ("enter","saved"):
            press(pref,1090)
            wait("identity",lambda:"Discogs identity verified" in by_id(pref,931).window_text(),55)
        elif mode=="remove":
            press(pref,1125)
            wait("removal",lambda:"remove saved credentials" in by_id(pref,931).window_text())
        else:
            check("Paste your personal token" in by_id(pref,931).window_text(),"retained")
        next(b for b in pref.descendants(class_name="Button") if b.window_text().replace("&","").lower()=="ok" and b.is_visible()).post_message(245)
        wait("settings-close",lambda:not user.IsWindow(pref.handle))
        print(arch,mode,"PASS",flush=True)
    def close(w):
        w.post_message(16)
        wait("close",lambda:not user.IsWindow(w.handle))
    def search(query, source=media):
        for command in ("Tagging/Discogger/Search Discogs...","Discogger/Search Discogs...","Search Discogs..."):
            subprocess.run(f'"{exe}" /context_command:"{command}" "{source}"',cwd=home,timeout=20,check=True)
            time.sleep(1.5)
            if dialog(1083):
                break
        w=wait("find",lambda:dialog(1083))
        time.sleep(3)
        by_id(w,1099).set_edit_text("")
        by_id(w,1083).set_edit_text(query)
        time.sleep(.5)
        tree=by_id(w,1018)
        press(w,1086)
        time.sleep(1)
        return w,tree
    proc=None
    try:
        main=start()
        account("enter")
        close(main)
        proc.wait(25)
        main=start()
        if env.get("R112_RECHECK")=="1":
            from r112_recheck import batches, search_regression
            account("outage")
            search_regression(arch,exe,token,media,dialog,by_id,wait,press,close)
            batches(arch,exe,token,dialog,by_id,wait,press,close)
            account("remove")
            close(main)
            proc.wait(25)
            main=start()
            account("removed")
            close(main)
            proc.wait(25)
            return
        account("saved")
        close(main)
        proc.wait(25)
        main=start()
        account("outage")
        for artist,part in [(8221,"sun"),(7648,"moon"),(4225,"air")]:
            print(arch,"catalog",artist,flush=True)
            w,t=search("https://www.discogs.com/artist/"+str(artist))
            def populated():
                if dialog(1083) and any(x.window_text().lower()=="exception" for x in windows()):
                    raise RuntimeError("catalog popup")
                return t.send_message(0x1105)>5
            wait("catalog-load",populated,100)
            t.set_focus()
            t.type_keys("{HOME}{DOWN}{END}{HOME}",set_foreground=False)
            user.RedrawWindow(t.handle,0,0,0x105)
            by_id(w,1099).set_edit_text(part)
            time.sleep(2)
            wait("filter",lambda:any(part in n.text().lower() for n in t.roots()))
            close(w)
            check(original==pkg.digest(media.read_bytes()),"unexpected write")
            print(arch,artist,"PASS",flush=True)
        # Select actual UI rows. Expected IDs are assertions, never search inputs.
        def choose(w,t,title,expected):
            def candidates():
                return [n for n in t.roots() if title.casefold() in n.text().casefold()]
            rows=wait("title",candidates,85)
            field=by_id(w,1092)
            observed=[]
            for n in rows[:12]:
                n.select()
                time.sleep(.35)
                selected=field.window_text().strip()
                if selected.isdigit():
                    observed.append(selected)
                if selected==expected:
                    print(arch,"R112_LIST",expected,len(rows),flush=True)
                    return
            for n in rows[:4]:
                if not n.children() and "[m" not in n.text().lower():
                    continue
                n.expand()
                for _ in range(60):
                    children=n.children()
                    if children:
                        break
                    time.sleep(.25)
                for child in children[:100]:
                    if "[r"+expected+"]" in child.text():
                        child.select()
                        time.sleep(.4)
                        if field.window_text().strip()==expected:
                            print(arch,"R112_EDITION",expected,flush=True)
                            return
            print(arch,"R112_WRONG_ROW",expected,observed[:10],flush=True)
            raise AssertionError("edition")
        def compare(w):
            press(w,1198)
            match=wait("matching",lambda:dialog(2534),90)
            time.sleep(2)
            for cid in (1004,1002):
                item=by_id(match,cid)
                if item:
                    item.set_focus()
                    item.type_keys("{HOME}",set_foreground=False)
            press(match,2534)
            review=wait("review",lambda:dialog(2536))
            contents=by_id(review,2536).window_text().lower()
            check(contents.strip(),"empty comparison")
            close(review)
            wait("review-finished",match.is_enabled)
            return match,contents
        for artist,title,expected in [
            ("Kyau & Albert x Maywave","1000 Years","37332711"),
            ("Matt Fax","Only You","36397609"),
            ("Matt Fax","Till You Let Go","36819730"),
            ("Quivver","Consciousness EP","35534398")]:
            print(arch,"R112_START",expected,flush=True)
            copy=folder/(title.replace(" ","-")+"-test.flac")
            copy.write_bytes(media.read_bytes())
            tags=FLAC(copy)
            tags["artist"]=artist
            tags["title"]=tags["album"]=title
            tags.save()
            before=pkg.digest(copy.read_bytes())
            w,t=search("artist= "+artist+" & title= "+title,copy)
            choose(w,t,title,expected)
            match,contents=compare(w)
            check(title.lower().split()[0] in contents,"review mismatch")
            close(match)
            time.sleep(1)
            if dialog(1083):
                close(dialog(1083))
            check(before==pkg.digest(copy.read_bytes()),"review wrote")
            print(arch,"R112_REVIEW_PASS",expected,flush=True)
        for repeat in range(2):
            w,t=search("artist= Estiva & title= Via Balearia")
            choose(w,t,"Via Balearia","38012673")
            if not repeat:
                close(w)
        match,contents=compare(w)
        check("balearia" in contents,"pairing")
        by_id(match,1170).click_input()
        preview=wait("preview",lambda:dialog(1175),90)
        wait("bitmap",lambda:by_id(preview,1175).send_message(0x173,0,0))
        if not by_id(preview,1010).send_message(240):
            press(preview,1010)
        wait("skip",lambda:by_id(preview,1010).send_message(240))
        check(media.resolve().parent==folder and pkg.digest(media.read_bytes())==original,"target")
        by_id(preview,1188).click_input()
        wait("write",lambda:original!=pkg.digest(media.read_bytes()))
        time.sleep(3)
        updated=FLAC(media)
        check(updated.info.md5_signature==audio and updated["discogger_probe"]==["retain"]
              and updated["discogs_release_id"]==["38012673"],"readback")
        print(arch,"search pairing artwork write PASS",flush=True)
        for cid in (1175,2534,1083):
            if dialog(cid):
                close(dialog(cid))
        from r112_recheck import search_regression, batches
        fresh=folder/"untagged.flac"
        with sf.SoundFile(fresh, "w", samplerate=44100, channels=1, subtype="PCM_16") as out:
            for _ in range(60):
                out.buffer_write(bytes(88200),dtype="int16")
        search_regression(arch,exe,token,fresh,dialog,by_id,wait,press,close)
        batches(arch,exe,token,dialog,by_id,wait,press,close)
        account("remove")
        close(main)
        proc.wait(25)
        main=start()
        account("removed")
        close(main)
        proc.wait(25)
    finally:
        if proc and proc.poll() is None:
            proc.kill()
            proc.wait(15)

if __name__=="__main__":
    check(re.fullmatch(r"[a-zA-Z0-9_-]{16,256}",token),"QA token unavailable")
    failed=False
    for row in json.loads((root/"discogger-download"/"records.json").read_text()):
        stage="install"
        try:
            run(row)
        except Exception as exc:
            print(row["architecture"],"FAILED",stage,type(exc).__name__,[t.lineno for t in __import__('traceback').extract_tb(exc.__traceback__)][-6:],flush=True)
            failed=True
    sys.exit(int(failed))
