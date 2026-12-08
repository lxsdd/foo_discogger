#!/usr/bin/env python3
"""Compile actual initial tracker selection method with synthetic SDK metadata."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, default=ROOT/'find_release_utils.h')
p.add_argument('--compiler', choices=['g++', 'clang++', 'cl'], default='g++')
p.add_argument('--case', choices=['all', 'mixed'], default='all')
a = p.parse_args()
text = a.source.read_text(encoding='utf-8-sig')
def method(signature):
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        if text[end] == '{': depth += 1
        elif text[end] == '}': depth -= 1
        end += 1
    return text[start:end]
body = method('bool init_tracker_tags(')
source = r'''
#include "discogger_release_id.h"
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>
using std::size_t;
constexpr size_t pfc_infinite = ~size_t(0);
#define TAG_RELEASE_ID "release"
#define TAG_MASTER_RELEASE_ID "master"
namespace pfc {
struct string8 : std::string {
    using std::string::string;
    using std::string::operator=;
    size_t get_length() const { return size(); }
    operator const char*() const { return c_str(); }
    void replace_char(char a,char b){std::replace(begin(),end(),a,b);}
};
}
[[maybe_unused]] static bool is_number(const char* x){return x&&*x&&std::string(x).find_first_not_of("0123456789")==std::string::npos;}
static pfc::string8 trim(pfc::string8 x){return x;}
static void split(const pfc::string8& s,const char*,int,std::vector<pfc::string8>& out){out.push_back(s);}
struct file_info_impl {
    std::map<std::string,std::vector<std::string>> fields;
    size_t meta_get_count_by_name(const char* k) const {auto i=fields.find(k);return i==fields.end()?0:i->second.size();}
    const char* meta_get(const char* k,size_t n) const {auto i=fields.find(k);return i==fields.end()||n>=i->second.size()?nullptr:i->second[n].c_str();}
};
struct handle {
    bool readable=true;file_info_impl metadata;
    bool get_info(file_info_impl& out) const {if(!readable)return false;out=metadata;return true;}
    void format_title(void*,pfc::string8& out,int,void*)const{out="";}
};
using metadb_handle_ptr=std::shared_ptr<handle>;
struct metadb_handle_list : std::vector<metadb_handle_ptr>{
    using std::vector<metadb_handle_ptr>::vector;
    size_t get_count()const{return size();}
};
struct fake_discogs {
    int dc_artist_id_script=0;
    bool file_info_get_tag(metadb_handle_ptr,file_info_impl& f,const char* k,pfc::string8& value){const char* v=f.meta_get(k,0);if(!v)return false;value=v;return true;}
};
static fake_discogs service;
static auto* g_discogs=&service;
struct mounted_param{};
struct id_tracer{
    size_t artist_id=pfc_infinite,master_id=pfc_infinite,release_id=pfc_infinite;
    size_t artist_i=pfc_infinite,master_i=pfc_infinite,artist_pos=pfc_infinite,master_pos=pfc_infinite,release_pos=pfc_infinite;
    mounted_param release_i;
    bool artist_tag=false,master_tag=false,release_tag=false;
    std::vector<size_t> vmulti_artist_ids;
    void register_artist(pfc::string8,size_t&,std::vector<size_t>&){}
    bool has_amr()const{return artist_tag&&release_tag;}
BODY
};
int main(int argc,char** argv){
    assert(argc==2);const std::string mode=argv[1];
    unsigned checks=0;
    auto check=[&](bool ok){assert(ok);++checks;};
    auto a=std::make_shared<handle>(),b=std::make_shared<handle>();
    auto set=[](const auto& h,const char* k,const char* v){if(v)h->metadata.fields[k]={v};else h->metadata.fields.erase(k);};
    auto run=[&](id_tracer& t,const char* r1,const char* r2,const char* m1,const char* m2){set(a,TAG_RELEASE_ID,r1);set(b,TAG_RELEASE_ID,r2);set(a,TAG_MASTER_RELEASE_ID,m1);set(b,TAG_MASTER_RELEASE_ID,m2);t.init_tracker_tags({a,b});};
    auto no_release=[](const id_tracer& t){return !t.release_tag&&t.release_id==pfc_infinite;};
    auto no_master=[](const id_tracer& t){return !t.master_tag&&t.master_id==pfc_infinite;};
    id_tracer t;
    run(t,"101","102","201","201");check(no_release(t)&&t.master_id==201);
    if(mode=="mixed")return 0;
    run(t,"101","000101","201","000201");check(t.release_tag&&t.release_id==101&&t.master_tag&&t.master_id==201);
    run(t,"101",nullptr,"201","201");check(no_release(t));
    run(t,nullptr,"101","201","201");check(no_release(t));
    run(t,"101","101","201","202");check(t.release_id==101&&no_master(t));
    run(t,"101","101",nullptr,"201");check(t.release_id==101&&no_master(t));
    run(t,"101","2147483648","201","201");check(no_release(t));
    run(t,"101","101junk","201","201");check(no_release(t));
    run(t,"101","0","201","201");check(no_release(t));
    run(t,"101","101","201","201");b->metadata.fields[TAG_RELEASE_ID].push_back("102");t.init_tracker_tags({a,b});check(no_release(t));
    b->metadata.fields[TAG_RELEASE_ID]={"101"};b->readable=false;t.init_tracker_tags({a,b});check(no_release(t)&&no_master(t));b->readable=true;
    t.init_tracker_tags({a,nullptr});check(no_release(t)&&no_master(t));
    t.init_tracker_tags({a});check(t.release_id==101&&t.master_id==201);
    t.init_tracker_tags({});check(no_release(t)&&no_master(t));
    run(t,"101","102","201","201");t.init_tracker_tags({b,a});check(no_release(t));
    t.master_i=t.master_pos=t.release_pos=5;t.init_tracker_tags({a,b});check(t.master_i==pfc_infinite&&t.master_pos==pfc_infinite&&t.release_pos==pfc_infinite);
    std::cout<<"TRACKER_SELECTION_ORIGINAL=PASS checks="<<checks<<'\n';
}
'''.replace('BODY',body)
with tempfile.TemporaryDirectory(prefix='discogger-tracker-selection-') as tmp:
    cpp=Path(tmp)/'tracker.cpp';exe=Path(tmp)/('tracker.exe' if a.compiler=='cl' else 'tracker')
    cpp.write_text(source)
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'tracker.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie','-I'+str(ROOT),str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe),a.case],cwd=tmp,check=True)
