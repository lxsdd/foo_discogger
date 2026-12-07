#!/usr/bin/env python3
"""Compile actual tree ID/autofill methods; synthetic SDK values, no GUI/media writes."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, default=ROOT / 'find_release_tree.cpp')
p.add_argument('--compiler', choices=['g++', 'cl'], default='g++')
p.add_argument('--case', choices=['all', 'stale-release', 'stale-master', 'overflow'], default='all')
p.add_argument('--legacy-sign-warning', action='store_true', help='Old-source reproducer only: retain its pre-existing signed comparison warning')
a = p.parse_args()


def method(text, signature):
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        if text[end] == '{': depth += 1
        elif text[end] == '}': depth -= 1
        end += 1
    return text[start:end]


text = a.source.read_text(encoding='utf-8-sig')
bodies = '\n'.join(method(text, signature) for signature in [
    'pfc::string8 CFindReleaseTree::get_param_id(',
    'int CFindReleaseTree::get_param_id_master(',
    'size_t CFindReleaseTree::get_autofill_release_id('])
source = r'''
#include "discogger_release_id.h"
#include "discogger_tree_snapshot.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>
namespace pfc {
struct string8:std::string {
    using std::string::string;
    size_t get_length() const { return size(); }
    const char* get_ptr() const { return c_str(); }
    operator const char*() const { return c_str(); }
};
}
constexpr int pfc_infinite = -1;
template<class T> struct list:std::vector<T> {
    using std::vector<T>::vector;
    size_t get_count()const{return this->size();}
};
struct Release { pfc::string8 id; };
struct Master { pfc::string8 id, main_release_id; list<std::shared_ptr<Release>> sub_releases; };
using MasterRelease_ptr = std::shared_ptr<Master>;
struct Artist { list<MasterRelease_ptr> master_releases; list<std::shared_ptr<Release>> releases; };
struct mounted_param {
    size_t master_ndx,release_ndx; bool bmaster,brelease;
    bool is_master()const{return bmaster&&!brelease;}
    bool is_release()const{return bmaster&&brelease;}
    bool is_nmrelease()const{return !bmaster&&brelease;}
};
struct id_tracer {
    bool hm=false,hr=false;
    size_t master_id=0,release_id=0;
    bool has_master()const{return hm;}
    bool has_release()const{return hr;}
};
[[maybe_unused]] static bool is_number(const char* s) { return s&&*s&&std::string(s).find_first_not_of("0123456789")==std::string::npos; }
struct CFindReleaseTree {
    std::shared_ptr<Artist> m_find_release_artist=std::make_shared<Artist>();
    id_tracer* m_idtracer_p=nullptr;
    pfc::string8 get_param_id(mounted_param);
    int get_param_id_master(mounted_param);
    size_t get_autofill_release_id(mounted_param,size_t);
};
BODIES
static unsigned checks=0;
static void check(bool result){assert(result);++checks;}
int main(int argc,char** argv){
    assert(argc==2); const std::string mode=argv[1];
    CFindReleaseTree tree; id_tracer tracer; tree.m_idtracer_p=&tracer;
    auto artist=tree.m_find_release_artist;
    auto master=std::make_shared<Master>();master->id="101";master->main_release_id="201";
    auto release=std::make_shared<Release>();release->id="301";
    auto child=std::make_shared<Release>();child->id="401";
    artist->master_releases.push_back(master);artist->releases.push_back(release);master->sub_releases.push_back(child);
    const mounted_param m{0,0,true,false},r{0,0,false,true},c{0,0,true,true};
    const size_t denied=~size_t(0);
    if(mode=="all"||mode=="stale-release"){
        check(tree.get_autofill_release_id(r,300)==denied);
        check(tree.get_autofill_release_id(c,400)==denied);
    }
    if(mode=="all"||mode=="stale-master"){
        tracer.hm=tracer.hr=true;tracer.master_id=100;tracer.release_id=999;
        check(tree.get_autofill_release_id(m,100)==denied);tracer={};
    }
    if(mode=="all"||mode=="overflow"){
        master->main_release_id="2147483648";
        check(tree.get_autofill_release_id(m,101)==denied);master->main_release_id="201";
        master->id="101junk";check(tree.get_param_id_master(m)==-1);master->id="101";
    }
    if(mode=="all"){
        check(tree.get_autofill_release_id(r,301)==301);
        check(tree.get_autofill_release_id(c,401)==401);
        check(tree.get_autofill_release_id(m,101)==201);
        check(tree.get_param_id_master(m)==101);
        master->id="000101";check(tree.get_autofill_release_id(m,101)==201);master->id="101";
        for(const char* invalid:{"","0","-1","201x","2147483648","999999999999999999999"}){
            master->main_release_id=invalid;check(tree.get_autofill_release_id(m,101)==denied);
        }
        master->main_release_id="201";
        tracer.hm=tracer.hr=true;tracer.master_id=101;tracer.release_id=777;
        check(tree.get_autofill_release_id(m,101)==777);
        tracer.hm=false;tracer.release_id=401;
        master->sub_releases.insert(master->sub_releases.begin(),nullptr);
        check(tree.get_autofill_release_id(m,101)==401);
        child->id="401x";check(tree.get_autofill_release_id(m,101)==201);child->id="401";
        tracer.release_id=0;check(tree.get_autofill_release_id(m,101)==201);
        tracer={};tree.m_idtracer_p=nullptr;check(tree.get_autofill_release_id(m,101)==201);
        release->id="301x";check(tree.get_autofill_release_id(r,301)==denied);release->id="301";
        artist->releases[0].reset();check(tree.get_autofill_release_id(r,301)==denied);
        check(tree.get_autofill_release_id({0,9,false,true},301)==denied);
        artist->master_releases[0].reset();check(tree.get_autofill_release_id(m,101)==denied);
        check(tree.get_param_id_master(m)==-1);
        tree.m_find_release_artist.reset();check(tree.get_autofill_release_id(r,301)==denied);
        check(tree.get_autofill_release_id({0,0,false,false},301)==denied);
    }
    std::cout<<"TREE_AUTOFILL_ORIGINAL=PASS checks="<<checks<<"\n";
}
'''.replace('BODIES', bodies)
with tempfile.TemporaryDirectory(prefix='discogger-tree-autofill-') as tmp:
    cpp=Path(tmp)/'autofill.cpp';exe=Path(tmp)/('autofill.exe' if a.compiler=='cl' else 'autofill')
    cpp.write_text(source)
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'autofill.obj')]
    else:
        cmd=['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-O2','-I'+str(ROOT),str(cpp),'-o',str(exe)]
        if a.legacy_sign_warning:
            if a.source.resolve()==(ROOT/'find_release_tree.cpp').resolve():
                raise SystemExit('Legacy warning exception requires a separate original-source file')
            cmd.append('-Wno-error=sign-compare')
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe),a.case],cwd=tmp,check=True)
