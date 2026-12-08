#!/usr/bin/env python3
"""Run the archived publication models with the actual current packed coordinate type."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser()
p.add_argument('--compiler',choices=['g++','clang++','cl'],default='g++')
a=p.parse_args()
text=(ROOT/'find_release_utils.h').read_text(encoding='utf-8-sig')
start=text.index('const struct mounted_param {')
coordinate=text[start:text.index('\n};',start)+3].replace('const struct mounted_param {','struct mounted_param {',1)
with tempfile.TemporaryDirectory(prefix='discogger-publication-') as tmp:
    tmp=Path(tmp)
    (tmp/'mounted_param_source.inc').write_text(coordinate,encoding='utf-8')
    source=ROOT/'tests/version_publication_model_test.cpp'
    exe=tmp/('publication.exe' if a.compiler=='cl' else 'publication')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/I'+str(ROOT),'/I'+str(tmp),str(source),'/Fe:'+str(exe),'/Fo:'+str(tmp/'publication.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie','-I',str(ROOT),'-I',str(tmp),str(source),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    output=subprocess.run([str(exe)],cwd=tmp,check=True,capture_output=True,text=True).stdout
    print(output,end='')
    expected={'NATIVE_DETACH_MODEL_PASS checks=84','NATIVE_INSERT_MODEL_PASS checks=45','AUTHORITATIVE_CHILD_PLAN_PASS checks=12','STAGED_PUBLICATION_MODEL_PASS checks=25'}
    if set(output.splitlines())!=expected or len(output.splitlines())!=4:
        raise SystemExit('Incomplete edition publication evidence.')
