#!/usr/bin/env python3
"""Exercise actual parseMasterVersions/stageMasterVersionPages with synthetic SDK/JSON boundaries."""
import argparse
import os
import subprocess
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, default=ROOT/'discogs.cpp')
p.add_argument('--baseline', action='store_true')
p.add_argument('--compiler', choices=['g++','clang++','cl'], default='g++')
a = p.parse_args()
s = a.source.read_text(encoding='utf-8-sig')
start = s.index('void Discogs::parseMasterVersions(')
end = s.find('void Discogs::parseArtist(',start)
if end < 0: end=len(s)
methods=s[start:end]
pre=r'''
#include "discogger_master_versions.h"
#include "discogger_master_page_transaction.h"
#include "discogger_release_id.h"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <unordered_set>
#include <vector>
namespace pfc {
struct string8 {
    std::string s;
    string8()=default;
    string8(const char* x):s(x){}
    const char* c_str() const {return s.c_str();}
    const char* get_ptr() const {return s.c_str();}
    operator const char*() const {return s.c_str();}
    bool equals(const string8& other)const{return s==other.s;}
    bool operator==(const string8& other)const{return s==other.s;}
    size_t get_length()const{return s.size();}
};
template<class T> struct array_t:std::vector<T>{
    size_t get_count()const{return this->size();}
    void append_single(T x){this->push_back(std::move(x));}
    void move_from(array_t& x){*this=std::move(x);}
};
}
struct json_t {
    enum kind {object,array,invalid} type=object;
    std::string id,title;
    std::vector<json_t> children;
};
json_t* json_object_get(json_t* root,const char*){return root->children.empty()?nullptr:&root->children[0];}
bool json_is_array(const json_t* j){return j&&j->type==json_t::array;}
bool json_is_object(const json_t* j){return j&&j->type==json_t::object;}
size_t json_array_size(const json_t* j){return j->children.size();}
json_t* json_array_get(const json_t* j,size_t i){return const_cast<json_t*>(&j->children.at(i));}
pfc::string8 JSONAttributeString(const json_t* j,const char* key){
    const std::string field(key);
    if(field=="id")return j->id.c_str();
    if(field=="title")return j->title.c_str();
    return "";
}
pfc::string8 JSONAttributeStringArray(const json_t*,const char*){return "";}
pfc::string8 getYearFromReleased(const pfc::string8&){return "";}
struct foo_discogs_exception:std::runtime_error{using std::runtime_error::runtime_error;};
enum SearchMode { DEFAULT_SEARCH=0,VA=1,AT=2,VA_AUTO_LOAD=4 };
struct MasterRelease;using MasterRelease_ptr=std::shared_ptr<MasterRelease>;
struct Release {
    pfc::string8 id,title,master_id,search_labels,search_major_formats,search_formats,search_catno,release_year,country;
    bool loaded_preview=false;int db_total_tracks=0;
    explicit Release(const char* x):id(x){}
    void set_master_release(const MasterRelease_ptr&){throw std::runtime_error("unexpected canonical cache mutation");}
};using Release_ptr=std::shared_ptr<Release>;
struct MasterRelease {
    pfc::string8 id;bool loaded_releases=false;pfc::array_t<Release_ptr> sub_releases;
    explicit MasterRelease(const char* x):id(x){}
};
size_t encode_mr(size_t a,size_t b){return a+b;}
struct no_cache {
    Release_ptr get_release(size_t){throw std::runtime_error("unexpected cache lookup");}
    MasterRelease_ptr get_master_release(size_t){throw std::runtime_error("unexpected master lookup");}
} no_cache_instance;
no_cache* discogs_interface=&no_cache_instance;
namespace Discogs {
void parseMasterVersions(json_t*,MasterRelease*,int,bool);
MasterRelease_ptr stageMasterVersionPages(const MasterRelease&,const std::vector<json_t*>&,int,const std::function<void()>&);
}
'''
post=r'''
json_t page(std::initializer_list<const char*> ids){
    json_t root;json_t arr;arr.type=json_t::array;
    for(auto id:ids){json_t row;row.id=id;row.title=std::string("title-")+id;arr.children.push_back(std::move(row));}
    root.children.push_back(std::move(arr));return root;
}
std::vector<std::string> ids(const MasterRelease& m){std::vector<std::string> result;for(const auto& r:m.sub_releases)result.push_back(r->id.s);return result;}
int main(int argc,char** argv){
    unsigned checks=0;
    const auto check=[&](bool ok){if(!ok)throw std::runtime_error("check "+std::to_string(checks+1));++checks;};
    auto p1=page({"42","43"}), p2=page({"44","45"}), empty=page({}), dupe=page({"00042"}), invalid=page({"bad"});
    const std::vector<json_t*> good{&p1,&p2};
    const auto noop=[]{};
    MasterRelease none("10");
    const auto load=[&](const MasterRelease& m,const std::vector<json_t*>& pages,int mode){return Discogs::stageMasterVersionPages(m,pages,mode,noop);};
    const std::vector<std::string> all{"42","43","44","45"};
    try {
        if(argc>1){
            const std::string probe=argv[1];
            if(probe=="same-page") check(ids(*load(none,{&p1},AT))==std::vector<std::string>{"42","43"});
            else if(probe=="cross-page") check(ids(*load(none,good,AT))==all);
            else if(probe=="combined") check(ids(*load(none,{&empty,&p1,&p2},AT|VA))==all);
            return 0;
        }
        for(int mode:{0,1,2,3,6,7}){
            auto got=load(none,good,mode);
            check(ids(*got)==all);
            check(none.sub_releases.empty()&&!none.loaded_releases);
            check(got->sub_releases[2]->master_id.s=="10"&&got->sub_releases[2]->loaded_preview);
        }
        check(ids(*load(none,{&p1},AT))==std::vector<std::string>{"42","43"});
        check(ids(*load(none,{&empty,&p1,&p2},AT|VA))==all);
        check(load(none,{&empty},AT)->sub_releases.empty());
        MasterRelease partial("10");const auto old=std::make_shared<Release>("44");old->title="old";partial.sub_releases.append_single(old);
        auto selected=load(partial,good,AT);
        check(ids(*selected)==std::vector<std::string>{"44"});
        check(selected->sub_releases[0]!=old&&selected->sub_releases[0]->title.s=="title-44");
        check(old->title.s=="old"&&!old->loaded_preview);
        check(ids(*load(partial,good,0))==all);
        for(auto bad:{std::vector<json_t*>{&p1,&dupe},std::vector<json_t*>{&p1,&invalid}}){
            for(int mode:{0,2,3}){
                bool caught=false;try{(void)load(none,bad,mode);}catch(const foo_discogs_exception&){caught=true;}
                check(caught&&none.sub_releases.empty());
            }
        }
        for(int stop:{1,2,3,4,8}){
            int calls=0;bool caught=false;
            try{(void)Discogs::stageMasterVersionPages(none,good,AT,[&]{if(++calls==stop)throw std::runtime_error("abort");});}catch(const std::runtime_error&){caught=true;}
            check(caught&&calls==stop&&none.sub_releases.empty());
        }
        std::cout<<"MASTER_SCOPE_ORIGINAL_PASS checks="<<checks<<'\n';return 0;
    } catch(const std::exception& e){std::cerr<<"MASTER_SCOPE_FAIL "<<e.what()<<'\n';return 1;}
}
'''
with tempfile.TemporaryDirectory(prefix='discogger-master-scope-') as d:
    cpp=Path(d)/'test.cpp';exe=Path(d)/('test.exe' if a.compiler=='cl' else 'test')
    cpp.write_text(pre+methods+post,encoding='utf-8')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/utf-8','/W4','/WX','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(d)/'test.obj')]
    else:
        cmd=[a.compiler,'-I',str(ROOT),'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=d,check=True)
    if a.baseline:
        for probe in ['same-page','cross-page','combined']:
            if subprocess.run([str(exe),probe],cwd=d).returncode!=1: raise SystemExit('Unexpected baseline result: '+probe)
            print('BASELINE_REPRODUCED',probe)
    else: raise SystemExit(subprocess.run([str(exe)],cwd=d).returncode)
