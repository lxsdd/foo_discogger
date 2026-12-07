#!/usr/bin/env python3
"""Exercise the exact transformed modeless task lifecycle, with synthetic SDK boundaries."""
import argparse, os, pathlib, subprocess, sys, tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--source',type=pathlib.Path);args=p.parse_args()
if not args.source: p.error('--source is required (actual candidate task source)')
source=args.source.read_text(encoding='utf-8-sig'); a=source.index('void expand_master_release_process_callback::start('); b=source.index('void tree_apply_filter_process_callback::start(',a); method=source[a:b]
pre=r'''
#include "discogger_version_requests.h"
#include <cassert>
#include <iostream>
#include <stdexcept>
#include <vector>
using HWND=int;
namespace core_api {bool is_main_thread(){return true;}}
#define PFC_ASSERT(x) assert(x)
namespace pfc {struct string8 {std::string value; string8()=default;string8(const char*s):value(s){}string8(std::string s):value(std::move(s)){}const char*get_ptr()const{return value.c_str();}bool equals(const string8&o)const{return value==o.value;} };}
std::string filter="title", edit="123";bool filter_live=true, edit_live=true;
bool IsWindow(HWND w){return w==1||(w==2&&filter_live)||((w==3||w==4)&&edit_live);}
pfc::string8 uGetWindowText(HWND w){return w==2?filter:edit;}
pfc::string8 trim(pfc::string8 s){return s;}
struct threaded_process_status{void set_item(const char*){}};using fake_threaded_process_status=threaded_process_status;
struct abort_callback{void check(){}};using abort_callback_dummy=abort_callback;
struct Release{int id=1;static inline bool fail_copy=false;Release()=default;Release(const Release& other):id(other.id){if(fail_copy)throw std::runtime_error("child copy");}};using Release_ptr=std::shared_ptr<Release>;
struct versions:std::vector<Release_ptr>{void append_single(Release_ptr r){push_back(std::move(r));}};
struct MasterRelease{pfc::string8 id;versions sub_releases;bool loaded_releases=false;explicit MasterRelease(const char*s):id(s){}void load_releases(threaded_process_status&,abort_callback&,bool,pfc::string8,int,int,bool){loaded_releases=true;}};using MasterRelease_ptr=std::shared_ptr<MasterRelease>;
struct fake_tree {int generation=7;int current_cache_generation(){return generation;}};
struct CFindReleaseDialog{fake_tree m_dctree;HWND m_hWnd=1,m_edit_filter=2,m_edit_release=3;std::uint64_t search=1,ft=2,edit_epoch=1;size_t mode=3;int publications=0;bool allow=false,fail_publish=false;discogger_async::version_request_registry m_version_requests;auto current_search_request(){return search;}auto current_filter_request(){return ft;}auto current_release_edit_request(){return edit_epoch;}bool is_current_search_request(std::uint64_t n){return search==n;}bool is_current_filter_request(std::uint64_t n){return ft==n;}size_t GetSearchMode(){return mode;}void on_expand_master_release_done(const MasterRelease_ptr&,int,threaded_process_status&,abort_callback&,const MasterRelease_ptr&,bool a){if(fail_publish)throw std::runtime_error("publish");++publications;allow=a;}};
struct globals{CFindReleaseDialog* find_release_dialog=nullptr;} global;globals* g_discogs=&global;
struct expand_master_release_process_callback;
struct threaded_process{static constexpr int flag_show_item=1,flag_show_delayed=2;static inline int starts=0;static inline bool fail=false;static void g_run_modeless(expand_master_release_process_callback*,int,HWND,const char*){if(fail)throw std::runtime_error("start");++starts;}};
struct expand_master_release_process_callback{MasterRelease_ptr m_master_release,m_staged_master;int m_pos=0,m_query_mode=3;HWND m_owner_window=0;pfc::string8 m_offlineArtist_id="12",m_filter_text,m_release_edit_text;HWND m_release_edit_window=0;std::uint64_t m_release_edit_ticket=0;std::uint64_t m_search_ticket=0,m_filter_ticket=0;discogger_async::version_request_registry::lease m_version_request;explicit expand_master_release_process_callback(MasterRelease_ptr m):m_master_release(std::move(m)){}int get_dbfetcher(){return 0;}void start(HWND);void safe_run(threaded_process_status&,abort_callback&);void on_success(HWND);void on_abort(HWND);void on_error(HWND);void complete(){threaded_process_status s;abort_callback a;safe_run(s,a);on_success(1);}};
'''
post=r'''
int main(){unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::cerr<<"FAIL "<<__LINE__<<'\n';return 1;}}while(false)
 CFindReleaseDialog dialog; global.find_release_dialog=&dialog; auto master=std::make_shared<MasterRelease>("10");master->sub_releases.push_back(std::make_shared<Release>());
 {expand_master_release_process_callback a(master),b(master);a.start(1);CHECK(a.m_version_request&&a.m_staged_master);CHECK(a.m_staged_master->sub_releases[0]!=master->sub_releases[0]);b.start(1);CHECK(!b.m_version_request&&!b.m_staged_master&&threaded_process::starts==1);a.complete();CHECK(dialog.publications==1&&dialog.allow&&!a.m_version_request);a.on_success(1);CHECK(dialog.publications==1);b.start(1);CHECK(b.m_version_request&&threaded_process::starts==2);b.on_abort(1);CHECK(!b.m_version_request);}
 {expand_master_release_process_callback a(master);threaded_process::fail=true;try{a.start(1);CHECK(false);}catch(const std::runtime_error&){}CHECK(!a.m_version_request);threaded_process::fail=false;a.start(1);CHECK(a.m_version_request);a.on_error(1);CHECK(!a.m_version_request);}
 {expand_master_release_process_callback a(master),b(master);a.start(1);++dialog.search;b.start(1);CHECK(a.m_version_request&&b.m_version_request);auto count=dialog.publications;a.complete();CHECK(dialog.publications==count&&!a.m_version_request);b.complete();CHECK(dialog.publications==count+1);}
 {expand_master_release_process_callback a(master);a.start(1);auto count=dialog.publications;CFindReleaseDialog replacement;replacement.search=dialog.search;replacement.ft=dialog.ft;global.find_release_dialog=&replacement;a.complete();CHECK(replacement.publications==0&&!a.m_version_request);CHECK(dialog.publications==count);global.find_release_dialog=&dialog;}
 {expand_master_release_process_callback a(master),b(master);a.start(1);++dialog.m_dctree.generation;b.start(1);CHECK(a.m_version_request&&b.m_version_request);auto count=dialog.publications;a.complete();CHECK(dialog.publications==count&&!a.m_version_request);b.complete();CHECK(dialog.publications==count+1);}
 {expand_master_release_process_callback a(master);a.start(1);edit="manual";a.complete();CHECK(!dialog.allow&&!a.m_version_request);edit="123";}
 {expand_master_release_process_callback a(master);a.start(1);++dialog.edit_epoch;edit="manual";++dialog.edit_epoch;edit="123";a.complete();CHECK(!dialog.allow&&!a.m_version_request);}
 {expand_master_release_process_callback a(master);a.start(1);dialog.m_edit_release=4;a.complete();CHECK(!dialog.allow&&!a.m_version_request);dialog.m_edit_release=3;}
 {expand_master_release_process_callback a(master);a.start(1);edit_live=false;a.complete();CHECK(!dialog.allow&&!a.m_version_request);edit_live=true;}
 {expand_master_release_process_callback a(master);a.start(1);filter="changed";auto count=dialog.publications;a.complete();CHECK(dialog.publications==count&&!a.m_version_request);filter="title";}
 {expand_master_release_process_callback a(master);a.start(1);dialog.fail_publish=true;try{a.complete();CHECK(false);}catch(const std::runtime_error&){}CHECK(!a.m_version_request);dialog.fail_publish=false;}
 {expand_master_release_process_callback a(master);filter_live=false;a.start(1);CHECK(!a.m_version_request);filter_live=true;a.start(5);CHECK(!a.m_version_request);master->loaded_releases=true;a.start(1);CHECK(!a.m_version_request);master->loaded_releases=false;}
 {expand_master_release_process_callback a(master),b(master);a.start(1);a.on_error(1);b.start(1);CHECK(b.m_version_request);a.on_abort(1);CHECK(dialog.m_version_requests.owns(b.m_version_request));b.on_abort(1);}
 {auto separate=std::make_shared<MasterRelease>("11");expand_master_release_process_callback a(master),b(separate);b.start(1);CHECK(b.m_version_request);Release::fail_copy=true;try{a.start(1);CHECK(false);}catch(const std::runtime_error&){}Release::fail_copy=false;CHECK(!a.m_version_request&&dialog.m_version_requests.owns(b.m_version_request));a.start(1);CHECK(a.m_version_request&&a.m_staged_master->sub_releases[0]!=master->sub_releases[0]);a.on_abort(1);b.on_error(1);}
 std::cout<<"VERSION_CALLBACKS_MOCK_PASS checks="<<checks<<'\n';
}
'''
with tempfile.TemporaryDirectory() as d:
    src=pathlib.Path(d)/'test.cpp';exe=pathlib.Path(d)/'test';src.write_text(pre+method+post)
    subprocess.run([os.environ.get('CXX','g++'),'-I',str(ROOT),'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-Wno-unused-parameter','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie',str(src),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
