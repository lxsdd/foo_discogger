#!/usr/bin/env python3
"""Compile the original tracker method with synthetic SDK containers."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, default=ROOT/'find_release_tree.cpp')
p.add_argument('--compiler', choices=['g++', 'clang++', 'cl'], default='g++')
a = p.parse_args()
text = a.source.read_text(encoding='utf-8-sig')
start = text.index('void CFindReleaseTree::init_tracker_i(')
end = text.find('void CFindReleaseTree::init_titles(', start)
body = text[start:end if end >= 0 else len(text)]
source = r'''
#include "discogger_release_id.h"
#include <cassert>
#include <iostream>
#include <memory>
#include <vector>
namespace pfc {
struct string8:std::string {
    using std::string::string;
    size_t get_length()const{return size();}
    const char* get_ptr()const{return c_str();}
};
}
constexpr size_t pfc_infinite=~size_t(0);
static int stricmp_utf8(const pfc::string8& a,const pfc::string8& b){return a.compare(b);}
template<class T> struct list:std::vector<T>{
    using std::vector<T>::vector;
    size_t get_count()const{return this->size();}
};
struct Release{pfc::string8 id,title;};
struct Master:Release{list<std::shared_ptr<Release>> sub_releases;};
struct Artist{list<bool> search_order_master;list<std::shared_ptr<Master>> master_releases;list<std::shared_ptr<Release>> releases;};
using Artist_ptr=std::shared_ptr<Artist>;
struct mounted_param {
    size_t master_ndx=pfc_infinite,release_ndx=pfc_infinite;bool bmaster=false,brelease=false;
    mounted_param()=default;
    mounted_param(size_t m,size_t r,bool bm,bool br):master_ndx(m),release_ndx(r),bmaster(bm),brelease(br){}
    bool valid_coordinates()const{return (bmaster||brelease)&&(!bmaster||(master_ndx<=0x7fffU&&master_ndx!=9999))&&(!brelease||(release_ndx<=0xffffU&&release_ndx!=9999));}
    bool is_master()const{return bmaster&&!brelease&&valid_coordinates();}
    bool is_release()const{return bmaster&&brelease&&valid_coordinates();}
    bool is_nmrelease()const{return !bmaster&&brelease&&valid_coordinates();}
};
struct id_tracer{
    size_t master_id=pfc_infinite,release_id=pfc_infinite,master_i=pfc_infinite,master_pos=pfc_infinite,release_pos=pfc_infinite;
    mounted_param release_i;
    bool master_tag=false,release_tag=true;
    bool has_master()const{return master_id!=pfc_infinite;}
    bool has_amr()const{return has_master()&&release_id!=pfc_infinite;}
};
struct CFindReleaseTree{ id_tracer* m_idtracer_p;void init_tracker_i(Artist_ptr,pfc::string8,pfc::string8,bool,bool);};
BODIES
int main(){
    unsigned checks=0;
    const auto check=[&](bool ok){assert(ok);++checks;};
    const auto release=[](const char* id,const char* title){auto r=std::make_shared<Release>();r->id=id;r->title=title;return r;};
    const auto master=[](const char* id,const char* title){auto m=std::make_shared<Master>();m->id=id;m->title=title;return m;};
    auto artist=std::make_shared<Artist>();
    auto a=master("101","A"),b=master("102","B");
    auto ar=release("201","Edition A"),br=release("202","Edition B"),standalone=release("203","Standalone");
    a->sub_releases={ar};b->sub_releases={br};artist->master_releases={a,b};artist->releases={standalone};artist->search_order_master={false,true,true};
    id_tracer t; CFindReleaseTree tree{&t};
    const auto scan=[&](const char* m="",const char* r="",bool fast=true){tree.init_tracker_i(artist,m,r,false,fast);};
    const auto no_release=[&]{return !t.release_i.valid_coordinates()&&t.release_pos==pfc_infinite;};
    const auto no_master=[&]{return t.master_i==pfc_infinite&&t.master_pos==pfc_infinite;};
    t.master_id=102;t.release_id=202;t.master_tag=true;scan();
    check(t.master_i==1&&t.master_pos==3&&t.release_i.is_release()&&t.release_i.master_ndx==1&&t.release_pos==4);
    t.release_id=201;scan();check(t.master_i==1&&no_release());
    t.release_id=203;scan();check(t.master_i==1&&no_release());
    t.release_id=202;scan("B","");check(t.release_i.is_release());
    scan("","not matching");check(t.master_i==1&&no_release());
    scan("A","");check(no_master()&&no_release());
    t.master_id=pfc_infinite;t.master_tag=false;t.release_id=202;scan();
    check(t.master_i==1&&t.release_i.is_release()&&!t.master_tag&&t.master_id==pfc_infinite);
    t.release_id=203;scan();check(no_master()&&t.release_i.is_nmrelease()&&t.release_pos==0);
    t.release_id=202;br->id="202junk";scan();check(no_master()&&no_release());
    br->id="000202";scan();check(t.release_i.is_release());
    b->id="102junk";scan();check(no_master()&&no_release());b->id="102";
    t.release_id=202;b->sub_releases={nullptr,br};scan();check(t.release_i.release_ndx==1);
    artist->master_releases[0].reset();scan();check(t.release_i.is_release());
    artist->search_order_master.push_back(true);scan();check(no_master()&&no_release());artist->search_order_master.pop_back();
    t.master_id=0;scan();check(no_master()&&no_release());
    t.master_id=102;t.release_id=202;scan("","",false);check(t.release_i.is_release());
    tree.init_tracker_i(nullptr,"","",false,true);check(no_master()&&no_release());
    tree.m_idtracer_p=nullptr;scan();check(true);
    std::cout<<"TREE_TRACKER_ORIGINAL=PASS checks="<<checks<<'\n';
}
'''.replace('BODIES',body)
with tempfile.TemporaryDirectory(prefix='discogger-tree-tracker-') as tmp:
    cpp=Path(tmp)/'tracker.cpp';exe=Path(tmp)/('tracker.exe' if a.compiler=='cl' else 'tracker')
    cpp.write_text(source)
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'tracker.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie','-I'+str(ROOT),str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe)],cwd=tmp,check=True)
