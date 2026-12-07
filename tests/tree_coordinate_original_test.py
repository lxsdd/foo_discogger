#!/usr/bin/env python3
"""Compile the original packed tree coordinate type, without SDK or GUI operations."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser()
p.add_argument('--source',type=Path,default=ROOT/'find_release_utils.h')
p.add_argument('--compiler',choices=['g++','cl'],default='g++')
p.add_argument('--case',choices=['all','sentinel','overflow','wide-decode'],default='all')
a=p.parse_args()
text=a.source.read_text(encoding='utf-8-sig')
start=text.index('const struct mounted_param {')
body=text[start:text.index('\n};',start)+3]
# The original spelling's top-level const has no object to qualify. Strip
# that declaration-only qualifier for standard GCC; method bodies are exact.
body=body.replace('const struct mounted_param {','struct mounted_param {',1)
source=r'''
#include <cassert>
#include <cstdint>
#include <iostream>
#include <limits>
using LPARAM=std::intptr_t;
using t_size=std::size_t;
constexpr LPARAM pfc_infinite=-1;
#define HIWORD(v) ((static_cast<std::uintptr_t>(v)>>16)&0xffffU)
#define LOWORD(v) (static_cast<std::uintptr_t>(v)&0xffffU)
BODY
static unsigned checks=0;
static void check(bool result){assert(result);++checks;}
static bool invalid(const mounted_param& row){return !row.is_master()&&!row.is_release()&&!row.is_nmrelease()&&row.lparam()==~t_size(0);}
int main(int argc,char** argv){
 assert(argc==2);const std::string mode=argv[1];const size_t none=~size_t(0);
 if(mode=="all"||mode=="sentinel"){
  check(invalid(mounted_param(9999,none,true,false)));
  check(invalid(mounted_param(none,9999,false,true)));
  check(invalid(mounted_param(1,9999,true,true)));
 }
 if(mode=="all"||mode=="overflow"){
  check(invalid(mounted_param(0,65536,true,true)));
  check(invalid(mounted_param(none,65536,false,true)));
  check(invalid(mounted_param(32768,none,true,false)));
  check(invalid(mounted_param(none,none,true,true)));
 }
 if(mode=="all"||mode=="wide-decode"){
  if constexpr(sizeof(LPARAM)>4){check(invalid(mounted_param(static_cast<LPARAM>(0x100000001ULL))));}
  check(invalid(mounted_param(LPARAM(-2))));
  check(invalid(mounted_param(LPARAM(-1))));
  check(invalid(mounted_param(static_cast<LPARAM>(0x270f270f))));
 }
 if(mode=="all"){
  check(invalid(mounted_param()));
  check(invalid(mounted_param(0,0,false,false)));
  for(size_t m:{size_t(0),size_t(1),size_t(9998),size_t(10000),size_t(32767)}){
   mounted_param master(m,none,true,false),mr(static_cast<LPARAM>(master.lparam()));
   check(mr.is_master()&&mr.master_ndx==m);
   for(size_t r:{size_t(0),size_t(1),size_t(9998),size_t(10000),size_t(65535)}){
    mounted_param child(m,r,true,true),cr(static_cast<LPARAM>(child.lparam()));
    check(cr.is_release()&&cr.master_ndx==m&&cr.release_ndx==r);
    check(master.lparam()!=child.lparam());
   }
  }
  for(size_t r:{size_t(0),size_t(1),size_t(9998),size_t(10000),size_t(65535)}){
   mounted_param standalone(none,r,false,true),rr(static_cast<LPARAM>(standalone.lparam()));
   check(rr.is_nmrelease()&&rr.release_ndx==r);
  }
 }
 std::cout<<"TREE_COORDINATE_ORIGINAL=PASS checks="<<checks<<" pointer_bits="<<sizeof(LPARAM)*8<<"\n";
}
'''.replace('BODY',body)
with tempfile.TemporaryDirectory(prefix='discogger-tree-coordinate-') as tmp:
 cpp=Path(tmp)/'coordinate.cpp';exe=Path(tmp)/('coordinate.exe' if a.compiler=='cl' else 'coordinate')
 cpp.write_text(source)
 if a.compiler=='cl':cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'coordinate.obj')]
 else:cmd=['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-O2',str(cpp),'-o',str(exe)]
 subprocess.run(cmd,cwd=tmp,check=True)
 subprocess.run([str(exe),a.case],cwd=tmp,check=True)
