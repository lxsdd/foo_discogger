"""Verify the frozen R110 package using disposable audio and a per-host network block."""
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
from mutagen.id3 import APIC, ID3, TALB, TBPM, TKEY, TIT2, TPE1, TRCK, TXXX
from PIL import Image
import soundfile as sf

PACKAGE = "b4b75b585e74a9e767360c9783f83e1feb353dcfa7a1d627a1adbdf430862daf"
DLL = {"Win32":"f38f1031f9816ae92ce21fc4b834817558792b49310e49603697ac9936d6acea",
       "x64":"6ce850cfa1dce8fd88c2de12056515d3e407bed17751a105638df069a432f997"}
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
        records.append(dict(architecture=arch, file="foo_discogger_lxsdd_R110.fb2k-component",
                            package_sha256=PACKAGE, dll_sha256=dll,
                            database_sha256="c1ba96c146f4c376f4e49966823fc4d0f9747202f489c9cbddc2e7b2dda2d7b1"))
    (ROOT/"discogger-download"/"records.json").write_text(json.dumps(records))


def outage(exe, arch, probe, ready, wait):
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
        probe()
        wait("blocked identity",lambda:ready("Verification failed"),95)
        print(arch,"R110_OUTAGE_DETECTED",flush=True)
    finally:
        firewall("Remove-NetFirewallRule -Name $env:TEST_RULE; "
                 "if (Get-NetFirewallRule -Name $env:TEST_RULE -ErrorAction SilentlyContinue) {throw 'rule retained'}")
    time.sleep(2)
    probe()
    wait("reconnected",lambda:ready("Discogs identity verified"),70)
    print(arch,"R110_RECOVERY_SAME_DIALOG",flush=True)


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
        meta.add(APIC(encoding=3,mime="image/png",type=3,data=pic))
        meta.save(path,padding=lambda n:8192 if i%2 else 32)
    else:
        f=FLAC(path)
        for k,v in dict(album="Island",artist="Orinoko",title=title,tracknumber=str(i),
                        bpm="129",key="Am",disc_test=str(i),qa_multi=["First","Second"]).items():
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
        assert extra["DISCOGS_RELEASE_ID"]==["28636"] and extra["DISC_TEST"]==[str(i)]
        assert str(m["TBPM"])=="129" and str(m["TKEY"]).lower()=="am"
        actual=str(m["TIT2"])
    else:
        m=FLAC(path)
        assert m["discogs_release_id"]==["28636"] and m["disc_test"]==[str(i)]
        assert m["qa_multi"]==["First","Second"] and m["bpm"]==["129"] and m["key"]==["Am"]
        actual=m["title"][0]
    assert title.casefold() in actual.casefold()


def batches(arch,exe,token,dialog,by_id,wait,press,close):
    tracks=titles(token)
    for name in ("mp3","mixed","short-mixed"):
        print(arch,"R110_START",name,flush=True)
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
            copy=work/src.name
            copy.write_bytes(src.read_bytes())
            copies.append(copy)
        before={p.name:content(p) for p in originals.iterdir()}
        print(arch,"R110_INPUT_VALID",name,len(before),"min_payload",min(v[2] for v in before.values()),flush=True)
        if name!="short-mixed":
            assert all(v[2]>512 for v in before.values())
        baseline={p:digest(p) for p in originals.iterdir()}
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
        assert set(work.iterdir())==set(copies)
        assert all(not p.is_symlink() and digest(p)==baseline[originals/p.name] for p in copies)
        by_id(preview,1188).click_input()
        wait("all copies written",lambda:all(digest(p)!=baseline[originals/p.name] for p in copies),85)
        time.sleep(3)
        for cid in (1175,2534,1083):
            if dialog(cid):
                close(dialog(cid))
        assert set(work.iterdir())==set(copies)
        assert baseline=={p:digest(p) for p in originals.iterdir()}
        for i,(p,title) in enumerate(zip(copies,tracks),1):
            assert content(p)==before[p.name]
            readback(p,i,title)
        print(arch,"R110_BATCH_PASS",name,len(copies),"tags audio pictures originals",flush=True)


if __name__=="__main__":
    prepare()
