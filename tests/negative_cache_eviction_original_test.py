#!/usr/bin/env python3
"""Compile the original eviction method against the production LRU and ID helpers."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, default=ROOT/'discogs_interface.cpp')
p.add_argument('--compiler', choices=['g++', 'clang++', 'cl'], default='g++')
a = p.parse_args()
source = a.source.read_text(encoding='utf-8-sig')
start = source.index('std::size_t DiscogsInterface::evict_artist_memory_cache(')
end = source.index('bool DiscogsInterface::delete_artist_cache(', start)
method = source[start:end]
# Reuse the already-qualified PFC/key boundary from the existing LRU fixture.
preamble = (ROOT/'tests/cache_lru_test.cpp').read_text(encoding='utf-8-sig').split(
    '// Inject a deterministic value-copy failure', 1)[0]
preamble = preamble.replace('#include "../cache.h"', '#include "cache.h"')
preamble = preamble.replace('    const char* get_ptr() const { return value.c_str(); }',
    '    const char* get_ptr() const { return value.c_str(); }\n'
    '    const char* c_str() const { return value.c_str(); }\n'
    '    size_t get_length() const { return value.size(); }')
fixture = r'''
#include "discogger_release_id.h"
#include <iostream>
struct Release {pfc::string8 id;explicit Release(const char* x):id(x){}};
using Release_ptr=std::shared_ptr<Release>;
struct Master {
    pfc::string8 id,main_release_id;
    Release_ptr main_release;
    std::vector<Release_ptr> sub_releases;
};
using MasterRelease_ptr=std::shared_ptr<Master>;
struct Artist {
    std::vector<MasterRelease_ptr> master_releases;
    std::vector<Release_ptr> releases;
};
using Artist_ptr=std::shared_ptr<Artist>;
struct DiscogsInterface {
    lru_cache<size_t,Release_ptr> release_storage{32};
    lru_cache<size_t,MasterRelease_ptr> master_storage{32};
    lru_cache<pfc::string8,Artist_ptr> artist_storage{32};
    lru_cache<pfc::string8,bool> deleted_storage{32};
    decltype(release_storage)* cache_releases=&release_storage;
    decltype(master_storage)* cache_master_releases=&master_storage;
    decltype(artist_storage)* cache_artists=&artist_storage;
    decltype(deleted_storage)* cache_deleted_releases=&deleted_storage;
    size_t evict_artist_memory_cache(const pfc::string8&,const pfc::string8&,const Artist_ptr&);
};
METHOD
int main(){
    DiscogsInterface d;
    unsigned checks=0;
    const auto check=[&](bool ok){if(!ok)throw std::runtime_error("cache check "+std::to_string(checks+1));++checks;};
    const auto artist=std::make_shared<Artist>();
    const auto master=std::make_shared<Master>();master->id="42";master->main_release_id="43";
    const auto child=std::make_shared<Release>("44");
    master->sub_releases={child,child,nullptr};
    artist->master_releases={master,nullptr};artist->releases={std::make_shared<Release>("45"),nullptr};
    const auto mark=[&](const char* id){d.deleted_storage.put(id,true);};
    const auto marked=[&](const char* id){return d.deleted_storage.exists(id);};
    const auto seed=[&]{
        d.artist_storage.put("41",artist);
        for(int role:{0,4,7}){
            d.master_storage.put(encode_mr(role,42),master);
            for(unsigned long id:{43UL,44UL,45UL,46UL})
                d.release_storage.put(encode_mr(role,id),std::make_shared<Release>(std::to_string(id).c_str()));
        }
        d.master_storage.put(44,master);
    };
    seed();mark("44");mark("42");mark("46");
    check(d.evict_artist_memory_cache("41","00044",artist)==4);
    check(!marked("44")&&marked("42")&&marked("46"));
    check(d.master_storage.exists(44)&&d.master_storage.exists(42));
    check(!d.release_storage.exists(44)&&!d.release_storage.exists(encode_mr(4,44)));
    check(d.release_storage.exists(43)&&d.release_storage.exists(46));
    check(!d.artist_storage.exists("41"));
    seed();mark("44");
    check(d.evict_artist_memory_cache("41","44x",artist)==0&&marked("44"));
    check(d.evict_artist_memory_cache("41","67108908",artist)==0&&marked("44"));
    mark("47");check(d.evict_artist_memory_cache("","47",{})==1&&!marked("47"));
    check(d.evict_artist_memory_cache("","47",{})==0);
    mark("43");mark("45");
    check(d.evict_artist_memory_cache("41","",artist)==15);
    check(!marked("43")&&!marked("44")&&!marked("45"));
    check(marked("42")&&marked("46")&&child->id.value=="44");
    check(d.master_storage.exists(44)&&!d.master_storage.exists(42)&&d.release_storage.exists(46));
    check(d.evict_artist_memory_cache("41","",artist)==0);
    std::cout<<"NEGATIVE_CACHE_EVICTION_ORIGINAL_PASS checks="<<checks<<'\n';
}
'''.replace('METHOD',method)
with tempfile.TemporaryDirectory(prefix='discogger-negative-cache-') as tmp:
    cpp=Path(tmp)/'test.cpp'
    exe=Path(tmp)/('test.exe' if a.compiler=='cl' else 'test')
    cpp.write_text(preamble+fixture,encoding='utf-8')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'test.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie','-pthread','-I',str(ROOT),str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe)],cwd=tmp,check=True)
