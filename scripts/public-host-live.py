"""Manual public-runner QA. Only fixed synthetic media on disposable hosts."""
import ctypes, hashlib, importlib, json, os, re, subprocess, sys, tempfile, time, wave
from pathlib import Path

def check(ok, label):
    if not ok:
        raise RuntimeError(label)

def preselection_probe_summary(status):
    # Numeric QA marker only, never raw UI strings or an inferred reason.
    matches=re.findall(r"\[preselect sole=[01] complete=[01] exact=\d+ other=\d+ masters=\d+ releases=\d+ credits=\d+ simple=[01] id=[01] credit=[01] title=[01]\]",status.casefold())
    return matches[0] if len(matches)==1 else "UNOBSERVED"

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

class GuiInfo(ctypes.Structure):
    _fields_=[("size",ctypes.c_uint),("flags",ctypes.c_uint),("active",ctypes.c_void_p),("focus",ctypes.c_void_p),("others",ctypes.c_void_p*4),("rect",ctypes.c_long*4)]

def run(record, guards):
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
    coload=env.get("R159_SCOPE") in ("timing","baseline","outages")
    if coload:
        import zipfile,psutil
        prefix="x64/" if arch=="x64" else ""
        if not guards:
            with zipfile.ZipFile(root/"BASELINE.zip") as z:
                data={member:z.read(member) for member in pkg.MEMBERS}
                data["foo_discogger.dll"]=z.read(prefix+"foo_discogger.dll")
        with zipfile.ZipFile(root/"STUDIO.zip") as z:
            studio=z.read(prefix+"foo_music_metadata_studio.dll")
        isolation=Path(env["GITHUB_WORKSPACE"])/"build"/prefix/"foo_metadata_isolation.dll"
        required={components[0]/"foo_discogger.dll":data["foo_discogger.dll"]}
        for name,raw in (("foo_music_metadata_studio",studio),("foo_metadata_isolation",isolation.read_bytes())):
            path=components[0].parent/name/(name+".dll")
            path.parent.mkdir(parents=True,exist_ok=False)
            path.write_bytes(raw)
            required[path]=raw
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
    pristine=media.read_bytes()
    original=pkg.digest(pristine)
    from mutagen.id3 import ID3
    def plan(pv):
        ui=Desktop(backend="uia").window(handle=pv.handle).wrapper_object()
        rows={}
        for item in ui.descendants(control_type="ListItem"):
            name=item.window_text().upper()
            from comtypes.gen import UIAutomationClient as UIA
            desc=item.element_info.element.GetCurrentPropertyValue(UIA.UIA_LegacyIAccessibleDescriptionPropertyId) or ""
            if name:
                rows[name]=desc
        assert len(rows)>=19 and "DISCOGS_RELEASE_ID" in rows
        return rows
    def snapshot(path):
        if path.suffix==".flac":
            return {k.upper():tuple(v) for k,v in FLAC(path).items()}
        mapping=dict(TIT2="TITLE",TALB="ALBUM",TPE1="ARTIST",TPE2="ALBUM ARTIST",TRCK="TRACKNUMBER",
                     TPOS="DISCNUMBER",TDRC="DATE",TCON="GENRE",TPUB="PUBLISHER",TKEY="KEY",TBPM="BPM",
                     TSRC="ISRC",TCOM="COMPOSER",TCOP="COPYRIGHT",TENC="ENCODED BY",COMM="COMMENT")
        out={}
        for frame in ID3(path).values():
            name=frame.desc.upper() if frame.FrameID=="TXXX" else mapping.get(frame.FrameID,frame.HashKey)
            if frame.FrameID in ("TRCK","TPOS"):
                parts=str(frame).split("/")
                out[name]=(str(int(parts[0])),)
                if len(parts)>1:
                    out["TOTALTRACKS" if frame.FrameID=="TRCK" else "TOTALDISCS"]=(str(int(parts[1])),)
            else:
                out[name]=tuple(map(str,frame.text)) if hasattr(frame,"text") else (repr(frame),)
        return out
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
    def cover_retry(match):
        from r112_recheck import disconnected
        toggle=by_id(match,1204)
        assert toggle and toggle.is_enabled() and not toggle.send_message(240)
        def pane(enabled):
            press(match,1204)
            wait("artwork view",lambda:toggle.send_message(240)==int(enabled) and bool(by_id(match,1208))==enabled)
        transitions=[]
        def state():
            for win in windows():
                if win.window_text().lower()=="exception":
                    win.post_message(16)
            caption=by_id(match,2552).window_text()
            if not transitions or transitions[-1]!=caption:
                transitions.append(caption)
                print(arch,"R159_COVER_STATE",repr(caption),by_id(match,1208).send_message(0x1004),flush=True)
            return caption
        with disconnected(exe):
            pane(True)
            wait("offline cover failure",lambda:state().startswith("Cover unavailable"),85)
            failed=state()
            print(arch,"R159_FAILED_COVER",failed,flush=True)
            assert "(" not in failed
            time.sleep(3)
            assert state()==failed
        # Connectivity alone must not trigger a retry.
        time.sleep(2)
        assert state()==failed
        pane(False)
        pane(True)
        wait("single cover retry",lambda:state()=="Cover loaded (2)",75)
        time.sleep(2)
        assert state()=="Cover loaded (2)"
        pane(False)
        pane(True)
        time.sleep(2)
        assert state()=="Cover loaded (2)"
        pane(False)
        print(arch,"R159_REOPEN_RETRY_RETAINED",flush=True)
    proc=None
    try:
        main=start()
        account("enter")
        close(main)
        proc.wait(25)
        main=start()
        if env.get("R159_SCOPE")=="selection":
            account("saved")
            import http.client
            from urllib.parse import urlencode
            def reference(**params):
                for attempt in range(3):
                    data,code,after=reference_once(params)
                    if code==200:
                        return data
                    print(arch,"REFERENCE_HTTP",code,attempt+1,flush=True)
                    if attempt==2 or code not in (429,500,502,503,504):
                        raise AssertionError("reference service unavailable")
                    if after and (not after.isdigit() or int(after)>60):
                        raise AssertionError("reference cooldown outside budget")
                    time.sleep(max(int(after or 0),15*(attempt+1)))
            def reference_once(params):
                conn=http.client.HTTPSConnection("api.discogs.com",timeout=30)
                try:
                    conn.request("GET","/database/search?"+urlencode(params),headers={"User-Agent":"DiscoggerHostTest/1.0",
                        "Authorization":"Discogs token="+token})
                    r=conn.getresponse()
                    if r.status!=200:
                        return None,r.status,r.getheader("Retry-After")
                    return json.loads(r.read(3000000)),200,None
                finally:
                    conn.close()
            # Freeze a separate live cohort before opening the component.
            cases=[]
            for artist in ("Yotto","Ben Böhmer","Lane 8","Nora En Pure","Marsh","Tinlicker"):
                found=reference(type="release",artist=artist,format="File",per_page=50,sort="year",sort_order="desc")
                seen=set()
                for hit in found["results"]:
                    credit,sep,title=hit.get("title","").partition(" - ")
                    if not sep or credit.casefold()!=artist.casefold() or title in seen or not re.fullmatch(r"[\w .,'()/-]{4,60}",title):
                        continue
                    seen.add(title)
                    cases.append((artist,title,str(hit["id"])))
                    if len(seen)==2: break
                time.sleep(1.5)
            assert len(cases)>=6
            unknown=folder/"unknown.flac"
            with sf.SoundFile(unknown,"w",samplerate=16000,channels=1,subtype="PCM_16") as out:
                out.buffer_write(bytes(320000),dtype="int16")
            before=(pkg.digest(unknown.read_bytes()),unknown.stat().st_mtime_ns)
            selected=0
            for artist,title,source_id in cases:
                expected=reference(type="release",artist=artist,release_title=title,per_page=100)
                ids={str(h["id"]) for h in expected["results"] if h["title"].casefold()==(artist+" - "+title).casefold()}
                v,t=search("artist= "+artist+" & title= "+title,unknown)
                def outcome():
                    summary=by_id(v,1011).window_text().lower()
                    return by_id(v,1086).is_enabled() and ("search reads" in summary or "no entries" in summary or "incomplete" in summary)
                wait("cohort complete",outcome,100)
                time.sleep(.5)
                chosen=by_id(v,1092).window_text().strip()
                roots=[n.text() for n in t.roots()]
                print(arch,"R134_COHORT",source_id,len(ids),len(roots),chosen or "manual",flush=True)
                if not chosen:
                    print(arch,"R147_COHORT_PRESELECT_DATA",source_id,
                          preselection_probe_summary(by_id(v,1011).window_text()),flush=True)
                if chosen:
                    assert ids=={chosen} and len(roots)==1 and "[r"+chosen+"]" in roots[0]
                    assert "incomplete" not in by_id(v,1011).window_text().lower()
                    selected+=1
                close(v)
                assert before==(pkg.digest(unknown.read_bytes()),unknown.stat().st_mtime_ns)
            print(arch,"R134_TOTAL",selected,len(cases),flush=True)
            # Replace the ID while an uncached request is pending.
            v,t=search("artist= Estiva & title= Via Balearia",unknown)
            wait("race seed",lambda:t.send_message(0x1105)>0,90)
            edit=by_id(v,1092)
            query=by_id(v,1083)
            query.set_edit_text("artist= Matt Fax & title= Till You Let Go")
            button=by_id(v,1086)
            button.send_message(245)
            edit.set_edit_text("28636")
            def refreshed_result():
                # Do not dereference retired tree items during the rebuild.
                if not button.is_enabled() or "search reads" not in by_id(v,1011).window_text().lower():
                    return False
                tree=by_id(v,1018)
                if not tree or not tree.send_message(0x1105):
                    return False
                return any("[r36819730]" in n.text() for n in tree.roots())
            wait("race finish",refreshed_result,90)
            time.sleep(.5)
            assert edit.window_text()=="28636"
            close(v)
            assert before==(pkg.digest(unknown.read_bytes()),unknown.stat().st_mtime_ns)
            print(arch,"R134_PENDING_EDIT",flush=True)
            account("remove")
            close(main)
            proc.wait(25)
            return
        if env.get("R159_SCOPE")=="safety":
            account("saved")
            from r112_recheck import batches
            batches(arch,exe,token,dialog,by_id,wait,press,close,plan,snapshot,windows)
            testdir=folder/"cue-test"
            testdir.mkdir()
            image=testdir/"image.wav"
            with wave.open(str(image),"wb") as stream:
                stream.setparams((2,2,44100,0,"NONE","not compressed"))
                for _ in range(90):
                    stream.writeframesraw(bytes(176400))
            cue=testdir/"album.cue"
            cue.write_text('PERFORMER "Orinoko"\nTITLE "Island"\nFILE "image.wav" WAVE\n  TRACK 01 AUDIO\n    TITLE "First"\n    INDEX 01 00:00:00\n  TRACK 02 AUDIO\n    TITLE "Second"\n    INDEX 01 00:45:00\n',encoding="ascii")
            def frozen():
                return {x.name:(pkg.digest(x.read_bytes()),x.stat().st_mtime_ns) for x in testdir.iterdir()}
            old=frozen()
            for route in ["Tagging/Discogger/","Discogger/",""]:
                subprocess.run([str(exe),"/context_command:"+route+"Search Discogs...",str(cue)],cwd=home,check=True,timeout=20)
                time.sleep(1.5)
                if dialog(1083): break
            entry=wait("external cue search",lambda:dialog(1083))
            by_id(entry,1092).set_edit_text("28636")
            press(entry,1198)
            match=wait("external cue match",lambda:dialog(2534),90)
            time.sleep(3)
            press(match,1170)
            preview=wait("external cue preview",lambda:dialog(1175),90)
            wait("cue preview ready",lambda:by_id(preview,1188).is_enabled())
            time.sleep(2)
            assert testdir.parent==folder and frozen()==old
            press(preview,1188)
            err=wait("external cue refusal",lambda:next((w for w in windows() if "exception" in w.window_text().lower()),None),45)
            message=" ".join(x.window_text() for x in err.descendants()).lower()
            assert "virtual cue/subsong" in message and frozen()==old
            close(err)
            for cid in (1175,2534,1083):
                if dialog(cid): close(dialog(cid))
            account("remove")
            close(main)
            proc.wait(25)
            assert frozen()==old
            print(arch,"R134_EXTERNAL_CUE_SAFE",flush=True)
            return
        if env.get("R159_SCOPE")=="matching":
            account("saved")
            import http.client
            conn=http.client.HTTPSConnection("api.discogs.com",timeout=30)
            try:
                conn.request("GET","/releases/28636",headers={"User-Agent":"DiscoggerHostTest/1.0",
                    "Authorization":"Discogs token="+token})
                resp=conn.getresponse()
                assert resp.status==200
                record=json.loads(resp.read(1500000))
            finally:
                conn.close()
            assert record["id"]==28636 and record["artists"][0]["id"]==1013
            print(arch,"R134_DISPLAY",user.GetDpiForWindow(main.handle),user.GetSystemMetrics(80),flush=True)
            close(main)
            proc.wait(25)
            def track(pos,name,seconds):
                return dict(position=pos,title=name,type_="track",duration="%d:%02d"%divmod(seconds,60))
            record["formats"]=[dict(name="CD",qty="1",descriptions=["Album"])]
            record["tracklist"]=[track("1","Opening",70),track("2a","Middle",60),track("2b","Secret",20),
                dict(position="",type_="index",title="Suite",duration="3:10",
                     sub_tracks=[track("3.1","Part One",90),track("3.2","Part Two",100)]),
                dict(position="",type_="heading",title="Bonus Tracks",duration=""),track("5","Bonus",110)]
            for base in (home,home/"profile"):
                cache=base/"foo_discogger-cache"/"artists"/"1013"/"release"/"28636"
                assert home.resolve() in cache.resolve().parents
                cache.mkdir(parents=True,exist_ok=False)
                (cache/"root.json").write_text(json.dumps(record),encoding="utf-8")
                (cache/"taskreg.txt").touch()
            files=[]
            expected=["Opening","Middle + Secret","Part One","Part Two","Bonus"]
            for i,title in enumerate(expected,1):
                file=folder/f"qa-{i}.flac"
                with sf.SoundFile(file,"w",samplerate=16000,channels=1,subtype="PCM_16") as out:
                    for _ in range(60+10*i):
                        out.buffer_write(bytes(32000),dtype="int16")
                tags=FLAC(file)
                for key,val in dict(title=title,artist="Orinoko",album="Island",discnumber="1",
                                    tracknumber=str(i),discogs_artist_id="1013",discogs_release_id="28636").items():
                    tags[key]=val
                tags.save()
                files.append(file)
            def protected_set():
                return [(pkg.digest(x.read_bytes()),x.stat().st_mtime_ns) for x in files]
            before=protected_set()
            main=start()
            for route in ["Tagging/Discogger/","Discogger/",""]:
                subprocess.run([str(exe),"/context_command:"+route+"Search Discogs...",*map(str,files)],
                               cwd=home,check=True,timeout=20)
                time.sleep(1.5)
                if dialog(1083): break
            entry=wait("fixture search",lambda:dialog(1083))
            by_id(entry,1092).set_edit_text("28636")
            press(entry,1198)
            match=wait("fixture pairing",lambda:dialog(2534),90)
            time.sleep(3)
            for i,title in enumerate(expected):
                for cid in (1004,1002):
                    item=by_id(match,cid)
                    item.set_focus()
                    item.type_keys("{DOWN}" if i else "{HOME}",set_foreground=False)
                press(match,2534)
                review=wait("fixture review",lambda:dialog(2536))
                values=by_id(review,2536).window_text().casefold()
                count=sum(x.casefold() in values for x in ("opening","middle","secret","part one","part two","bonus"))
                print(arch,"R134_PAIR",i+1,count,"discogs title: "+title.casefold() in values,
                      "original assignment for this file: disc 1, row "+str(i+1) in values,flush=True)
                assert "original assignment for this file: disc 1, row "+str(i+1) in values
                assert "discogs title: "+title.casefold() in values
                assert "local title: "+title.casefold() in values
                assert "current discogs release: 28636" in values and "disc 1, row "+str(i+1)+" " in values
                close(review)
                wait("review closed",match.is_enabled)
            def move_review(key,expected_title):
                remote=by_id(match,1002)
                local=by_id(match,1004)
                remote.set_focus()
                remote.type_keys(key,set_foreground=False,pause=.15)
                time.sleep(.4)
                for ctrl in (remote,local):
                    ctrl.set_focus()
                    ctrl.type_keys("{HOME}",set_foreground=False)
                press(match,2534)
                review=wait("manual reorder",lambda:dialog(2536))
                values=by_id(review,2536).window_text().casefold()
                assert "local title: opening" in values
                assert "original assignment for this file: disc 1, row 1" in values
                assert "discogs title: "+expected_title in values
                close(review)
                wait("manual review closed",match.is_enabled)
            move_review("{HOME}^+{DOWN}","middle + secret")
            move_review("{DOWN}^+{UP}","opening")
            print(arch,"R134_MANUAL_RESTORE",flush=True)
            close(match)
            if dialog(1083): close(dialog(1083))
            assert protected_set()==before
            print(arch,"R134_HIDDEN_BONUS_CANCEL",flush=True)
            account("remove")
            close(main)
            proc.wait(25)
            return
        if coload:
            rev="R159" if guards else "R124"
            modules={Path(m.path).resolve() for m in psutil.Process(proc.pid).memory_maps() if m.path.lower().endswith(".dll")}
            for path,raw in required.items():
                assert path.resolve() in modules and path.read_bytes()==raw, path.name
            print(arch,"R117_MODULES",rev,len(required),user.GetDpiForWindow(main.handle),flush=True)
            account("saved")
            if env.get("R159_SCOPE")=="outages":
                from r112_recheck import disconnected
                def error_box():
                    return next((x for x in windows() if "exception" in x.window_text().lower()),None)
                def tidy():
                    if error_box():
                        error_box().post_message(16)
                        time.sleep(.8)
                    for cid in (1175,2534,1083):
                        if dialog(cid):
                            close(dialog(cid))
                def history(value):
                    subprocess.Popen([exe,"/config"],cwd=home)
                    pref=wait("preferences",lambda:next((x for x in windows() if "Preferences" in x.window_text()),None))
                    tab=wait("preferences tabs",lambda:by_id(pref,1112))
                    tab.set_focus()
                    tab.type_keys("{HOME}",set_foreground=False)
                    pages=[]
                    for i in range(8):
                        time.sleep(.5)
                        pages.append(frozenset(x.control_id() for x in pref.descendants() if x.is_visible() and x.control_id()>0))
                        if i<7:
                            tab.set_focus()
                            tab.type_keys("{RIGHT}",set_foreground=False)
                    assert by_id(pref,1123)
                    tab.set_focus()
                    tab.type_keys("{HOME}"+"{RIGHT}"*6,set_foreground=False,pause=.25)
                    box=wait("history size",lambda:by_id(pref,1087))
                    if value:
                        box.set_edit_text(value)
                        box.set_focus()
                        box.type_keys("{TAB}",set_foreground=False)
                    else:
                        assert box.window_text()=="17"
                    print(arch,"R118_TABS",len(set(pages)),[len(p) for p in pages],flush=True)
                    assert len(set(pages))==8
                    next(b for b in pref.descendants(class_name="Button") if b.is_visible() and b.window_text().replace("&","").lower()=="ok").post_message(245)
                    wait("settings saved",lambda:not user.IsWindow(pref.handle))
                history("17")
                close(main)
                proc.wait(25)
                main=start()
                history(None)
                print(arch,"R118_PAGES_RESTART",flush=True)
                w,tree=search("artist= Estiva & title= Via Balearia")
                wait("companion result",lambda:tree.send_message(0x1105)>0 and "memory " in by_id(w,1011).window_text(),90)
                field=by_id(w,1092)
                button=by_id(w,1086)
                results=[]
                for seq in range(30):
                    wait("companion ready",button.is_enabled)
                    field.set_edit_text("123456")
                    tick=time.perf_counter_ns()
                    button.send_message(245)
                    assert not field.window_text().strip()
                    deadline=time.monotonic()+15
                    while time.monotonic()<deadline:
                        if button.is_enabled() and tree.send_message(0x1105)>0 and "network 0]" in by_id(w,1011).window_text():
                            if any("[r38012673]" in n.text() for n in tree.roots()):
                                results.append((time.perf_counter_ns()-tick)/1.e6)
                                break
                        time.sleep(.005)
                    assert len(results)==seq+1
                results.sort()
                print(arch,"R125_COLOAD_WARM",len(results),round((results[14]+results[15])/2,2),round(results[28],2),flush=True)
                from pywinauto.keyboard import send_keys
                for index,cid in enumerate((1083,1099,1092)):
                    if index:
                        w,tree=search("artist= Estiva & title= Via Balearia")
                    wait("query settled",lambda:by_id(w,1086).is_enabled() and tree.send_message(0x1105)>0)
                    target=by_id(w,cid)
                    target.click_input()
                    time.sleep(.25)
                    state=GuiInfo()
                    state.size=ctypes.sizeof(state)
                    assert user.GetGUIThreadInfo(user.GetWindowThreadProcessId(w.handle,None),ctypes.byref(state))
                    assert state.focus==target.handle and user.GetForegroundWindow()==w.handle
                    send_keys("{ESC}")
                    wait("companion edit Escape",lambda:not user.IsWindow(w.handle),5)
                    print(arch,"R133_COLOAD_ESCAPE",cid,flush=True)
                assert pkg.digest(media.read_bytes())==original
                with disconnected(exe):
                    w,tree=search("https://www.discogs.com/artist/7648")
                    wait("offline artist",error_box,90)
                    assert not tree.send_message(0x1105)
                    tidy()
                w,tree=search("https://www.discogs.com/artist/7648")
                wait("artist recovered",lambda:tree.send_message(0x1105)>5,100)
                w.set_focus()
                w.type_keys("{ESC}",set_foreground=False)
                wait("escape",lambda:not user.IsWindow(w.handle))
                print(arch,"R118_CATALOG_RECOVERED",flush=True)
                def match_one():
                    for route in ["Tagging/Discogger/","Discogger/",""]:
                        subprocess.run(f'"{exe}" /context_command:"{route}Search Discogs..." "{media}"',cwd=home,check=True,timeout=20)
                        time.sleep(1.5)
                        if dialog(1083):
                            break
                    w=wait("art entry",lambda:dialog(1083))
                    by_id(w,1092).set_edit_text("38012673")
                    press(w,1198)
                    match=wait("pair",lambda:dialog(2534),90)
                    time.sleep(3)
                    return match
                def request_cover(pv):
                    assert media.resolve().parent==folder and folder.parent==root
                    if by_id(pv,1010).send_message(240):
                        press(pv,1010)
                    assert not by_id(pv,1010).send_message(240)
                    by_id(pv,1188).post_message(245)
                def outcome():
                    for x in windows():
                        if x.window_text() in ("Discogger: review incomplete artwork request","Discogger - Confirm separate cover"):
                            assert (x.send_message(0x400)&65535)==7
                            assert FLAC(media)["discogs_release_id"]==["38012673"]
                            by_id(x,6).click_input()
                            wait("confirmed",lambda:not user.IsWindow(x.handle))
                    return error_box() or next(folder.glob("cover.*"),None)
                match=match_one()
                cover_retry(match)
                with disconnected(exe):
                    press(match,1170)
                    pv=wait("cached preview",lambda:dialog(1175),75)
                    wait("cached thumb",lambda:by_id(pv,1175).send_message(0x173,0,0))
                    assert pkg.digest(media.read_bytes())==original
                    request_cover(pv)
                    wait("offline full image",outcome,100)
                    assert error_box() and not list(folder.glob("cover.*"))
                    tidy()
                meta=FLAC(media)
                assert meta.info.md5_signature==audio and meta["discogs_release_id"]==["38012673"]
                saved=(pkg.digest(media.read_bytes()),media.stat().st_mtime_ns)
                print(arch,"R118_IMAGE_FAILURE_SAFE",flush=True)
                match=match_one()
                press(match,1170)
                pv=wait("preview recovered",lambda:dialog(1175),90)
                wait("image recovered",lambda:by_id(pv,1175).send_message(0x173,0,0),75)
                request_cover(pv)
                picture=wait("cover recovered",outcome,90)
                assert isinstance(picture,Path)
                time.sleep(2)
                from PIL import Image
                with Image.open(picture) as image:
                    image.verify()
                tidy()
                assert saved==(pkg.digest(media.read_bytes()),media.stat().st_mtime_ns)
                print(arch,"R118_IMAGE_RECOVERED",flush=True)
                empty=folder/"no-tags.flac"
                with sf.SoundFile(empty, "w", samplerate=44100, channels=1, subtype="PCM_16") as out:
                    out.buffer_write(bytes(88200*10),dtype="int16")
                empty_digest=pkg.digest(empty.read_bytes())
                for q,rid in (("artist=Estiva & title=Via Balearia","38012673"),
                              ("artist=Matt Fax & title=Till You Let Go","36819730")):
                    view,results=search(q,empty)
                    wait("exact edition",lambda:any("[r"+rid+"]" in n.text() for n in results.roots()),90)
                    time.sleep(.5)
                    initial=by_id(view,1092).window_text().strip()
                    assert initial in ("",rid)
                    print(arch,"R134_UNTAGGED",rid,initial or "manual",bool(by_id(view,1099).window_text()), "roots",len(results.roots()),"incomplete","incomplete" in (by_id(view,1011).window_text().lower() if by_id(view,1011) else ""),"broader","broader" in (by_id(view,1011).window_text().lower() if by_id(view,1011) else ""),flush=True)
                    if not initial:
                        print(arch,"R147_UNTAGGED_PRESELECT_DATA",rid,
                              preselection_probe_summary(by_id(view,1011).window_text() if by_id(view,1011) else ""),flush=True)
                    close(view)
                    assert empty_digest==pkg.digest(empty.read_bytes())
                # Incomplete artist listings must never publish a disk marker.
                # Select a fully committed catalogue instead of assuming every
                # public artist has complete upstream pagination today.
                import http.client
                def artist_for(release):
                    conn=http.client.HTTPSConnection("api.discogs.com",timeout=30)
                    try:
                        conn.request("GET","/releases/"+release,headers={"User-Agent":"DiscoggerHostTest/1.0",
                            "Authorization":"Discogs token="+token})
                        response=conn.getresponse()
                        assert response.status==200
                        return int(json.loads(response.read(1500000))["artists"][0]["id"])
                    finally:
                        conn.close()
                for candidate in ("7648","4225","28636","38012673","36819730"):
                    aid=int(candidate) if candidate in ("7648","4225") else artist_for(candidate)
                    if aid!=7648:
                        view,results=search("https://www.discogs.com/artist/"+str(aid),empty)
                        wait("seed disk artist",lambda:results.send_message(0x1105)>0 or error_box(),100)
                        tidy()
                    markers=list(home.glob("**/artists/"+str(aid)+"/releases/taskreg.txt"))
                    print(arch,"R134_MARKER",aid,len(markers),len(list(home.rglob("taskreg.txt"))),flush=True)
                    if markers:
                        break
                # Reopen the real portable profile. Only the cached completion
                # marker in this runner-owned directory is aged.
                close(main)
                proc.wait(25)
                assert len(markers)==1 and home.resolve() in markers[0].resolve().parents
                marker=markers[0]
                stamp=marker.stat().st_mtime_ns
                probe=folder/"catalogue.flac"
                probe.write_bytes(pristine)
                for aged in (False,True):
                    if aged:
                        old=time.time()-72*3600
                        os.utime(marker,(old,old))
                    main=start()
                    w,tree=search("https://www.discogs.com/artist/"+str(aid),probe)
                    wait("reopened catalog",lambda:tree.send_message(0x1105)>0,100)
                    close(w)
                    close(main)
                    proc.wait(25)
                    if aged:
                        assert marker.stat().st_mtime_ns>stamp
                    else:
                        assert marker.stat().st_mtime_ns==stamp
                    assert probe.read_bytes()==pristine
                    print(arch,"R134_DISK", "refreshed" if aged else "reused",flush=True)
                main=start()
                account("remove")
                close(main)
                proc.wait(25)
                return
            samples=[]
            started=time.monotonic()
            chosen=None
            for index in range(31):
                assert time.monotonic()-started<280
                for route in ([chosen] if chosen else ["Tagging/Discogger/","Discogger/",""]):
                    subprocess.run(f'"{exe}" /context_command:"{route}Search Discogs..." "{media}"',cwd=home,check=True,timeout=20)
                    time.sleep(1.5)
                    if dialog(1083):
                        chosen=route
                        break
                w=wait("comparison dialog",lambda:dialog(1083),20)
                edit=wait("comparison edit",lambda:by_id(w,1083))
                by_id(w,1099).set_edit_text("")
                edit.set_edit_text("artist= Estiva & title= Via Balearia")
                time.sleep(.6)
                tree=by_id(w,1018)
                assert not tree.send_message(0x1105)
                tick=time.monotonic()
                press(w,1086)
                wait("timed query",lambda:tree.send_message(0x1105)>0,85)
                elapsed=round((time.monotonic()-tick)*1000)
                assert any("balearia" in n.text().lower() for n in tree.roots())
                if guards and index:
                    status=by_id(w,1011).window_text()
                    assert re.search(r"memory [1-9]\d*, disk \d+, network 0\]",status)
                if index:
                    samples.append(elapsed)
                else:
                    print(arch,"R117_COLD_MS",rev,elapsed,flush=True)
                close(w)
            samples.sort()
            print(arch,"R117_WARM_MS",rev,len(samples),(samples[14]+samples[15])/2,samples[28],flush=True)
            assert pkg.digest(media.read_bytes())==original
            account("remove")
            close(main)
            proc.wait(25)
            return
        if guards:
            account("saved")
            fresh=folder/"untagged.flac"
            with sf.SoundFile(fresh,"w",samplerate=44100,channels=1,subtype="PCM_16") as out:
                out.buffer_write(bytes(88200*10),dtype="int16")
        else:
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
            unassisted=set()
            # Observe the untouched view before consulting any expected ID.
            def first_view(w,t):
                wait("initial roots",lambda:t.send_message(0x1105)>0,90)
                time.sleep(.6)
                roots=[n.text() for n in t.roots()]
                initial=by_id(w,1092).window_text().strip()
                status=by_id(w,1011).window_text().casefold()
                releases=[rid for row in roots for rid in re.findall(r"\[r(\d+)\]",row)]
                assert len(set(releases))==len(releases)
                print(arch,"R126_OBSERVED",len(roots),len(releases),"selected" if initial else "abstain",
                      "broader" if "broader" in status else "standard","incomplete" in status,flush=True)
                # The QA component may publish the static admission evidence;
                # capture only the bounded numeric marker, before any manual
                # selection. An auto-selection can replace the prior status.
                # Missing or ambiguous marker is NOT evidence of a reason.
                if not initial:
                    print(arch,"R147_PRESELECT_DATA",preselection_probe_summary(status),flush=True)
                return roots,initial
            def exact_review(contents,expected,artist,title):
                import http.client
                conn=http.client.HTTPSConnection("api.discogs.com",timeout=30)
                try:
                    conn.request("GET","/releases/"+expected,headers={"User-Agent":"DiscoggerHostTest/1.0",
                        "Authorization":"Discogs token="+token})
                    response=conn.getresponse()
                    assert response.status==200
                    obj=json.loads(response.read(1500000))
                finally:
                    conn.close()
                def norm(x):
                    return " ".join(x.casefold().split())
                assert str(obj["id"])==expected and "current discogs release: "+expected in contents
                track=next(t for t in obj["tracklist"] if t["type_"]=="track")
                pairs=dict(s.split(": ",1) for s in contents.splitlines() if ": " in s)
                assert norm(pairs["discogs title"])==norm(track["title"])
                assert norm(pairs["local title"])==norm(title) and norm(pairs["local artist"])==norm(artist)
                assert "disc 1, row 1" in contents
                if track.get("position"):
                    assert "[position "+norm(track["position"])+"]" in contents
                credits=track.get("artists") or obj["artists"]
                assert any(norm(re.sub(r" \(\d+\)$","",a["name"])) in norm(artist) for a in credits)
                print(arch,"R120_REVIEW",expected,flush=True)
            # ID-guided navigation is counted separately from ranking.
            def choose(w,t,title,expected):
                roots,selected=first_view(w,t)
                rank=next((i for i,v in enumerate(roots,1) if "[r"+expected+"]" in v),0)
                print(arch,"R119_FIRST",expected,"rank",rank,"roots",len(roots),"initial",selected or "open",flush=True)
                assert not selected or selected==expected
                if selected:
                    assert len(roots)==1 and rank==1 and "[r"+expected+"]" in roots[0]
                    assert "One exact match found." in by_id(w,1011).window_text()
                    unassisted.add(expected)
                    print(arch,"R134_UNASSISTED",expected,flush=True)
                    return
                actions=0
                def candidates():
                    return [n for n in t.roots() if title.casefold() in n.text().casefold()]
                rows=wait("title",candidates,85)
                field=by_id(w,1092)
                observed=[]
                for n in rows[:12]:
                    actions+=1
                    n.select()
                    time.sleep(.35)
                    selected=field.window_text().strip()
                    if selected.isdigit():
                        observed.append(selected)
                    if selected==expected:
                        print(arch,"R119_ASSISTED",expected,actions,flush=True)
                        return
                for n in rows[:4]:
                    if not n.children() and "[m" not in n.text().lower():
                        continue
                    actions+=1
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
                                print(arch,"R119_ASSISTED",expected,actions+1,flush=True)
                                return
                print(arch,"R112_WRONG_ROW",expected,observed[:10],flush=True)
                raise AssertionError("edition")
            def measured_ready(label,probe,start):
                global stage
                stage=label
                deadline=time.monotonic()+90
                while time.monotonic()<deadline:
                    found=probe()
                    if found:
                        print(arch,"R131_MS",label,round((time.perf_counter_ns()-start)/1.e6,2),flush=True)
                        return found
                    time.sleep(.005)
                raise TimeoutError(label)
            def compare(w):
                button=wait("next command",lambda:by_id(w,1198))
                wait("next enabled",button.is_enabled)
                start=time.perf_counter_ns()
                button.post_message(245)
                match=measured_ready("match",lambda:dialog(2534),start)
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
                exact_review(contents,expected,artist,title)
                close(match)
                time.sleep(1)
                if dialog(1083):
                    close(dialog(1083))
                check(before==pkg.digest(copy.read_bytes()),"review wrote")
                print(arch,"R112_REVIEW_PASS",expected,flush=True)
            # Exercise physical multi-value credits without preloading the expected ID.
            multi=folder/"deemix-multiple-artists.flac"
            with sf.SoundFile(multi,"w",samplerate=44100,channels=1,subtype="PCM_16") as out:
                out.buffer_write(bytes(88200*10),dtype="int16")
            tags=FLAC(multi)
            tags["artist"]=["Kyau & Albert","Maywave"]
            tags["title"]="1000 Years (DJ Version)"
            tags["album"]="1000 Years"
            tags.save()
            multi_digest=pkg.digest(multi.read_bytes())
            w,t=search("artist= Kyau & Albert, Maywave & title= 1000 Years & track= 1000 Years (DJ Version)",multi)
            choose(w,t,"1000 Years","37332711")
            match,contents=compare(w)
            assert "current discogs release: 37332711" in contents
            close(match)
            time.sleep(1)
            if dialog(1083): close(dialog(1083))
            assert pkg.digest(multi.read_bytes())==multi_digest
            print(arch,"R158_MULTI_CREDIT_REVIEW_PASS",flush=True)
            def warm_samples(w,t):
                # No release navigation, fixed selection, no deliberate sleeps in timing.
                button=by_id(w,1086)
                field=by_id(w,1092)
                stats=by_id(w,1011)
                query=by_id(w,1083)
                original_query=query.window_text()
                assert "estiva" in original_query.lower()
                wait("warm seed",lambda:t.send_message(0x1105)>0 and "memory " in stats.window_text(),90)
                samples=[]
                for iteration in range(30):
                    wait("warm search ready",button.is_enabled)
                    field.set_edit_text("123456")
                    assert field.window_text()=="123456"
                    started=time.perf_counter_ns()
                    button.send_message(245)
                    assert not field.window_text().strip()
                    deadline=time.monotonic()+15
                    while time.monotonic()<deadline:
                        reads=re.search(r"memory (\d+), disk (\d+), network (\d+)",stats.window_text())
                        if reads and button.is_enabled() and t.send_message(0x1105)>0:
                            counts=tuple(map(int,reads.groups()))
                            assert counts[0]>0 and counts[2]==0
                            if field.window_text().strip()=="38012673" and any("[r38012673]" in n.text() for n in t.roots()):
                                samples.append((time.perf_counter_ns()-started)/1.e6)
                                break
                        time.sleep(.005)
                    assert len(samples)==iteration+1 and query.window_text()==original_query
                samples.sort()
                print(arch,"R123_WARM",len(samples),"median_ms",round((samples[14]+samples[15])/2,2),
                      "p95_ms",round(samples[28],2),"reads",counts,flush=True)
                # Bypass memory with the actual Shift+Search command and require the same edition again.
                from pywinauto.keyboard import send_keys
                w.set_focus()
                field.set_edit_text("123456")
                try:
                    send_keys("{VK_SHIFT down}")
                    button.click_input()
                finally:
                    send_keys("{VK_SHIFT up}")
                assert field.window_text().strip() in ("","38012673")
                wait("explicit refresh",lambda:button.is_enabled() and field.window_text().strip()=="38012673" and
                     re.search(r"network [1-9]\d*\]",stats.window_text()) and
                     any("[r38012673]" in n.text() for n in t.roots()),90)
                print(arch,"R125_REFRESH_PASS",flush=True)
                button.send_message(245)
                wait("rewarm",lambda:button.is_enabled() and "network 0]" in stats.window_text() and t.send_message(0x1105)>0,90)
                print(arch,"R124_SEARCH",user.GetDpiForWindow(w.handle),
                      [(c.control_id(),int(c.is_enabled())) for c in w.children() if c.is_visible()],flush=True)
            timings=[]
            for repeat in range(2):
                started=time.monotonic()
                w,t=search("artist= Estiva & title= Via Balearia")
                if repeat:
                    warm_samples(w,t)
                choose(w,t,"Via Balearia","38012673")
                status=by_id(w,1011).window_text()
                observed=re.search(r"memory (\d+), disk (\d+), network (\d+)",status)
                check(observed,"search source counters")
                timings.append(tuple(map(int,observed.groups())))
                print(arch,"R115_SEARCH",repeat,timings[-1],round(time.monotonic()-started,2),flush=True)
                if not repeat:
                    close(w)
            check(timings[1][0]>0,"warm response missing")
            preview_start=time.perf_counter_ns()
            match,contents=compare(w)
            exact_review(contents,"38012673","Estiva","Via Balearia")
            button=by_id(match,1170)
            wait("preview command enabled",button.is_enabled)
            preview_tick=time.perf_counter_ns()
            button.post_message(245)
            preview=measured_ready("preview",lambda:dialog(1175),preview_tick)
            measured_ready("artwork",lambda:by_id(preview,1175).send_message(0x173,0,0),preview_tick)
            print(arch,"R123_ASSISTED_PREVIEW_MS",round((time.perf_counter_ns()-preview_start)/1.e6,1),flush=True)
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
            print(arch,"R134_COVERAGE",len(unassisted),5,flush=True)
            for cid in (1175,2534,1083):
                if dialog(cid):
                    close(dialog(cid))
            from r112_recheck import search_regression, batches
            fresh=folder/"untagged.flac"
            with sf.SoundFile(fresh, "w", samplerate=44100, channels=1, subtype="PCM_16") as out:
                for _ in range(60):
                    out.buffer_write(bytes(88200),dtype="int16")
            batches(arch,exe,token,dialog,by_id,wait,press,close,plan,snapshot,windows)
            search_regression(arch,exe,token,fresh,dialog,by_id,wait,press,close)
            untouched=pkg.digest(fresh.read_bytes())
            for performer,album in [("Portishead","Dummy"),("Miles Davis","Kind Of Blue"),
                                    ("Kraftwerk","Computer World"),("Boards Of Canada","Geogaddi"),
                                    ("Massive Attack","Mezzanine"),("Nina Simone","Pastel Blues"),
                                    ("Radiohead","In Rainbows"),("Daft Punk","Discovery"),
                                    ("Bj\u00f6rk","Homogenic"),("Depeche Mode","Violator"),
                                    ("R.E.M.","Automatic For The People"),("The Prodigy","The Fat Of The Land")]:
                w,tree=search("artist= "+performer+" & title= "+album,fresh)
                entries,initial=first_view(w,tree)
                hits=[i for i,text in enumerate(entries,1) if album.casefold() in text.casefold()]
                print(arch,"R119_INDEPENDENT",album,len(entries),hits[:1],bool(initial),flush=True)
                assert hits and not initial
                # A non-edition search must not carry a previous release into Next.
                assert not by_id(w,1092).window_text().strip()
                close(w)
                assert pkg.digest(fresh.read_bytes())==untouched
            # Select independent multi-disc editions by actual API track layout.
            from urllib.parse import urlencode
            import http.client
            def public_record(endpoint):
                conn=http.client.HTTPSConnection("api.discogs.com",timeout=30)
                try:
                    conn.request("GET",endpoint,headers={"User-Agent":"DiscoggerHostTest/1.0",
                        "Authorization":"Discogs token="+token})
                    r=conn.getresponse()
                    assert r.status==200
                    return json.loads(r.read(3000000))
                finally:
                    conn.close()
            # Reproduce both R140 layouts and independently check the later live edition.
            for artist,album,discs,edition in [("Pink Floyd","The Wall",2,26956733),
                    ("Genesis","Platinum Collection",3,27471576),("Pink Floyd","The Wall",2,7495241)]:
                selected=None
                attempts=0
                for hit in [{"id":edition}]:
                    rec=public_record("/releases/"+str(hit["id"]))
                    attempts+=1
                    pieces=[t for t in rec["tracklist"] if t["type_"]=="track"]
                    pos=[re.fullmatch(r"(?:CD)?(\d+)[.-](\d+)",t["position"],re.I) for t in pieces]
                    if pos and all(pos) and len(pieces)<80:
                        keys=[tuple(map(int,m.groups())) for m in pos]
                        if (set(d for d,i in keys)==set(range(1,discs+1)) and keys==sorted(set(keys))
                            and all(i==1+sum(pd==d for pd,pi in keys[:n]) for n,(d,i) in enumerate(keys))):
                            selected=(rec,pieces,keys)
                            break
                    if attempts>=4:
                        break
                if selected is None:
                    raise AssertionError("required layout unavailable")
                rec,pieces,keys=selected
                print(arch,"R125_LAYOUT",discs,rec["id"],len(keys),flush=True)
                files=[]
                for idx in range(len(keys)):
                    # File name and input order deliberately disagree with the release.
                    ordinal=(idx*7+3)%len(keys)
                    (d,i),piece=keys[ordinal],pieces[ordinal]
                    target=folder/f"edition-{edition}-{discs}-{idx:03}.flac"
                    duration=re.fullmatch(r"(\d+):(\d\d)",piece.get("duration",""))
                    seconds=int(duration[1])*60+int(duration[2]) if duration else 60
                    assert 0<seconds<=3600
                    with sf.SoundFile(target,"w",samplerate=16000,channels=1,subtype="PCM_16") as out:
                        for _ in range(seconds):
                            out.buffer_write(bytes(32000),dtype="int16")
                    tags=FLAC(target)
                    tags["title"]=piece["title"]
                    tags["artist"]=artist
                    tags["album"]=rec["title"]
                    tags["discnumber"]=str(d)
                    tags["tracknumber"]=str(i)
                    tags["discogs_release_id"]=str(rec["id"])
                    tags.save()
                    files.append(target)
                def protected():
                    return [(pkg.digest(x.read_bytes()),x.stat().st_mtime_ns) for x in files]
                input_positions=[]
                for path in files:
                    fixture_tags=FLAC(path)
                    input_positions.append((int(fixture_tags["discnumber"][0]),int(fixture_tags["tracknumber"][0])))
                assert sorted(input_positions)==keys and input_positions!=keys
                untouched_set=protected()
                for route in ["Tagging/Discogger/","Discogger/",""]:
                    subprocess.run([str(exe),"/context_command:"+route+"Search Discogs...",*map(str,files)],
                                   cwd=home,check=True,timeout=20)
                    time.sleep(1.5)
                    if dialog(1083): break
                entry=wait("edition search",lambda:dialog(1083))
                by_id(entry,1092).set_edit_text(str(rec["id"]))
                press(entry,1198)
                match=wait("edition matching",lambda:dialog(2534),90)
                time.sleep(3)
                assert rec["id"]==edition and album.casefold() in rec["title"].casefold()
                caption=by_id(match,1159)
                print(arch,"R150_EDITION_STATUS",edition,caption.window_text()[:100],flush=True)
                if edition==7495241 and "FAILED TO MATCH TRACK ORDER" in caption.window_text():
                    for cid in (1004,1002):
                        item=by_id(match,cid)
                        item.set_focus()
                        item.type_keys("{HOME}",set_foreground=False)
                    press(match,2534)
                    review=wait("edition comparison",lambda:dialog(2536))
                    values=by_id(review,2536).window_text().casefold()
                    print(arch,"R150_PAIR_REVIEW",next((x[:110] for x in values.splitlines() if "original assignment" in x),"missing"),flush=True)
                    assert "no verified pair recorded" in values and not re.search(r"original assignment for this file: disc [0-9]",values)
                    close(review)
                    wait("edition review closed",match.is_enabled)
                    by_id(match,1188).post_message(245)
                    wait("edition veto",lambda:caption.window_text().startswith("Direct write blocked"))
                    assert not dialog(1175) and by_id(match,1170).is_enabled()
                    close(match)
                    if dialog(1083): close(dialog(1083))
                    assert protected()==untouched_set
                    print(arch,"R150_EDITION_VETO",edition,len(keys),flush=True)
                    continue
                seen=set()
                assigned=0
                for index in range(len(keys)):
                    key="{HOME}" if index==0 else "{DOWN}"
                    for cid in (1004,1002):
                        item=by_id(match,cid)
                        item.set_focus()
                        item.type_keys(key,set_foreground=False)
                    press(match,2534)
                    review=wait("edition comparison",lambda:dialog(2536))
                    values=by_id(review,2536).window_text().casefold()
                    # The automatic pairing view follows the supplied file order.
                    # Read the expected position from the immutable pre-dialog fixture.
                    d,i=input_positions[index]
                    label=pieces[keys.index((d,i))]["title"].strip().casefold()
                    assert "current discogs release: "+str(rec["id"]) in values
                    actual=re.search(r"current discogs release: \d+\s+disc (\d+), row (\d+) ",values)
                    local=re.search(r"local disc / track: (\d+) / (\d+)",values)
                    assert local
                    source_key=tuple(map(int,local.groups()))
                    assert source_key==(d,i) and source_key not in seen
                    seen.add(source_key)
                    source_title=pieces[keys.index(source_key)]["title"].strip().casefold()
                    assert "local title: "+source_title in values
                    initial_pair=re.search(r"original assignment for this file: disc (\d+), row (\d+)",values)
                    if initial_pair:
                        assert tuple(map(int,initial_pair.groups()))==source_key and "assumed list order" not in values
                        assigned+=1
                    else:
                        assert "no verified pair recorded" in values
                    if not actual or tuple(map(int,actual.groups()))!=(d,i):
                        print(arch,"R125_ROW_MISMATCH",discs,index,(d,i),actual.groups() if actual else None,flush=True)
                        raise AssertionError("wrong edition position")
                    assert "discogs title: "+label in values
                    close(review)
                    wait("edition review closed",match.is_enabled)
                close(match)
                if dialog(1083): close(dialog(1083))
                assert protected()==untouched_set
                print(arch,"R127_SHUFFLE",discs,len(keys),assigned,len(seen),flush=True)
                assert seen==set(keys) and assigned==len(keys)
            account("remove")
            close(main)
            proc.wait(25)
            main=start()
            account("removed")
            close(main)
            proc.wait(25)
            return
        def page(index):
            subprocess.Popen([exe,"/config"],cwd=home)
            settings=wait("preferences page",lambda:next((w for w in windows() if "Preferences" in w.window_text()),None))
            tabs=wait("plugin tabs",lambda:by_id(settings,1112))
            tabs.set_focus()
            tabs.type_keys("{HOME}"+"{RIGHT}"*index,set_foreground=False,pause=.25)
            return settings
        def apply_page(settings):
            next(c for c in settings.descendants(class_name="Button") if c.is_visible() and c.window_text().replace("&","").lower()=="ok").post_message(0xf5)
            wait("preferences closed",lambda:not user.IsWindow(settings.handle))
        def removal(toggle):
            settings=page(3)
            box=wait("removal option",lambda:by_id(settings,1153))
            assert box.send_message(240)==int(not toggle)
            box.click_input()
            wait("changed setting",lambda:box.send_message(240)==int(toggle))
            apply_page(settings)
        # Warm the exact same query, then clear responses without further Search commands.
        query="artist= Estiva & title= Via Balearia"
        live,tree=search(query,fresh)
        def search_reads():
            text=by_id(live,1011).window_text()
            reads=re.search(r"memory (\d+), disk (\d+), network (\d+)",text)
            if reads and tree.send_message(0x1105)>0:
                return tuple(map(int,reads.groups()))
        wait("clear seed",search_reads,90)
        press(live,1086)
        wait("clear warm",lambda:(search_reads() or (0,))[0]>0,90)
        saved_query=by_id(live,1083).window_text()
        saved_filter=by_id(live,1099).window_text()
        settings=page(4)
        clear=wait("clear cache",lambda:by_id(settings,2551))
        clear.click_input()
        wait("clear feedback",lambda:"cleared" in clear.window_text().lower())
        apply_page(settings)
        wait("live cache refresh",lambda:(search_reads() or (0,0,0))[2]>0,90)
        assert any("[r38012673]" in n.text() for n in tree.roots())
        assert by_id(live,1083).window_text()==saved_query and by_id(live,1099).window_text()==saved_filter
        print(arch,"R130_REFRESH",search_reads(),flush=True)
        edit=by_id(live,1083)
        edit.set_edit_text("edited query - do not submit")
        by_id(live,1092).set_edit_text("28636")
        settings=page(4)
        by_id(settings,2551).click_input()
        apply_page(settings)
        time.sleep(.8)
        assert edit.window_text()=="edited query - do not submit" and by_id(live,1092).window_text()=="28636"
        close(live)
        print(arch,"R130_KEEP_EDIT",flush=True)
        def guard(path):
            return pkg.digest(path.read_bytes()),path.stat().st_mtime_ns
        def open_preview(path, matching_only=False):
            for prefix in ("Tagging/Discogger/","Discogger/",""):
                subprocess.run(f'"{exe}" /context_command:"{prefix}Search Discogs..." "{path}"',cwd=home,timeout=20,check=True)
                time.sleep(1.5)
                if dialog(1083):
                    break
            find=wait("manual entry",lambda:dialog(1083))
            by_id(find,1092).set_edit_text("38012673")
            press(find,1198)
            match=wait("manual match",lambda:dialog(2534),90)
            time.sleep(3)
            button=wait("preview command",lambda:by_id(match,1170))
            wait("preview enabled",button.is_enabled)
            if matching_only:
                return match
            tick=time.perf_counter()
            button.post_message(245)
            pv=None
            visible=None
            while time.perf_counter()-tick<90:
                if pv is None:
                    pv=dialog(1175)
                if pv and pv.is_enabled():
                    write=by_id(pv,1188)
                    if write and write.is_enabled() and visible is None:
                        visible=round(1000*(time.perf_counter()-tick),2)
                    art=by_id(pv,1175)
                    if visible is not None and art and art.send_message(0x173,0,0):
                        print(arch,"R133_PREVIEW_ART_MS",visible,round(1000*(time.perf_counter()-tick),2),flush=True)
                        break
                time.sleep(.005)
            else:
                raise TimeoutError("preview or bitmap unavailable")
            time.sleep(1)
            return pv
        def dismiss():
            for cid in (1175,2534,1083):
                if dialog(cid):
                    close(dialog(cid))
        from pywinauto import mouse
        def hover(ctrl):
            rect=ctrl.rectangle()
            mouse.move(coords=(rect.left+rect.width()//2,rect.top+rect.height()//2))
            time.sleep(.85)
            return [x.window_text() for x in windows() if x.class_name().lower()=="tooltips_class32"]
        def hover_check():
            for prefix in ("Tagging/Discogger/","Discogger/",""):
                subprocess.run(f'"{exe}" /context_command:"{prefix}Search Discogs..." "{fresh}"',cwd=home,timeout=20,check=True)
                time.sleep(1.5)
                if dialog(1083):
                    break
            w=wait("empty search",lambda:dialog(1083))
            w.set_focus()
            edit=by_id(w,1083)
            edit.set_focus()
            edit.type_keys("{TAB}",set_foreground=False)
            time.sleep(.3)
            state=GuiInfo()
            state.size=ctypes.sizeof(state)
            assert user.GetGUIThreadInfo(user.GetWindowThreadProcessId(w.handle,None),ctypes.byref(state))
            assert state.focus and state.focus!=edit.handle
            assert any("Start a new search" in tip for tip in hover(by_id(w,1086))), "search tip"
            tree=by_id(w,1018)
            assert not tree.send_message(0x1105)
            assert not any("Expand a master" in tip for tip in hover(tree))
            assert not any("Double-click an artist" in tip for tip in hover(by_id(w,1080)))
            edit.set_edit_text("artist= NoSuchDiscoggerQA984723 & title= UnlistedQA984723")
            by_id(w,1092).set_edit_text("28636")
            edit.set_focus()
            edit.type_keys("{ENTER}",set_foreground=False)
            wait("empty query status",lambda:"no entries" in by_id(w,1011).window_text().lower() or
                 "search incomplete" in by_id(w,1011).window_text().lower(),90)
            assert not tree.send_message(0x1105) and not by_id(w,1092).window_text()
            status=by_id(w,1011).window_text()
            if "no entries" in status.lower():
                assert "paste a release ID" in status and not status.startswith(":")
            assert edit.is_enabled() and by_id(w,1086).is_enabled()
            # Deliver a physical key to the foreground thread so the host's
            # dialog message filter sees it before the edit subclass.
            from pywinauto.keyboard import send_keys
            time.sleep(1)
            edit.click_input()
            time.sleep(.25)
            assert user.GetForegroundWindow()==w.handle
            send_keys("{ESC}")
            time.sleep(1)
            if user.IsWindow(w.handle):
                print(arch,"R133_EDIT_ESCAPE_FAILED",flush=True)
                close(w)
                return False
            print(arch,"R133_EDIT_ESCAPE_PASS",flush=True)
            print(arch,"R116_HOVER_TAB",flush=True)
        escape_ok=hover_check() is not False
        removal(True)
        settings=page(3)
        assert wait("persisted toggle",lambda:by_id(settings,1153)).send_message(240)==1
        apply_page(settings)
        test=folder/"decline.flac"
        test.write_bytes(pristine)
        meta=FLAC(test)
        meta["discogger_probe"]="protected"
        meta["title"]="Before"
        meta.save()
        old=guard(test)
        pv=open_preview(test)
        by_id(pv,1188).post_message(0xf5)
        time.sleep(2)
        assert guard(test)==old
        warning=wait("review removals",lambda:next((w for w in windows() if w.window_text()=="Discogger: confirm metadata removals"),None))
        assert warning.send_message(0x400)&65535==7
        by_id(warning,7).click_input()
        wait("decline returned",pv.is_enabled)
        dismiss()
        assert old==guard(test)
        print(arch,"R116_DECLINE_UNCHANGED",flush=True)
        # Positive counterpart to the refusal test on a separate disposable copy.
        remove_copy=folder/"approved-removal.flac"
        remove_copy.write_bytes(test.read_bytes())
        pv=open_preview(remove_copy)
        if not by_id(pv,1010).send_message(240):
            press(pv,1010)
        by_id(pv,1188).post_message(245)
        assert remove_copy.parent==folder and guard(test)==old
        final=wait("review actual field list",lambda:next((w for w in windows() if w.window_text()=="Discogger: confirm metadata removals"),None))
        details=" ".join(x.window_text() for x in final.descendants(class_name="Static"))
        assert user.IsWindow(pv.handle) and final.send_message(0x400)&65535==7
        assert "DISCOGGER_PROBE" in details.upper() and "Selection #1:" in details and "Selection #2:" not in details
        assert guard(remove_copy)[0]==old[0] and guard(test)==old
        by_id(final,6).click_input()
        wait("field review closed",lambda:not user.IsWindow(final.handle))
        wait("approved removal verified and closed",lambda:not user.IsWindow(pv.handle),55)
        assert not dialog(2534) and not dialog(1083)
        deadline=time.monotonic()+35
        while True:
            time.sleep(.5)
            try:
                reread=FLAC(remove_copy)
            except OSError:
                if time.monotonic()>deadline:
                    raise
                continue
            removed="discogger_probe" not in reread
            assigned=reread.get("discogs_release_id")==["38012673"]
            if (removed and assigned) or time.monotonic()>deadline:
                break
        print(arch,"R128_READBACK",removed,assigned,guard(remove_copy)[0]!=old[0],flush=True)
        assert reread.info.md5_signature==audio and guard(test)==old
        dismiss()
        if removed and assigned:
            print(arch,"R128_APPROVED_REMOVAL",flush=True)
        removal(False)
        def sticky(enabled):
            settings=page(3)
            box=wait("sticky preview",lambda:by_id(settings,1118))
            if bool(box.send_message(240))!=enabled:
                box.click_input()
            wait("sticky state",lambda:bool(box.send_message(240))==enabled)
            apply_page(settings)
        sticky(True)
        copy_path=folder/"sticky-reload.flac"
        copy_path.write_bytes(test.read_bytes())
        pv=open_preview(copy_path)
        if not by_id(pv,1010).send_message(240):
            press(pv,1010)
        action=by_id(pv,1188)
        action.post_message(245)
        def caption():
            return action.window_text().replace("&","").lower()
        wait("approval revoked",lambda:"reload review" in caption() and action.is_enabled(),55)
        def submitted():
            try:
                return FLAC(copy_path).get("discogs_release_id")==["38012673"]
            except (OSError,ValueError):
                return False
        wait("sticky physical readback",submitted,45)
        time.sleep(2)
        sticky_before=guard(copy_path)
        action.click_input()
        wait("new review presented",lambda:"write tags" in caption(),45)
        time.sleep(1)
        assert guard(copy_path)==sticky_before and guard(test)==old
        assert FLAC(copy_path).info.md5_signature==audio
        print(arch,"R138_STICKY_RELOAD_READ_ONLY",flush=True)
        dismiss()
        sticky(False)
        for case in ("replace","lock"):
            target=folder/(case+".flac")
            target.write_bytes(test.read_bytes())
            pv=open_preview(target)
            if not by_id(pv,1010).send_message(240):
                press(pv,1010)
            if case=="replace":
                tmp=folder/"substitute.flac"
                tmp.write_bytes(media.read_bytes())
                os.replace(tmp,target)
            before=guard(target)
            import win32file
            handle=None
            try:
                if case=="lock":
                    handle=win32file.CreateFile(str(target),win32file.GENERIC_READ,0,None,win32file.OPEN_EXISTING,0,None)
                by_id(pv,1188).post_message(0xf5)
                err=wait("rejected "+case,lambda:next((w for w in windows() if "exception" in w.window_text().lower()),None),45)
                err.post_message(0x10)
                time.sleep(1)
            finally:
                if handle is not None:
                    handle.Close()
            dismiss()
            assert guard(target)==before
            print(arch,"R116_REJECT",case,flush=True)
            if case=="lock":
                locked_target=target
        from r112_recheck import fixture,content
        from mutagen.id3 import ID3,TPE1,TALB
        from PIL import Image
        def compare_plan(path,rows,old):
            new=snapshot(path)
            delta={k:v for k,v in new.items() if old.get(k)!=v}
            assert old.keys()<=new.keys()
            aliases={"ALBUMARTIST":"ALBUM ARTIST","DISCTOTAL":"TOTALDISCS","TRACKTOTAL":"TOTALTRACKS"}
            expected={"ALBUM ARTIST","DATE","DISCNUMBER","GENRE","STYLE","TOTALDISCS","TOTALTRACKS"}
            expected.update("DISCOGS_"+name for name in ("ARTIST_ID","CATALOG","COUNTRY","LABEL","LABEL_ID","MASTER_RELEASE_ID","RATING","RELEASED","RELEASE_ID","RELEASE_MONTH","RELEASE_YEAR","VOTES"))
            assert len(delta)==len(expected) and {aliases.get(k,k) for k in delta}==expected
            for key,actual in delta.items():
                k=aliases.get(key,key)
                shown=rows[k].removeprefix("Value(s): ").strip()
                if k in ("TRACKNUMBER","DISCNUMBER","TOTALTRACKS","TOTALDISCS"):
                    assert len(actual)==1 and int(actual[0])==int(shown)
                else:
                    if shown not in ("; ".join(actual),";".join(actual),", ".join(actual)):
                        print(arch,"R116_MISMATCH",k,len(actual),len(shown),flush=True)
                        raise AssertionError("different preview value")
            print(arch,"R116_EXACT_DELTA",path.suffix,len(delta),flush=True)
        physical=folder/"delta.flac"
        fixture(physical,1,"Via Balearia",False)
        meta=FLAC(physical)
        meta["artist"]="Estiva"
        meta["album"]="Via Balearia"
        meta.save()
        old=snapshot(physical)
        original_content=content(physical)
        pv=open_preview(physical)
        rows=plan(pv)
        if not by_id(pv,1010).send_message(240):
            press(pv,1010)
        by_id(pv,1188).post_message(0xf5)
        wait("delta readback",lambda:not user.IsWindow(pv.handle),50)
        time.sleep(2)
        dismiss()
        assert content(physical)==original_content
        compare_plan(physical,rows,old)
        target=locked_target
        # Retry the same physical file after releasing the handle.
        finished=physical
        prior=guard(finished)
        pv=open_preview(target)
        if not by_id(pv,1010).send_message(240):
            press(pv,1010)
        by_id(pv,1188).post_message(0xf5)
        wait("unlocked retry",lambda:not user.IsWindow(pv.handle),55)
        time.sleep(2)
        dismiss()
        verified=FLAC(target)
        assert verified["discogs_release_id"]==["38012673"] and verified["discogger_probe"]==["protected"]
        assert guard(finished)==prior and verified.info.md5_signature==audio
        print(arch,"R129_LOCK_RETRY",flush=True)
        artdir=folder/"cover-test"
        artdir.mkdir()
        one=artdir/"one.mp3"
        fixture(one,1,"Via Balearia",False)
        tags=ID3(one)
        tags.add(TPE1(encoding=3,text=["Estiva"]))
        tags.add(TALB(encoding=3,text=["Via Balearia"]))
        from mutagen.id3 import TXXX
        tags.save(one,padding=lambda _:65536)
        seed_mp3=one.read_bytes()
        payload=content(one)
        old=snapshot(one)
        pv=open_preview(one)
        rows=plan(pv)
        wait("cover bitmap",lambda:by_id(pv,1175).send_message(0x173,0,0))
        if by_id(pv,1010).send_message(240):
            press(pv,1010)
        by_id(pv,1188).post_message(0xf5)
        def cover_ready():
            confirm=next((x for x in windows() if x.window_text()=="Discogger - Confirm separate cover"),None)
            if confirm:
                assert confirm.send_message(0x400)&65535==7
                assert not list(artdir.glob("cover.*"))
                assert any(f.desc.upper()=="DISCOGS_RELEASE_ID" and f.text==["38012673"] for f in ID3(one).getall("TXXX"))
                by_id(confirm,6).click_input()
                wait("confirmed",lambda:not user.IsWindow(confirm.handle))
                print(arch,"R116_RECONFIRMED",flush=True)
            return next(artdir.glob("cover.*"),None)
        cover=wait("separate cover",cover_ready,85)
        time.sleep(2)
        with Image.open(cover) as img:
            img.verify()
        assert content(one)==payload
        compare_plan(one,rows,old)
        dismiss()
        print(arch,"R116_EXTERNAL_COVER",flush=True)
        def accessible_preview(pv):
            ui=Desktop(backend="uia").window(handle=pv.handle).wrapper_object()
            assert ui.is_visible()
            fields=[x.window_text() for x in ui.descendants() if x.element_info.control_type in ("ListItem","DataItem","Text")]
            print(arch,"R116_UIA",len(fields),sum("DISCOGS" in f.upper() for f in fields),flush=True)
            return fields
        # The second review must not mutate the completed cover or its MP3.
        done=(guard(one),guard(cover))
        pv=open_preview(one)
        accessible_preview(pv)
        wait("retry cover",lambda:by_id(pv,1175).send_message(0x173,0,0))
        if by_id(pv,1010).send_message(240):
            press(pv,1010)
        by_id(pv,1188).post_message(0xf5)
        wait("retry complete",lambda:not user.IsWindow(pv.handle),50)
        time.sleep(2)
        dismiss()
        assert done==(guard(one),guard(cover))
        print(arch,"R116_NOOP_RETRY",flush=True)
        # Collision with a directory must never replace it or its sentinel.
        blocked=folder/"blocked-cover"
        blocked.mkdir()
        dest=blocked/cover.name
        dest.mkdir()
        sentinel=dest/"preserve.txt"
        sentinel.write_bytes(b"untouched")
        marker=guard(sentinel)
        retry=blocked/"copy.mp3"
        retry.write_bytes(one.read_bytes())
        protected=guard(retry)
        pv=open_preview(retry)
        if by_id(pv,1010).send_message(240):
            press(pv,1010)
        by_id(pv,1188).post_message(0xf5)
        wait("blocked result",lambda:not user.IsWindow(pv.handle) or any("exception" in x.window_text().lower() for x in windows()),50)
        time.sleep(4)
        for x in windows():
            if "exception" in x.window_text().lower():
                x.post_message(16)
                time.sleep(1)
        dismiss()
        assert marker==guard(sentinel) and protected==guard(retry)
        assert set(blocked.iterdir())=={retry,dest}
        print(arch,"R116_BLOCKED_COVER",flush=True)
        embedded=folder/"embedded.mp3"
        embedded.write_bytes(seed_mp3)
        cue_tags=ID3(embedded)
        cue_tags.add(TXXX(encoding=3,desc="CUESHEET",text=['FILE "embedded.mp3" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00']))
        cue_tags.save(embedded)
        cue_meta=snapshot(embedded)
        cue_guard=guard(embedded)
        cue_content=content(embedded)
        pv=open_preview(embedded)
        rows=plan(pv)
        if by_id(pv,1010).send_message(240):
            press(pv,1010)
        assert not by_id(pv,1010).send_message(240)
        by_id(pv,1188).post_message(0xf5)
        wait("embedded result",lambda:any("exception" in x.window_text().lower() for x in windows()),50)
        time.sleep(3)
        for x in windows():
            if "exception" in x.window_text().lower():
                x.post_message(16)
                time.sleep(1)
        dismiss()
        print(arch,"R116_CUE",guard(embedded)==cue_guard,snapshot(embedded).get("CUESHEET")==cue_meta["CUESHEET"],flush=True)
        assert snapshot(embedded).get("CUESHEET")==cue_meta["CUESHEET"] and content(embedded)==cue_content
        assert guard(embedded)==cue_guard and not list(folder.glob("cover.*"))
        def configure(index,changes,expected=None):
            win=page(index)
            for cid,value in (expected or {}).items():
                assert wait("persisted "+str(cid),lambda:by_id(win,cid)).send_message(240)==value
            for cid,value in changes.items():
                box=wait("option "+str(cid),lambda:by_id(win,cid))
                if box.send_message(240)!=value:
                    box.click_input()
                wait("option applied "+str(cid),lambda:box.send_message(240)==value)
            apply_page(win)
        def direct(path,art=False):
            match=open_preview(path,True)
            skip=by_id(match,1010)
            for _ in range(3):
                if skip.send_message(240)==int(not art):
                    break
                skip.click_input()
            assert skip.send_message(240)==int(not art)
            label=by_id(match,1159)
            print(arch,"R140_PAIR",label.window_text()[:70],flush=True)
            by_id(match,1188).post_message(245)
            return match,label
        def completed(match):
            try:
                wait("verified workflow closed",lambda:not user.IsWindow(match.handle),60)
            except TimeoutError:
                print(arch,"R159_OPEN",by_id(match,1159).window_text()[:100],flush=True)
                raise
            assert not any(dialog(cid) for cid in (1175,2534,1083))
            print(arch,"R158_CONFIRMED_CLOSE",flush=True)
        def status(match,label,prefix):
            try:
                wait("direct "+prefix,lambda:label.window_text().startswith(prefix),50)
            except TimeoutError:
                print(arch,"R140_STOP",label.window_text()[:100],[(x.window_text()[:70]) for x in windows() if x.class_name()=="#32770"][:8],flush=True)
                raise
            assert not dialog(1175) and by_id(match,1170).is_enabled()
        def answer(title,accept):
            box=wait("confirm "+title,lambda:next((x for x in windows() if x.window_text()==title),None))
            assert box.send_message(0x400)&65535==7 and not dialog(1175)
            by_id(box,6 if accept else 7).click_input()
        configure(3,{1153:1},{1986:1,1987:1})
        configure(2,{1140:0,1210:0})
        direct_file=folder/"direct.flac"
        direct_file.write_bytes(pristine)
        before_direct=guard(direct_file)
        match,label=direct(direct_file)
        status(match,label,"Direct write blocked")
        assert guard(direct_file)==before_direct
        dismiss()
        configure(2,{1210:1})
        match,label=direct(direct_file)
        answer("Discogger: confirm metadata removals",False)
        status(match,label,"Cancelled")
        assert guard(direct_file)==before_direct
        press(match,1170)
        reloaded=wait("decline reload",lambda:dialog(1175),50)
        wait("decline fresh review",lambda:by_id(reloaded,1188).is_enabled())
        assert guard(direct_file)==before_direct
        dismiss()
        conflict=folder/"direct-conflict.flac"
        conflict.write_bytes(pristine)
        match,label=direct(conflict)
        question="Discogger: confirm metadata removals"
        wait("pending direct removal",lambda:any(x.window_text()==question for x in windows()))
        alternate=folder/"replacement-direct.flac"
        alternate.write_bytes(pristine)
        swap_meta=FLAC(alternate)
        swap_meta["discogger_probe"]="changed outside Discogger"
        swap_meta.save()
        os.replace(alternate,conflict)
        protected=guard(conflict)
        answer(question,True)
        err=wait("direct conflict",lambda:next((w for w in windows() if "exception" in w.window_text().lower()),None),45)
        err.post_message(16)
        status(match,label,"Write stopped")
        assert guard(conflict)==protected
        dismiss()
        print(arch,"R140_DIRECT_CONFLICT_DECLINE_RELOAD",flush=True)
        match,label=direct(direct_file)
        answer("Discogger: confirm metadata removals",True)
        completed(match)
        assert "discogger_probe" not in FLAC(direct_file) and FLAC(direct_file).info.md5_signature==audio
        dismiss()
        time.sleep(1)
        stable=guard(direct_file)
        match,label=direct(direct_file)
        time.sleep(2)
        blocked="blocked" in label.window_text()
        if blocked:
            probe=FLAC(direct_file)
            for key in ("discogs_master_release_id","discogs_country","discogs_catalog","discogs_release_year"):
                print(arch,"R140_HINT",key,str(probe.get(key))[:90],flush=True)
        else:
            status(match,label,"No tag changes")
        assert guard(direct_file)==stable
        dismiss()
        print(arch,"R140_DIRECT_DECLINE_APPROVE",not blocked,flush=True)
        configure(3,{1986:0},{1987:1})
        configure(5,{1054:1,1161:1})
        close(main)
        proc.wait(25)
        main=start()
        configure(3,{},{1986:0,1987:1,1153:1})
        art_path=folder/"direct-art.flac"
        art_path.write_bytes(pristine)
        cover_path=folder/"cover.jpg"
        from PIL import Image
        Image.new("RGB",(35,35),"blue").save(cover_path)
        initial=(guard(art_path),guard(cover_path))
        match,label=direct(art_path,True)
        answer("Discogger: confirm artwork replacement",False)
        status(match,label,"Cancelled")
        assert initial==(guard(art_path),guard(cover_path))
        dismiss()
        configure(3,{1987:0},{1986:0})
        close(main)
        proc.wait(25)
        main=start()
        configure(3,{},{1986:0,1987:0})
        match,label=direct(art_path,True)
        def artwork_state():
            review=next((x for x in windows() if x.window_text()=="Discogger - Review artwork again"),None)
            if review:
                return review
            return not user.IsWindow(match.handle)
        time.sleep(3)
        print(arch,"R140_ART_STATE",label.window_text()[:95] if user.IsWindow(match.handle) else "closed",[x.window_text()[:58] for x in windows() if x.class_name()=="#32770"][:8],flush=True)
        outcome=wait("artwork physical state",artwork_state,60)
        if outcome is not True:
            assert guard(cover_path)==initial[1] and "discogger_probe" not in FLAC(art_path)
            assert outcome.window_text()=="Discogger - Review artwork again"
            outcome.post_message(16)
            wait("review acknowledged",lambda:not user.IsWindow(outcome.handle))
            status(match,label,"Tags verified")
            dismiss()
            print(arch,"R140_REBOUND_WITHHELD",flush=True)
            match,label=direct(art_path,True)
        completed(match)
        wait("direct cover replaced",lambda:cover_path.exists() and guard(cover_path)[0]!=initial[1][0],70)
        assert FLAC(art_path).info.md5_signature==audio and "discogger_probe" not in FLAC(art_path)
        with Image.open(cover_path) as saved_cover:
            saved_cover.verify()
        dismiss()
        print(arch,"R140_DIRECT_SAVED_RULES_ARTWORK_PERSIST",flush=True)
        time.sleep(2)
        configure(3,{1987:1},{1986:0})
        Image.new("RGB",(35,35),"red").save(cover_path)
        before_cover=guard(cover_path)
        before_audio=guard(art_path)
        match,label=direct(art_path,True)
        answer("Discogger: confirm artwork replacement",True)
        completed(match)
        wait("approved artwork readback",lambda:cover_path.exists() and guard(cover_path)[0]!=before_cover[0],60)
        assert guard(art_path)==before_audio
        dismiss()
        print(arch,"R140_ART_APPROVE_NO_TAG_CHANGE",flush=True)
        settings=page(7)
        apply_page(settings)
        account("remove")
        close(main)
        proc.wait(25)
        main=start()
        account("removed")
        close(main)
        proc.wait(25)
        assert not blocked, "Second write rejected the saved edition"
        assert removed and assigned, "Approved removal readback failed"
        assert escape_ok, "Escape did not dismiss search from the artist edit"
    finally:
        if proc and proc.poll() is None:
            proc.kill()
            proc.wait(15)

if __name__=="__main__":
    check(re.fullmatch(r"[a-zA-Z0-9_-]{16,256}",token),"QA token unavailable")
    failed=False
    mode=env.get("R159_SCOPE","regular")
    for scope in (("regular","matching","safety","selection","outages") if mode=="complete" else ("regular","outages") if mode=="regular-and-outages" else ("guards","outages") if mode=="guards-and-outages" else (mode,)):
        env["R159_SCOPE"]=scope
        for row in json.loads((root/"discogger-download"/"records.json").read_text()):
            stage="install"
            try:
                if env.get("R159_SCOPE") not in ("timing","outages","guards","matching","safety","selection"):
                    run(row,False)
                if env.get("R159_SCOPE")!="baseline":
                    run(row,True)
            except Exception as exc:
                print(row["architecture"],"FAILED",stage,type(exc).__name__,[t.lineno for t in __import__('traceback').extract_tb(exc.__traceback__)][-6:],flush=True)
                failed=True
    sys.exit(int(failed))
