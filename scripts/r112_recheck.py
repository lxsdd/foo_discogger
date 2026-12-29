"""Verify the frozen R135 package using disposable audio and a per-host network block."""
import hashlib
import http.client
import importlib
import io
import json
import os
from pathlib import Path
import subprocess
import time
import urllib.request
import uuid

from mutagen.flac import FLAC, Picture
from mutagen.id3 import PRIV, APIC, ID3, TALB, TBPM, TKEY, TIT2, TPE1, TRCK, TXXX
from PIL import Image
import soundfile as sf

PACKAGE = "6903e0a022fd098c915e7c9f88d113749672f33047d9cf601a8603e697331201"
DLL = {"Win32":"5c2157b63308171ee64a6789d24608f1312cb0cdef02e8231a469e0be560faa5",
       "x64":"4b68e14b64978a1b1f281a0307327ca49499b642fd9ce4413270f8e0d097af26"}
ROOT = Path(os.environ["RUNNER_TEMP"])


def digest(path):
    return hashlib.sha256(path.read_bytes()).digest()


def prepare():
    pkg = importlib.import_module("host-discogger-package")
    cache = ROOT / "foobar2000-verified-installer-v1"
    cache.mkdir(exist_ok=True)
    records = []
    for arch, dll in DLL.items():
        pin = pkg.INSTALLERS[arch][0]
        suffix = "-x64" if arch == "x64" else ""
        urllib.request.urlretrieve("https://www.foobar2000.org/files/foobar2000"+suffix+"_v2.26.5.exe",
                                   cache / f"{arch}-2.26.5-{pin}.exe")
        pkg.installer_path(ROOT,arch)
        records.append(dict(architecture=arch, file="foo_discogger_lxsdd_R135.fb2k-component",
                            package_sha256=PACKAGE, dll_sha256=dll,
                            database_sha256="c1ba96c146f4c376f4e49966823fc4d0f9747202f489c9cbddc2e7b2dda2d7b1"))
    (ROOT/"discogger-download"/"records.json").write_text(json.dumps(records))


from contextlib import contextmanager

@contextmanager
def disconnected(exe):
    assert exe.resolve().parent.parent.parent == ROOT.resolve()
    assert (exe.parent/"portable_mode_enabled").exists()
    rule = "DiscoggerTest-" + uuid.uuid4().hex

    def firewall(action):
        subprocess.run(["powershell.exe","-NoProfile","-NonInteractive","-Command",
                        "$ErrorActionPreference='Stop'; "+action],check=True, timeout=50,
                       env=dict(os.environ,TEST_HOST=str(exe.resolve()),TEST_RULE=rule),
                       stdout=subprocess.DEVNULL)

    firewall("New-NetFirewallRule -Name $env:TEST_RULE -DisplayName $env:TEST_RULE "
             "-Direction Outbound -Program $env:TEST_HOST -Action Block -Profile Any")
    try:
        time.sleep(2)
        yield
    finally:
        firewall("Remove-NetFirewallRule -Name $env:TEST_RULE; "
                 "if (Get-NetFirewallRule -Name $env:TEST_RULE -ErrorAction SilentlyContinue) {throw 'rule retained'}")
    time.sleep(2)

def outage(exe, arch, probe, ready, wait):
    with disconnected(exe):
        probe()
        wait("blocked identity",lambda:ready("Verification failed"),95)
        print(arch,"R112_OUTAGE_DETECTED",flush=True)
    probe()
    wait("reconnected",lambda:ready("Discogs identity verified"),70)
    print(arch,"R112_RECOVERY_SAME_DIALOG",flush=True)


def titles(token):
    c = http.client.HTTPSConnection("api.discogs.com",timeout=30)
    try:
        c.request("GET","/releases/28636",headers={"User-Agent":"DiscoggerHostTest/1.0",
                  "Authorization":"Discogs token="+token})
        r=c.getresponse()
        assert r.status==200
        obj=json.loads(r.read(1500000))
        assert obj["id"]==28636 and "island" in obj["title"].lower()
        tracks=[t["title"] for t in obj["tracklist"] if t["type_"]=="track"]
        assert len(tracks)==len(set(tracks))==7
        return tracks
    finally:
        c.close()


def fixture(path,i,title,short):
    mp3=path.suffix==".mp3"
    with sf.SoundFile(path, "w", samplerate=44100,channels=1) as out:
        out.buffer_write(bytes((44100*(i if short else 12+i)+1234)*2),dtype="int16")
    buf=io.BytesIO()
    Image.new("RGB",(48,48),(i*25,80,40)).save(buf,format="PNG")
    pic=buf.getvalue()
    if mp3:
        meta=ID3()
        for cls,val in [(TALB,"Island"),(TPE1,"Orinoko"),(TIT2,title),(TRCK,str(i)),(TBPM,"129"),(TKEY,"Am")]:
            meta.add(cls(encoding=3,text=[val]))
        meta.add(TXXX(encoding=3,desc="DISC_TEST",text=[str(i)]))
        meta.add(PRIV(owner="discogger.invalid",data=b"\x01\x00QA"))
        meta.add(TXXX(encoding=3,desc="REPLAYGAIN_TRACK_GAIN",text=["-3.00 dB"]))
        meta.add(APIC(encoding=3,mime="image/png",type=3,data=pic))
        meta.save(path,padding=lambda n:8192 if i%2 else 32)
    else:
        f=FLAC(path)
        for k,v in dict(album="Island",artist="Orinoko",title=title,tracknumber=str(i),
                        bpm="129",key="Am",disc_test=str(i),replaygain_track_gain="-3.00 dB",qa_multi=["First","Second"]).items():
            f[k]=v
        p=Picture()
        p.type,p.mime,p.data=3,"image/png",pic
        f.add_picture(p)
        f.save()


def content(path):
    raw=path.read_bytes()
    if path.suffix==".mp3":
        if raw[-128:-125]==b"TAG":
            raw=raw[:-128]
        m=ID3(path)
        frames=raw[m.size:]
        pics=[x.data for x in m.getall("APIC")]
    else:
        n=4
        while True:
            last=raw[n]&128
            n+=4+int.from_bytes(raw[n+1:n+4],"big")
            if last:
                break
        frames=raw[n:]
        pics=[x.data for x in FLAC(path).pictures]
    assert frames, "missing payload"
    assert len(pics)==1 and pics[0], "picture missing"
    with sf.SoundFile(path) as audio:
        assert audio.frames>=44100 and audio.samplerate==44100, "invalid audio"
        decoded=audio.buffer_read(audio.frames,dtype="int16")
        assert len(decoded)==audio.frames*audio.channels*2
    return hashlib.sha256(frames).digest(),pics,len(frames),hashlib.sha256(decoded).digest()


def readback(path,i,title):
    if path.suffix==".mp3":
        m=ID3(path)
        extra={x.desc.upper():list(x.text) for x in m.getall("TXXX")}
        assert any(x.owner=="discogger.invalid" and x.data==b"\x01\x00QA" for x in m.getall("PRIV")), "PRIV lost"
        assert float(extra["REPLAYGAIN_TRACK_GAIN"][0].split()[0])==-3
        assert extra["DISCOGS_RELEASE_ID"]==["28636"] and extra["DISC_TEST"]==[str(i)]
        assert str(m["TBPM"])=="129" and str(m["TKEY"]).lower()=="am"
        actual=str(m["TIT2"])
    else:
        m=FLAC(path)
        assert m["discogs_release_id"]==["28636"] and m["disc_test"]==[str(i)]
        assert float(m["replaygain_track_gain"][0].split()[0])==-3
        assert m["qa_multi"]==["First","Second"] and m["bpm"]==["129"] and m["key"]==["Am"]
        actual=m["title"][0]
    assert title.casefold() in actual.casefold()


def search_regression(arch,exe,token,media,dialog,by_id,wait,press,close):
    conn=http.client.HTTPSConnection("api.discogs.com",timeout=30)
    try:
        conn.request("GET","/releases/814474",headers={"User-Agent":"DiscoggerHostTest/1.0",
                     "Authorization":"Discogs token="+token})
        response=conn.getresponse()
        assert response.status==200
        compilation=json.loads(response.read(1500000))
        assert compilation["id"]==814474
        credit=next(t["title"] for t in compilation["tracklist"]
                    if any("funabashi" in a["name"].lower() for a in t.get("artists",[])))
    finally:
        conn.close()
    cases=[
        ("Orinoko","Island","Island","island"),
        ("Above & Beyond Feat. Richard Bedford","Sun & Moon (Acapella)","Sun & Moon (The Mixes)","sun"),
        ("Mike Koglin Feat. Tania Laila","Find Me","Find Me (Mixes)","find me"),
        ("Niklas Harding & Funabashi",credit,"Ibiza '06 (Sampler 02)","ibiza"),
        ("John O'Callaghan, Paul Skelton & Ren Faye","May The Road Rise","May The Road Rise","road"),
        ("Dyor 2 Dyor","Vision","Vision","vision"),
        ("Headstrong Feat. Kirsty Hawkshaw","Love Calls","Love Calls","love calls"),
        ("Sunlounger Vs. JASEfos Feat. Claire Van Der Boom","Another Day On The Terrace (Gomez92 Bootleg)","Another Day On The Terrace (Gomez92 Bootleg)","bootleg")]
    for index,(artist,title,album,needle) in enumerate(cases):
        sample=media.parent/f"guided-{index}.flac"
        sample.write_bytes(media.read_bytes())
        m=FLAC(sample)
        m["artist"]=artist
        m["albumartist"]="Markus Schulz" if index==3 else artist
        m["title"]=title
        m["album"]=album
        m.save()
        prior=digest(sample)
        print(arch,"R112_AUTO_START",needle,flush=True)
        for prefix in ("Tagging/Discogger/","Discogger/",""):
            subprocess.run(f'"{exe}" /context_command:"{prefix}Write tags..." "{sample}"',
                           check=True,cwd=exe.parent,timeout=20)
            time.sleep(1.5)
            if dialog(1083):
                break
        w=wait("write wizard",lambda:dialog(1083))
        if index>=4:
            import ctypes
            probes=0
            def completed():
                nonlocal probes
                probes+=1
                result=ctypes.c_size_t()
                if not ctypes.windll.user32.SendMessageTimeoutW(ctypes.c_void_p(w.handle),0,0,0,2,4500,ctypes.byref(result)):
                    print(arch,"R114_BLOCKED",needle,probes,ctypes.windll.kernel32.GetLastError(),flush=True)
                    raise AssertionError("blocked search")
                label=by_id(w,1011)
                status=label.window_text().lower() if label else ""
                return "no entries" in status or "search incomplete" in status or by_id(w,1018).send_message(0x1105)>0
            wait("responsive "+needle,completed,100)
            assert by_id(w,1083).is_enabled()
            close(w)
            assert digest(sample)==prior
            print(arch,"R114_RESPONSIVE",needle,flush=True)
            continue
        edit=by_id(w,1083)
        text=edit.window_text().lower()
        assert artist.lower().split()[0] in text and "markus schulz" not in text
        if index==3:
            assert "credit=" in text and "funabashi" in text and "ibiza" in text
        tree=by_id(w,1018)
        wait("auto "+needle,lambda:any(needle in n.text().lower() for n in tree.roots()),95)
        assert not by_id(w,1092).window_text().strip() or by_id(w,1092).window_text().strip().isdigit()
        print(arch,"R112_AUTO_RESULT",needle,flush=True)
        if index==0:
            # Replace a previous selection with a new search and verify no stale ID remains.
            # Require two different editions of the same master. Never type an ID.
            import re
            def island_master():
                return next((row for row in tree.roots() if "island" in row.text().lower()
                             and re.search(r"\[m[0-9]+\]",row.text())),None)
            # Guided search includes only matching versions. Request the
            # full artist catalog for the complete master listing.
            if index==0:
                ref=http.client.HTTPSConnection("api.discogs.com",timeout=30)
                try:
                    ref.request("GET","/releases/28636",headers={"User-Agent":"DiscoggerHostTest/1.0",
                                "Authorization":"Discogs token="+token})
                    r=ref.getresponse()
                    assert r.status==200
                    artist_id=int(json.loads(r.read(1500000))["artists"][0]["id"])
                finally:
                    ref.close()
                edit.set_edit_text("https://www.discogs.com/artist/"+str(artist_id))
                by_id(w,1099).set_edit_text("")
                time.sleep(.5)
                press(w,1086)
                time.sleep(2)
                wait("full catalog",lambda:tree.send_message(0x1105)>5,75)
            master=wait("island master",island_master,70)
            master.select()
            tree.set_focus()
            master.expand()
            time.sleep(4)
            parent=island_master()
            print(arch,"R112_EXPAND",tree.send_message(0x1105),len(parent.children()) if parent else -1,flush=True)
            if parent and not parent.children():
                parent.select()
                tree.type_keys("{RIGHT}",set_foreground=False)
            def editions():
                parent=island_master()
                if not parent:
                    return None
                hits={}
                for row in parent.children():
                    identity=re.search(r"\[r([0-9]+)\]",row.text())
                    if identity:
                        hits[identity.group(1)]=row
                return hits if len(hits)>1 else None
            options=wait("island editions",editions,45)
            ids=list(options)[:2]
            for rid in (ids[0],ids[1],ids[0]):
                options[rid].select()
                wait("edition identity",lambda:by_id(w,1092).window_text().strip()==rid,10)
            print(arch,"R112_EDITION_SWITCH_PASS",len(options),*ids,flush=True)
            time.sleep(.5)
            edit.set_edit_text("artist= Estiva & title= Via Balearia")
            by_id(w,1099).set_edit_text("")
            time.sleep(.5)
            press(w,1086)
            def current_results():
                # Tree items may be deleted between enumeration and TVM_GETITEM.
                # Never reuse an item handle across replacement of the roots.
                try:
                    return any("balearia" in n.text().lower() for n in tree.roots())
                except OSError:
                    if not dialog(1083):
                        raise
                    return False
            wait("second query",current_results,75)
            assert by_id(w,1092).window_text().strip() in ("","38012673")
            edit.set_edit_text("artist= Björk & title= DiscoggerNoSuchTitle918721")
            time.sleep(.5)
            assert "Björk" in edit.window_text()
            press(w,1086)
            wait("old selection cleared",lambda:tree.send_message(0x1105)==0,75)
            time.sleep(2)
            assert not by_id(w,1092).window_text().strip() and tree.send_message(0x1105)==0
            print(arch,"R112_EDIT_UNICODE_EMPTY_PASS",flush=True)
        close(w)
        assert digest(sample)==prior
        print(arch,"R112_GUIDED_PASS",needle,flush=True)

def batches(arch,exe,token,dialog,by_id,wait,press,close,plan,snapshot,windows):
    tracks=titles(token)
    by_position={}
    for name in (("mixed",) if os.getenv("R135_SCOPE")=="safety" else ("mp3","mixed","short-mixed")):
        print(arch,"R112_START",name,flush=True)
        originals=exe.parent.parent/(name+"-originals")
        work=exe.parent.parent/(name+"-copies")
        assert work.parent.parent.resolve()==ROOT.resolve()
        originals.mkdir()
        work.mkdir()
        copies=[]
        for i,title in enumerate(tracks,1):
            ext="flac" if name!="mp3" and i%2==0 else "mp3"
            src=originals/f"{i:02}.{ext}"
            fixture(src,i,title,name=="short-mixed")
            if ext=="mp3":
                meta=ID3(src)
                meta.add(TXXX(encoding=3,desc="QA_UNICODE",text=["München 東京"]))
                meta.save(src)
            else:
                meta=FLAC(src)
                meta["qa_unicode"]="München 東京"
                meta.save()
            copy=work/src.name
            copy.write_bytes(src.read_bytes())
            copies.append(copy)
        before={p.name:content(p) for p in originals.iterdir()}
        cue=work/"protected.cue"
        cue.write_text(f'FILE "{copies[0].name}" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n',encoding="ascii")
        guard=digest(cue),cue.stat().st_mtime_ns
        print(arch,"R112_INPUT_VALID",name,len(before),"min_payload",min(v[2] for v in before.values()),flush=True)
        if name!="short-mixed":
            assert all(v[2]>512 for v in before.values())
        baseline={p:digest(p) for p in originals.iterdir()}
        pristine={p:p.stat().st_mtime_ns for p in baseline}
        previous={p:snapshot(p) for p in copies}
        def prepare_batch():
            args=" ".join('"'+str(p)+'"' for p in copies)
            for route in ["Tagging/Discogger/","Discogger/",""]:
                subprocess.run(f'"{exe}" /context_command:"{route}Search Discogs..." '+args,
                               cwd=exe.parent,check=True,timeout=20)
                time.sleep(1.5)
                if dialog(1083):
                    break
            find=wait("batch search",lambda:dialog(1083))
            by_id(find,1092).set_edit_text("28636")
            press(find,1198)
            pair=wait("batch pairs",lambda:dialog(2534),90)
            time.sleep(3)
            press(pair,1170)
            preview=wait("batch preview",lambda:dialog(1175),90)
            wait("batch image",lambda:by_id(preview,1175).send_message(0x173,0,0))
            if not by_id(preview,1010).send_message(240):
                press(preview,1010)
            wait("batch skip artwork",lambda:by_id(preview,1010).send_message(240))
            return preview
        preview=prepare_batch()
        assert set(work.iterdir())==set(copies)|{cue} and guard==(digest(cue),cue.stat().st_mtime_ns)
        assert all(not p.is_symlink() and digest(p)==baseline[originals/p.name] for p in copies)
        approved=plan(preview)
        # Freeze the intended delta before any physical write. No values are
        # inferred from another written copy. The fixture has one disc, seven
        # different titles and protected metadata outside the default mapping.
        aliases={"ALBUMARTIST":"ALBUM ARTIST","DISCTOTAL":"TOTALDISCS","TRACKTOTAL":"TOTALTRACKS"}
        def normalized_field(key,values):
            if key in ("DISCNUMBER","TRACKNUMBER","TOTALTRACKS","TOTALDISCS"):
                return (str(int(values[0])),) if len(values)==1 else tuple(values)
            if key=="REPLAYGAIN_TRACK_GAIN":
                return (str(float(values[0].split()[0])),values[0].split()[-1])
            if key.startswith("DISCOGS_") or key in ("GENRE","STYLE","ALBUM ARTIST"):
                return tuple(v.strip() for raw in values for v in raw.split(";"))
            return tuple(values)
        def logical_fields(tags):
            out={}
            for key,values in tags.items():
                key=aliases.get(key,key)
                assert key not in out
                out[key]=normalized_field(key,values)
            return out
        additions={"ALBUM ARTIST","DATE","DISCNUMBER","GENRE","STYLE","TOTALDISCS","TOTALTRACKS"}
        additions.update("DISCOGS_"+name for name in ("ARTIST_ID","CATALOG","COUNTRY","LABEL","LABEL_ID","MASTER_RELEASE_ID","RATING","RELEASED","RELEASE_ID","RELEASE_MONTH","RELEASE_YEAR","VOTES","RELEASE_DAY","MASTER_RELEASE_YEAR"))
        expected={}
        for i,(p,title) in enumerate(zip(copies,tracks),1):
            wanted=logical_fields(previous[p])
            for field in additions.intersection(approved):
                value=approved[field].removeprefix("Value(s): ").strip()
                if value:
                    wanted[field]=normalized_field(field,[value])
            wanted.update(TITLE=(title,),TRACKNUMBER=(str(i),),DISCNUMBER=("1",),
                          TOTALTRACKS=("7",),TOTALDISCS=("1",),DISCOGS_RELEASE_ID=("28636",))
            expected[p]=wanted
        completed={}
        if name=="mixed":
            # Share reads so the preflight can inspect the complete selection.
            # Block both rewriting and replacing only the final synthetic file.
            import win32file
            locked=copies[-1]
            original_stamp=locked.stat().st_mtime_ns
            handle=win32file.CreateFile(str(locked),win32file.GENERIC_READ,win32file.FILE_SHARE_READ,
                None,win32file.OPEN_EXISTING,0,None)
            try:
                by_id(preview,1188).post_message(245)
                def failure_dialog():
                    for w in windows():
                        if "exception" in w.window_text().lower():
                            return w
                        if w.class_name()=="#32770" and "error" in w.window_text().lower():
                            w.post_message(16)
                error=wait("blocked final file",failure_dialog,90)
                messages=" ".join(x.window_text() for x in error.descendants()).lower()
                time.sleep(1)
                assert digest(locked)==baseline[originals/locked.name] and locked.stat().st_mtime_ns==original_stamp
                for file in copies:
                    if digest(file)!=baseline[originals/file.name]:
                        assert logical_fields(snapshot(file))==expected[file]
                        completed[file]=(digest(file),file.stat().st_mtime_ns)
                if completed:
                    assert "requested tags present" in messages or "requested="+str(len(completed)) in messages
                if os.getenv("R135_SCOPE")=="safety":
                    import re
                    lines=re.findall(r"#([0-9]+) (requested tags present|unchanged|different tags - inspect|unverified - inspect)",messages)
                    print(arch,"R134_AUDIT",lines,flush=True)
                    assert len(completed)==len(copies)-1 and len(lines)==len(copies)
                    for ordinal,path in enumerate(copies,1):
                        number,status=lines[ordinal-1]
                        assert int(number)==ordinal
                        assert status==("requested tags present" if path in completed else "unchanged")
                print(arch,"R134_PARTIAL",len(completed),len(copies)-len(completed),flush=True)
                error.post_message(16)
                time.sleep(1)
            finally:
                handle.Close()
            for cid in (1175,2534,1083):
                if dialog(cid):
                    close(dialog(cid))
            preview=prepare_batch()
            assert all((digest(q),q.stat().st_mtime_ns)==stamp for q,stamp in completed.items())
        by_id(preview,1188).click_input()
        wait("all copies written",lambda:all(digest(p)!=baseline[originals/p.name] for p in copies),85)
        time.sleep(3)
        for cid in (1175,2534,1083):
            if dialog(cid):
                close(dialog(cid))
        assert set(work.iterdir())==set(copies)|{cue} and guard==(digest(cue),cue.stat().st_mtime_ns)
        assert all((digest(q),q.stat().st_mtime_ns)==stamp for q,stamp in completed.items())
        assert baseline=={p:digest(p) for p in originals.iterdir()}
        for i,(p,title) in enumerate(zip(copies,tracks),1):
            assert content(p)==before[p.name]
            readback(p,i,title)
            assert all(q.stat().st_mtime_ns==stamp for q,stamp in pristine.items())
            old=previous[p]
            current=snapshot(p)
            observed=logical_fields(current)
            changed=sorted(k for k in observed.keys()|expected[p].keys() if observed.get(k)!=expected[p].get(k))
            if changed:
                print(arch,"R128_FIELDS",name,i,changed,flush=True)
                raise AssertionError("per-target plan mismatch")
            assert old.keys()<=current.keys() and current["QA_UNICODE"]==("München 東京",)
            aliases={"ALBUMARTIST":"ALBUM ARTIST","DISCTOTAL":"TOTALDISCS","TRACKTOTAL":"TOTALTRACKS"}
            # Require equivalent logical output at the same track position across
            # independent MP3, mixed-format and short-duration selections.
            def canonical(record):
                import re
                return {aliases.get(k,k):tuple(v.strip() for raw in values for v in raw.split(";"))
                        for k,values in record.items() if k.startswith("DISCOGS_") or k in
                        ("TITLE","ARTIST","ALBUM","TRACKNUMBER","DATE","DISCNUMBER")}
            physical=canonical(current)
            assert int(physical["TRACKNUMBER"][0])==i and physical["DISCOGS_RELEASE_ID"]==("28636",)
            if i in by_position:
                differences=sorted(k for k in physical.keys()|by_position[i].keys() if physical.get(k)!=by_position[i].get(k))
                if differences:
                    print(arch,"R121_POSITION_DIFF",i,differences,flush=True)
                    raise AssertionError("different metadata at same position")
            else:
                by_position[i]=physical
            for key,values in current.items():
                if old.get(key)==values:
                    continue
                field=aliases.get(key,key)
                if field=="REPLAYGAIN_TRACK_GAIN":
                    assert float(values[0].split()[0])==float(old[key][0].split()[0])
                    continue
                assert field in approved, "unapproved field "+field
                shown=approved[field].removeprefix("Value(s): ").strip()
                if field=="TRACKNUMBER":
                    assert int(values[0])==i
                elif field=="TITLE":
                    assert title.casefold() in values[0].casefold()
                elif field in ("DISCNUMBER","TOTALDISCS","TOTALTRACKS"):
                    assert int(values[0])==(7 if field=="TOTALTRACKS" else 1)
                else:
                    import re
                    def logical(value):
                        return re.sub(r"\s*;\s*", ";",value.strip())
                    if logical(";".join(values)) != logical(shown.removeprefix("(multiple values) ")):
                        if field in ("DISCOGS_CATALOG","DISCOGS_LABEL","DISCOGS_LABEL_ID","STYLE","GENRE"):
                            print(arch,"R121_PUBLIC_FIELD",field,repr(shown),repr(values),flush=True)
                        print(arch,"R121_DIFF",field,len(shown),len(values),flush=True)
                        raise AssertionError("unapproved value")
        print(arch,"R128_PLANS",name,len(expected),flush=True)
        print(arch,"R121_BATCH",name,len(copies),len(approved),flush=True)
        print(arch,"R112_BATCH_PASS",name,len(copies),"tags audio pictures originals",flush=True)


if __name__=="__main__":
    prepare()
