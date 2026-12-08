#!/usr/bin/env python3
"""Compile original persistent_store; synthetic SDK strings, real C++ ownership.

Metrics: ten trials, 1000 updates of one 64-byte key and 256-byte value.
Count live requested C++ heap blocks/bytes, excluding tracking headers/RSS.
Acceptance fixed before comparison: zero post-destruction leaks/mismatches.
Observe mode records a pinned defective baseline without claiming a PASS.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser()
p.add_argument('--source',type=Path,default=ROOT/'multiformat.h')
p.add_argument('--compiler',choices=['g++','cl'],default='g++')
p.add_argument('--mode',choices=['checks','metrics','observe'],default='checks')
a=p.parse_args()
text=a.source.read_text(encoding='utf-8-sig')
start=text.index('class persistent_store')
body=text[start:text.index('\n};',start)+3]
source=r'''
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <map>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#ifdef TRACK_ALLOCATIONS
static size_t live_blocks=0,live_bytes=0,mismatches=0;
static long fail_after=-1;
struct alignas(std::max_align_t) allocation_header {size_t size;bool array;};
#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif
static NOINLINE void* allocate(size_t n,bool array){
 if(fail_after==0){fail_after=-1;throw std::bad_alloc();}
 if(fail_after>0)--fail_after;
 auto h=static_cast<allocation_header*>(std::malloc(sizeof(allocation_header)+n));
 if(!h)throw std::bad_alloc();
 h->size=n;h->array=array;++live_blocks;live_bytes+=n;return h+1;
}
static NOINLINE void release(void* p,bool array)noexcept{
 if(!p)return;
 auto h=static_cast<allocation_header*>(p)-1;
 if(h->array!=array)++mismatches;
 --live_blocks;live_bytes-=h->size;std::free(h);
}
NOINLINE void* operator new(size_t n){return allocate(n,false);}
NOINLINE void* operator new[](size_t n){return allocate(n,true);}
NOINLINE void operator delete(void* p)noexcept{release(p,false);}
NOINLINE void operator delete[](void* p)noexcept{release(p,true);}
NOINLINE void operator delete(void* p,size_t)noexcept{release(p,false);}
NOINLINE void operator delete[](void* p,size_t)noexcept{release(p,true);}
#endif
namespace pfc {struct string8 {
 std::string value;
 string8(const char* s):value(s){}
 explicit string8(std::string s):value(std::move(s)){}
 const char* get_ptr()const{return value.c_str();}
 size_t get_length()const{return value.size();}
 operator const char*()const{return get_ptr();}
};}
struct cmp_str {bool operator()(const char*a,const char*b)const{return std::strcmp(a,b)<0;}};
struct foo_discogs_exception:std::exception{
 std::string message;
 foo_discogs_exception& operator<<(const char*s){message+=s;return *this;}
 const char* what()const noexcept override{return message.c_str();}
};
BODY
static unsigned checks=0;
static void check(bool result){if(!result)throw std::runtime_error("persistent store check failed");++checks;}
int main(int argc,char**argv){
 assert(argc==2);const std::string mode=argv[1];
 if(mode=="checks"){
  persistent_store s;s.put("key","first");check(std::strcmp(s.get("key"),"first")==0);
  s.put("key","second");check(std::strcmp(s.get("key"),"second")==0);
  s.put("Key","case");check(std::strcmp(s.get("Key"),"case")==0&&std::strcmp(s.get("key"),"second")==0);
  s.put("","");check(std::strcmp(s.get(""),"")==0);
  s.put("utf8","\xc3\xa9\xe2\x99\xab");check(std::strcmp(s.get("utf8"),"\xc3\xa9\xe2\x99\xab")==0);
  bool missing=false;try{s.get("absent");}catch(const foo_discogs_exception& e){missing=std::strcmp(e.what(),"Invalid $pget, unknown: absent")==0;}check(missing);
  {persistent_store copy=s;copy.put("key","copy");check(std::strcmp(s.get("key"),"second")==0);check(std::strcmp(copy.get("key"),"copy")==0);}
  check(std::strcmp(s.get("key"),"second")==0);
  persistent_store moved=std::move(s);check(std::strcmp(moved.get("key"),"second")==0);
  for(int i=0;i<1000;++i)moved.put("key","updated");
  check(std::strcmp(moved.get("key"),"updated")==0);
  std::cout<<"PERSISTENT_STORE_ORIGINAL=PASS checks="<<checks<<" writes=1000\n";
 }
#ifdef TRACK_ALLOCATIONS
 else {
  struct result {size_t retained_blocks,retained_bytes,leaked_blocks,leaked_bytes,mismatched_deletes;};
  result samples[10]{};
  const pfc::string8 key(std::string(64,'k')),value(std::string(256,'v'));
  for(auto& sample:samples){
   const auto before_blocks=live_blocks,before_bytes=live_bytes,before_mismatch=mismatches;
   {persistent_store store;for(int n=0;n<1000;++n)store.put(key,value);
    check(std::strcmp(store.get(key),value.get_ptr())==0);
    sample.retained_blocks=live_blocks-before_blocks;sample.retained_bytes=live_bytes-before_bytes;}
   sample.leaked_blocks=live_blocks-before_blocks;sample.leaked_bytes=live_bytes-before_bytes;sample.mismatched_deletes=mismatches-before_mismatch;
   if(mode!="observe")check(!sample.leaked_blocks&&!sample.leaked_bytes&&!sample.mismatched_deletes);
  }
  if(mode!="observe"){
   const pfc::string8 new_key(std::string(65,'n')),new_value(std::string(257,'w'));
   for(bool replace:{false,true})for(long fault=0;fault<5;++fault){
    const auto outside=live_blocks,outside_bytes=live_bytes;
    {persistent_store s;s.put(key,value);const auto before=live_blocks;bool failed=false;
     fail_after=fault;try{s.put(replace?key:new_key,new_value);}catch(const std::bad_alloc&){failed=true;}fail_after=-1;
     check(std::strcmp(s.get(key),replace&&!failed?new_value.get_ptr():value.get_ptr())==0);
     if(failed)check(live_blocks==before);
     else check(std::strcmp(s.get(replace?key.get_ptr():new_key.get_ptr()),new_value.get_ptr())==0);
    }
    check(live_blocks==outside&&live_bytes==outside_bytes);
   }
  }
  for(size_t i=0;i<10;++i){const auto& s=samples[i];
   std::cout<<"PERSISTENT_STORE_METRICS trial="<<i<<" writes=1000 retained_blocks="<<s.retained_blocks<<" retained_bytes="<<s.retained_bytes<<" leaked_blocks="<<s.leaked_blocks<<" leaked_bytes="<<s.leaked_bytes<<" mismatched_deletes="<<s.mismatched_deletes<<'\n';}
  if(mode!="observe")std::cout<<"PERSISTENT_STORE_ALLOCATION=PASS trials=10 checks="<<checks<<'\n';
 }
#endif
}
'''.replace('BODY',body)
with tempfile.TemporaryDirectory(prefix='discogger-store-') as tmp:
 cpp=Path(tmp)/'store.cpp';exe=Path(tmp)/('store.exe' if a.compiler=='cl' else 'store')
 cpp.write_text(source)
 if a.compiler=='cl':cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'store.obj')]
 else:cmd=['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1',str(cpp),'-o',str(exe)]
 if a.mode!='checks':cmd+=['/DTRACK_ALLOCATIONS' if a.compiler=='cl' else '-DTRACK_ALLOCATIONS']
 elif a.compiler=='g++':cmd+=['-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie']
 subprocess.run(cmd,cwd=tmp,check=True)
 subprocess.run([str(exe),a.mode],cwd=tmp,check=True)
