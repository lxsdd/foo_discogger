#!/usr/bin/env python3
"""Compile original matching publication, title veto and location/count guards.
SDK-shaped values and preceding route decisions are synthetic; no host/media writes.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser()
p.add_argument('--entry-source',type=Path,default=ROOT/'tag_writer.cpp')
p.add_argument('--helper-source',type=Path,default=ROOT/'tag_writer.cpp')
p.add_argument('--compiler',choices=['g++','cl'],default='g++')
p.add_argument('--case',choices=['all','veto','null-disc'],default='all')
a=p.parse_args()
def method(text, signature):
 start=text.index(signature); opening=text.index('{',start); depth=1; end=opening+1
 while depth:
  if text[end]=='{':depth+=1
  elif text[end]=='}':depth-=1
  end+=1
 return text[start:end]
entry=method(a.entry_source.read_text(encoding='utf-8-sig'),'void TagWriter::match_tracks(')
helper=method(a.helper_source.read_text(encoding='utf-8-sig'),'bool TagWriter::conflicting_track_title_hints(')
location=method((ROOT/'tag_writer.cpp').read_text(encoding='utf-8-sig'),'bool valid_enabled_track_mapping(')
count=method((ROOT/'discogs.h').read_text(encoding='utf-8-sig'),'size_t get_total_track_count() const')
harness=r'''
#include "discogger_search_fallback.h"
#include "discogger_result_alignment.h"
#include "discogger_match_policy.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <memory>
#include <vector>
using discogger_match_policy::review_reason;
template<class T> struct list:std::vector<T>{using std::vector<T>::vector;size_t get_count()const{return this->size();}size_t get_size()const{return this->size();}};
struct Track{std::string title;};
struct Disc{list<std::shared_ptr<Track>> tracks;};
struct Release{list<std::shared_ptr<Disc>> discs; COUNT };
using Release_ptr=std::shared_ptr<Release>;
struct track_mapping{bool enabled=true;int discogs_disc=0,discogs_track=0;size_t file_index=0;};
using track_mappings_list_type=list<track_mapping>;
LOCATION
struct file_info_impl{
 std::vector<std::string> titles;
 size_t meta_get_count_by_name(const char* key)const{assert(std::strcmp(key,"TITLE")==0);return titles.size();}
 const char* meta_get(const char* key,size_t index)const{assert(std::strcmp(key,"TITLE")==0);return titles.at(index).c_str();}
};
struct Item{file_info_impl info;bool readable=true;bool get_info(file_info_impl& out)const{if(!readable)return false;out=info;return true;}};
struct Manager{list<std::shared_ptr<Item>> items;};
struct{bool match_tracks_using_number=false;} CONF;
#define MATCH_SUCCESS 0
#define MATCH_FAIL 1
#define MATCH_ASSUME 2
struct TagWriter{
 Release_ptr release=std::make_shared<Release>();
 std::shared_ptr<Manager> m_finfo_manager=std::make_shared<Manager>();
 track_mappings_list_type m_track_mappings,route_candidate;
 int route_status=MATCH_SUCCESS,m_match_status=-1;
 review_reason prior=review_reason::none,m_match_review_reason=review_reason::none;
 bool numbers=true,version=false,edition=true;
 int route_discogs_track_order(track_mappings_list_type& candidate,review_reason& reason){candidate=route_candidate;reason=prior;return route_status;}
 bool numbered_release_hints_match(const track_mappings_list_type&){return numbers;}
 bool conflicting_track_version_hints(const track_mappings_list_type&){return version;}
 bool compatible_local_release_hints(const track_mappings_list_type&,review_reason& reason){if(!edition)reason=review_reason::release_id;return edition;}
 void match_tracks();bool conflicting_track_title_hints(const track_mappings_list_type&);
};
ENTRY
HELPER
TagWriter fixture(std::vector<std::string> remote={"Sunrise","Sunset"},std::vector<std::string> local={"Sunrise","Sunset"}){
 TagWriter w;auto disc=std::make_shared<Disc>();
 for(size_t n=0;n<remote.size();++n){disc->tracks.push_back(std::make_shared<Track>(Track{remote[n]}));}
 w.release->discs.push_back(disc);
 for(size_t n=0;n<local.size();++n){auto item=std::make_shared<Item>();item->info.titles={local[n]};w.m_finfo_manager->items.push_back(item);w.route_candidate.push_back({true,0,static_cast<int>(n),n});}
 return w;
}
void outcome(TagWriter& w,int status,review_reason reason){
 auto original=w.route_candidate;
 auto titles=w.m_finfo_manager->items[0]->info.titles;
 w.match_tracks();assert(w.m_match_status==status&&w.m_match_review_reason==reason);
 for(size_t n=0;n<w.m_track_mappings.size();++n){
  assert(w.m_track_mappings[n].enabled==(status!=MATCH_FAIL));
  assert(w.route_candidate[n].enabled==original[n].enabled);
  assert(w.route_candidate[n].discogs_disc==original[n].discogs_disc&&w.route_candidate[n].discogs_track==original[n].discogs_track);
 }
 assert(w.m_finfo_manager->items[0]->info.titles==titles);
}
int main(int argc,char** argv){
 assert(argc==2);std::string selected=argv[1];unsigned cases=0;
 if(selected=="veto"||selected=="all"){
  auto w=fixture({"Sunrise","Sunset"},{"Sunset","Sunrise"});
  outcome(w,MATCH_FAIL,review_reason::title);++cases;
 }
 if(selected=="null-disc"||selected=="all"){
  auto w=fixture();w.release->discs[0].reset();
  assert(w.conflicting_track_title_hints(w.route_candidate));++cases;
 }
 if(selected!="all"){std::cout<<"TITLE_VETO_ORIGINAL_PASS cases="<<cases<<'\n';return 0;}
 {auto w=fixture();outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=fixture({"Sunrise","Sunset"},{"Sunrise","Sunrise"});outcome(w,MATCH_FAIL,review_reason::title);++cases;
  w.m_finfo_manager->items[1]->info.titles={"Sunset"};outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=fixture({"Sunrise","Sunset"},{"Sunset","Sunrise"});w.route_status=MATCH_ASSUME;outcome(w,MATCH_FAIL,review_reason::title);++cases;}
 {auto w=fixture({"Sunrise","Sunset"},{"Sunset","Sunrise"});w.edition=false;outcome(w,MATCH_FAIL,review_reason::release_id);++cases;}
 {auto w=fixture({"Sunrise","Sunset"},{"Sunset","Sunrise"});w.version=true;outcome(w,MATCH_FAIL,review_reason::version);++cases;}
 {auto w=fixture({"Sunrise","Sunset"},{"Sunset","Sunrise"});CONF.match_tracks_using_number=true;w.numbers=false;outcome(w,MATCH_FAIL,review_reason::numbering);CONF.match_tracks_using_number=false;++cases;}
 for(auto remote:std::vector<std::vector<std::string>>{{"Sunset","Sunset"},{"Sunrise",""},{"Sunset","Sunset (Mix)"},{"Caf\xc3\xa9","Cafe"}}){
  auto w=fixture(remote,{remote[1],remote[0]});outcome(w,MATCH_SUCCESS,review_reason::none);++cases;
 }
 {auto w=fixture({"Sunrise","Sunset"},{"Unknown",""});outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=fixture({"Sunrise","Sunset"},{"Sunset","Sunset"});w.m_finfo_manager->items[0]->info.titles.push_back("Unrelated");outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=fixture();w.m_finfo_manager->items[1]->info.titles.clear();outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=fixture({"Sunrise","Sunset"},{"Sunset","Sunrise"});auto second=std::make_shared<Disc>();second->tracks.push_back(w.release->discs[0]->tracks[1]);w.release->discs[0]->tracks.pop_back();w.release->discs.push_back(second);w.route_candidate[1].discogs_disc=1;w.route_candidate[1].discogs_track=0;outcome(w,MATCH_FAIL,review_reason::title);++cases;}
 for(int which=0;which<8;++which){
  auto w=fixture();
  switch(which){case 0:w.route_candidate[1].discogs_disc=-1;break;case 1:w.route_candidate[1].discogs_track=-1;break;
   case 2:w.route_candidate[1].file_index=99;break;case 3:w.route_candidate[1].discogs_disc=99;break;
   case 4:w.release->discs[0]->tracks[1].reset();break;case 5:w.m_finfo_manager->items[1].reset();break;
   case 6:w.m_finfo_manager->items[1]->readable=false;break;case 7:w.route_candidate[1].enabled=false;break;}
  assert(w.conflicting_track_title_hints(w.route_candidate));++cases;
 }
 {auto w=fixture();w.release.reset();assert(w.conflicting_track_title_hints(w.route_candidate));++cases;}
 {auto w=fixture();w.m_finfo_manager.reset();assert(w.conflicting_track_title_hints(w.route_candidate));++cases;}
 const auto int_max=static_cast<size_t>((std::numeric_limits<int>::max)());
 assert(discogger_result_alignment::representable_track_coordinate(int_max));++cases;
 assert(!discogger_result_alignment::representable_track_coordinate(int_max+1));++cases;
 assert(!discogger_result_alignment::representable_track_coordinate((std::numeric_limits<size_t>::max)()));++cases;
 assert(cases==30);std::cout<<"TITLE_VETO_ORIGINAL_PASS cases="<<cases<<'\n';
}
'''.replace('COUNT',count).replace('LOCATION',location).replace('ENTRY',entry).replace('HELPER',helper)
with tempfile.TemporaryDirectory(prefix='discogger-title-') as tmp:
 cpp=Path(tmp)/'title.cpp';cpp.write_text(harness,encoding='utf-8')
 exe=Path(tmp)/('title.exe' if a.compiler=='cl' else 'title')
 cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/O2','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'title.obj')] if a.compiler=='cl' else ['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-O2','-I',str(ROOT),str(cpp),'-o',str(exe)]
 subprocess.run(cmd,check=True)
 subprocess.run([str(exe),a.case],check=True,timeout=10)
