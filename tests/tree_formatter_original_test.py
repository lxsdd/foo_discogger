#!/usr/bin/env python3
"""Compile the actual row formatter and packed coordinate type, with synthetic SDK boundaries."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--compiler', choices=['g++', 'cl'], default='g++')
p.add_argument('--source', type=Path, default=ROOT/'find_release_tree.cpp')
a = p.parse_args()
text = a.source.read_text(encoding='utf-8-sig')
start = text.index('pfc::string8 CFindReleaseTree::run_hook_columns(')
body = text[start:text.index('void CFindReleaseTree::rebuild_treeview()', start)].strip()
text = (ROOT/'find_release_utils.h').read_text(encoding='utf-8-sig')
start = text.index('const struct mounted_param {')
coordinate = text[start:text.index('\n};', start)+3].replace('const struct mounted_param {','struct mounted_param {',1)
fixture = r'''
#include <cassert>
#include <climits>
#include <cstdint>
#include <functional>
#include <iostream>
#include <list>
#include <memory>
#include <stdexcept>
struct exception_aborted {};
struct foo_discogs_exception {};
#include <string>
#include <string_view>
#include <vector>
#include "discogger_tree_snapshot.h"
#include "discogger_release_id.h"
using LPARAM=std::intptr_t; using t_size=std::size_t;
#define HIWORD(x) (static_cast<unsigned>((x) >> 16) & 0xffffU)
#define LOWORD(x) (static_cast<unsigned>(x) & 0xffffU)
COORDINATE_BODY
namespace pfc {
struct string8 {
    std::string s;
    string8()=default;
    size_t get_length() const { return s.size(); }
    string8(const char* x):s(x){}
    const char* get_ptr() const{return s.c_str();}
    operator const char*() const{return get_ptr();}
    string8& operator<<(const string8& other){s+=other.s;return *this;}
    bool operator!=(const string8& other)const{return s!=other.s;}
    bool operator==(const string8& other)const{return s==other.s;}
};
}
template<class T> struct Array:std::vector<T>{using std::vector<T>::operator=;size_t get_count()const{return this->size();}};
struct Release{pfc::string8 id,title;}; using Release_ptr=std::shared_ptr<Release>;
struct MasterRelease{pfc::string8 id,title;Array<Release_ptr> sub_releases;bool loaded_releases=false;};using MasterRelease_ptr=std::shared_ptr<MasterRelease>;
struct Artist{pfc::string8 id;Array<MasterRelease_ptr> master_releases;Array<Release_ptr> releases;};using Artist_ptr=std::shared_ptr<Artist>;
struct row_col_data{int id=-1;std::list<std::pair<int,pfc::string8>> col_data_list;};
struct titleformat_hook_impl_multiformat{
    const Artist_ptr* artist;const MasterRelease_ptr* master=nullptr;const Release_ptr* release=nullptr;
    explicit titleformat_hook_impl_multiformat(const Artist_ptr* a):artist(a){}
    void set_master(const MasterRelease_ptr* m){master=m;}
    void set_release(const Release_ptr* r){release=r;}
};
static unsigned calls=0;
static std::function<void()> during;
struct Format {
    std::string kind;
    void run_hook(int,void*,titleformat_hook_impl_multiformat* h,pfc::string8& out,void*) {
        ++calls;
        if(during)during();
        out.s=kind+"/"+(*h->artist)->id.s+"/"+(h->master?(*h->master)->title.s:"-")+"/"+(h->release?(*h->release)->title.s:"-");
    }
};
struct Conf{std::shared_ptr<Format> search_master_format_string=std::make_shared<Format>(Format{"master"});std::shared_ptr<Format> search_master_sub_format_string=std::make_shared<Format>(Format{"child"});std::shared_ptr<Format> search_release_format_string=std::make_shared<Format>(Format{"standalone"});} CONF;
struct file_info_impl {};
struct CFindReleaseTree{
    Artist_ptr m_find_release_artist;
    int m_location=0;
    pfc::string8 run_hook_columns(row_col_data&,int,const MasterRelease_ptr& =nullptr);
};
METHOD_BODY
static int root(size_t m){return static_cast<int>(mounted_param(m,~size_t(0),true,false).lparam());}
static int child(size_t m,size_t i){return static_cast<int>(mounted_param(m,i,true,true).lparam());}
static int standalone(size_t i){return static_cast<int>(mounted_param(~size_t(0),i,false,true).lparam());}
static Release_ptr rel(const char* id,const char* title){auto r=std::make_shared<Release>();r->id=id;r->title=title;return r;}
static MasterRelease_ptr master(const char* id,const char* title){auto m=std::make_shared<MasterRelease>();m->id=id;m->title=title;return m;}
static unsigned checks=0;
static void check(bool b){if(!b)throw std::runtime_error("check "+std::to_string(checks+1));++checks;}
int main(){
    CFindReleaseTree t;row_col_data row;auto artist=std::make_shared<Artist>();artist->id="500";auto a=master("100","M-A"),b=master("200","M-B");
    a->sub_releases={rel("101","A1"),rel("102","A2")};b->sub_releases={rel("201","B1")};artist->master_releases={a,b};artist->releases={rel("300","S1")};t.m_find_release_artist=artist;
    check(t.run_hook_columns(row,root(1)).s=="master/500/M-B/-"&&row.id==200);
    check(t.run_hook_columns(row,child(0,1)).s=="child/500/M-A/A2"&&row.id==102);
    check(t.run_hook_columns(row,standalone(0)).s=="standalone/500/-/S1"&&row.id==300);
    check(t.run_hook_columns(row,root(0)).s=="master/500/M-A/-"&&row.id==100);
    check(t.run_hook_columns(row,child(1,0)).s=="child/500/M-B/B1"&&row.id==201);
    auto stage=master("100","worker preview");stage->loaded_releases=true;
    stage->sub_releases={rel("102","new A2"),rel("101","new A1"),rel("104","new A4")};
    check(t.run_hook_columns(row,child(0,0),stage).s=="child/500/M-A/new A2"&&row.id==102);
    check(t.run_hook_columns(row,child(0,2),stage).s=="child/500/M-A/new A4"&&row.id==104);
    check(a->sub_releases.size()==2&&a->sub_releases[0]->id.s=="101"&&!a->loaded_releases);
    const auto unavailable=[&](int key,const MasterRelease_ptr& s=nullptr){
        const auto before=calls;auto text=t.run_hook_columns(row,key,s);
        check(row.id==-1&&text.s=="[Release unavailable]"&&row.col_data_list.size()==1&&calls==before);
    };
    unavailable(child(1,0),stage);unavailable(root(0),stage);unavailable(standalone(0),stage);
    unavailable(child(0,3),stage);unavailable(child(0,2));unavailable(-1);unavailable(root(2));unavailable(standalone(1));
    stage->loaded_releases=false;unavailable(child(0,0),stage);stage->loaded_releases=true;
    a->loaded_releases=true;unavailable(child(0,0),a);a->loaded_releases=false;
    stage->sub_releases[0].reset();unavailable(child(0,0),stage);stage->sub_releases[0]=rel("00102","padded");
    check(t.run_hook_columns(row,child(0,0),stage).s=="child/500/M-A/padded"&&row.id==102);
    for(const char* invalid:{"", "0", "-1", "12x", "2147483648"}){stage->sub_releases[0]->id=invalid;unavailable(child(0,0),stage);}
    stage->sub_releases[0]->id="102";
    // While the script executes, replace the manager's artist and the stage's
    // array element. Local shared pointers retain the accepted exact objects.
    auto replacement=std::make_shared<Artist>();replacement->id="600";
    during=[&]{t.m_find_release_artist=replacement;stage->sub_releases[0]=rel("999","replacement");};
    check(t.run_hook_columns(row,child(0,0),stage).s=="child/500/M-A/padded"&&row.id==102);
    during={};t.m_find_release_artist=artist;
    // Independent receiver regression: a nested formatter call must not
    // replace the outer call's artist/master/release hook context.
    const auto before_nested=calls;
    bool nested=false;
    during=[&]{
        if(nested)return;
        nested=true;
        row_col_data inner;
        check(t.run_hook_columns(inner,child(1,0)).s=="child/500/M-B/B1"&&inner.id==201);
    };
    check(t.run_hook_columns(row,root(0)).s=="master/500/M-A/-"&&row.id==100);
    during={};
    check(calls==before_nested+2);
    during=[] {throw foo_discogs_exception{};};
    check(t.run_hook_columns(row,root(0)).s=="M-A" && row.id==100);
    during=[] {throw exception_aborted{};};
    bool stopped=false;
    try{t.run_hook_columns(row,root(0));}catch(const exception_aborted&){stopped=true;}
    check(stopped && row.id==-1 && row.col_data_list.empty());
    // Formatting failure propagates; no valid row can be published.
    during=[] {throw std::runtime_error("synthetic formatter failure");};
    bool caught=false;try{t.run_hook_columns(row,child(0,0),stage);}catch(const std::runtime_error&){caught=true;}
    check(caught&&row.id==-1&&row.col_data_list.empty());during={};
    t.m_find_release_artist.reset();unavailable(root(0));t.m_find_release_artist=artist;
    auto saved=artist->master_releases[0];artist->master_releases[0].reset();unavailable(child(0,0),stage);artist->master_releases[0]=saved;
    check(t.run_hook_columns(row,root(0)).s=="master/500/M-A/-"&&row.id==100);
    a->id="invalid";stage->id="invalid";unavailable(child(0,0),stage);unavailable(child(0,0));
    a->id="100";stage->id="100";
    std::cout<<"R11_FORMATTER_ORIGINAL_METHOD_PASS checks="<<checks<<"\n";
}

'''.replace('COORDINATE_BODY', coordinate).replace('METHOD_BODY', body)
with tempfile.TemporaryDirectory(prefix='discogger-formatter-') as tmp:
    cpp=Path(tmp)/'formatter.cpp'; exe=Path(tmp)/('formatter.exe' if a.compiler=='cl' else 'formatter')
    cpp.write_text(fixture, encoding='utf-8')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'formatter.obj')]
    else:
        cmd=['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie','-I',str(ROOT),str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe)],cwd=tmp,check=True)
