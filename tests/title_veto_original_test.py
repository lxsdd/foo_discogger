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
p.add_argument('--case',choices=['all','veto','null-disc','topology-null','failure-clear'],default='all')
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
capture=method((ROOT/'tag_writer.cpp').read_text(encoding='utf-8-sig'),'matching_file_snapshot TagWriter::capture_matching_files(')
topology=method((ROOT/'tag_writer.cpp').read_text(encoding='utf-8-sig'),'bool TagWriter::matching_release_tree_ready() const')
review=method((ROOT/'tag_writer.cpp').read_text(encoding='utf-8-sig'),'discogger_match_policy::match_basis TagWriter::review_basis_for_pair(')
version_body=method((ROOT/'tag_writer.cpp').read_text(encoding='utf-8-sig'),'bool TagWriter::conflicting_track_version_hints(').replace('TagWriter::conflicting_track_version_hints(', 'TagWriter::actual_version_hints(', 1)
helper_snapshot='const matching_file_snapshot& snapshot' in helper
location=method((ROOT/'tag_writer.cpp').read_text(encoding='utf-8-sig'),'bool valid_enabled_track_mapping(')
count=method((ROOT/'discogs.h').read_text(encoding='utf-8-sig'),'size_t get_total_track_count() const')
harness=r'''
#include "discogger_search_fallback.h"
#include "discogger_result_alignment.h"
#include "discogger_match_policy.h"
#include "discogger_release_id.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
using discogger_match_policy::review_reason;
using discogger_match_policy::match_basis;
template<class T> struct list:std::vector<T>{using std::vector<T>::vector;size_t get_count()const{return this->size();}size_t get_size()const{return this->size();}void force_reset(){this->clear();}};
struct Credit{
 std::string id,name,anv,join,display;
 struct Encoded{std::string value;const std::string& get_cvalue()const{return value;}};
 Encoded get_name()const{return {display.empty()?name:display};}
};
struct Track{std::string title;bool has_explicit_track_artists=false;list<std::shared_ptr<Credit>> artists{};list<std::shared_ptr<Track>> hidden_tracks{};};
struct Disc{list<std::shared_ptr<Track>> tracks;};
using ReleaseTrack_ptr=std::shared_ptr<Track>;
struct Release{list<std::shared_ptr<Disc>> discs; bool loaded=true; std::string id="synthetic-release"; COUNT };
using Release_ptr=std::shared_ptr<Release>;
struct track_mapping{bool enabled=true;int discogs_disc=0,discogs_track=0;size_t file_index=0;match_basis basis=match_basis::none;};
using track_mappings_list_type=list<track_mapping>;
LOCATION
struct file_info_impl{
 std::vector<std::string> titles,artists;
 double length=0;
 std::vector<std::string> remixes{},versions{};
 double get_length()const{return length;}
 const std::vector<std::string>& values(const char* key)const{if(std::strcmp(key,"TITLE")==0)return titles;if(std::strcmp(key,"REMIX")==0)return remixes;if(std::strcmp(key,"VERSION")==0)return versions;assert(std::strcmp(key,"ARTIST")==0);return artists;}
 size_t meta_get_count_by_name(const char* key)const{return values(key).size();}
 const char* meta_get(const char* key,size_t index)const{return values(key).at(index).c_str();}
};
using matching_file_snapshot=std::vector<std::unique_ptr<const file_info_impl>>;
struct Item{file_info_impl info;bool readable=true,throw_read=false;mutable size_t reads=0;bool get_info(file_info_impl& out)const{++reads;if(throw_read)throw std::runtime_error("synthetic read failure");if(!readable)return false;out=info;return true;}};
using metadb_handle_ptr=std::shared_ptr<Item>;
using metadb_handle_list=list<metadb_handle_ptr>;
struct Manager{metadb_handle_list items;};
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
 struct match_review_record{metadb_handle_ptr file;ReleaseTrack_ptr target;int disc=-1,track=-1;match_basis basis=match_basis::none;};
 std::vector<match_review_record> m_match_review;
 std::string m_match_review_release_id;
 bool numbers=true,version=false,edition=true,change_after_capture=false,throw_route=false,replace_after_capture=false;
 unsigned route_calls=0;
 bool matching_release_tree_ready() const;
 matching_file_snapshot capture_matching_files(const metadb_handle_list&) const;
 matching_file_snapshot capture_matching_files() const{return capture_matching_files(m_finfo_manager?m_finfo_manager->items:metadb_handle_list{});}
 match_basis review_basis_for_pair(size_t,int,int) const;
 int route_discogs_track_order(track_mappings_list_type& candidate,review_reason& reason){++route_calls;candidate=route_candidate;if(throw_route)throw std::bad_alloc();reason=prior;return route_status;}
 int route_discogs_track_order(track_mappings_list_type& candidate,review_reason& reason,const matching_file_snapshot& snapshot){
  assert(snapshot.size()==m_finfo_manager->items.size());
  if(change_after_capture)m_finfo_manager->items[0]->info.titles={"Sunset"};
  if(replace_after_capture)m_finfo_manager->items[0]=std::make_shared<Item>(*m_finfo_manager->items[0]);
  return route_discogs_track_order(candidate,reason);
 }
 bool numbered_release_hints_match(const track_mappings_list_type&){return numbers;}
 bool numbered_release_hints_match(const track_mappings_list_type& mappings,const matching_file_snapshot&){return numbered_release_hints_match(mappings);}
 bool conflicting_track_version_hints(const track_mappings_list_type&){return version;}
 bool actual_version_hints(const track_mappings_list_type&,const matching_file_snapshot&);
 bool conflicting_track_version_hints(const track_mappings_list_type& mappings,const matching_file_snapshot& snapshot){return conflicting_track_version_hints(mappings)||actual_version_hints(mappings,snapshot);}
 bool compatible_local_release_hints(const track_mappings_list_type&,review_reason& reason){if(!edition)reason=review_reason::release_id;return edition;}
 bool compatible_local_release_hints(const track_mappings_list_type& mappings,review_reason& reason,const matching_file_snapshot&){return compatible_local_release_hints(mappings,reason);}
 void match_tracks();
 TITLE_DECL
};
TOPOLOGY
CAPTURE
ENTRY
HELPER
VERSION_BODY
REVIEW_METHOD
TagWriter fixture(std::vector<std::string> remote={"Sunrise","Sunset"},std::vector<std::string> local={"Sunrise","Sunset"}){
 TagWriter w;auto disc=std::make_shared<Disc>();
 for(size_t n=0;n<remote.size();++n){disc->tracks.push_back(std::make_shared<Track>(Track{remote[n]}));}
 w.release->discs.push_back(disc);
 for(size_t n=0;n<local.size();++n){auto item=std::make_shared<Item>();item->info.titles={local[n]};w.m_finfo_manager->items.push_back(item);w.route_candidate.push_back({true,0,static_cast<int>(n),n,match_basis::number});}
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
 if(selected=="topology-null"){
  auto w=fixture();w.route_status=MATCH_ASSUME;w.m_track_mappings=w.route_candidate;w.m_match_status=MATCH_SUCCESS;
  w.release->discs[0].reset();w.match_tracks();
  assert(w.m_match_status==MATCH_FAIL&&w.m_track_mappings.empty()&&w.route_calls==0);
  std::cout<<"MATCH_TOPOLOGY_EARLY_REJECTION_PASS\n";return 0;
 }
 if(selected=="failure-clear"){
  auto w=fixture();w.m_track_mappings=w.route_candidate;w.m_match_status=MATCH_SUCCESS;w.m_finfo_manager->items[0]->throw_read=true;
  bool threw=false;try{w.match_tracks();}catch(const std::runtime_error&){threw=true;}
  assert(threw&&w.m_match_status==MATCH_FAIL&&w.m_track_mappings.empty());
  std::cout<<"MATCH_FAILURE_CLEARS_OLD_APPROVAL_PASS\n";return 0;
 }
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
 // Real capture is independent of later mutations and retains row identity.
 {auto w=fixture();w.m_finfo_manager->items[0]->info.length=123;
  const auto snapshot=w.capture_matching_files();assert(snapshot.size()==2&&snapshot[0]&&snapshot[1]);
  assert(snapshot[0]->get_length()==123&&w.m_finfo_manager->items[0]->reads==1);
  w.m_finfo_manager->items[0]->info.titles={"Sunset"};w.m_finfo_manager->items[0]->info.length=456;
  assert(snapshot[0]->meta_get_count_by_name("TITLE")==1&&std::strcmp(snapshot[0]->meta_get("TITLE",0),"Sunrise")==0&&snapshot[0]->get_length()==123);
  const auto fresh=w.capture_matching_files();assert(fresh[0]->get_length()==456&&w.m_finfo_manager->items[0]->reads==2);++cases;}
 {auto w=fixture();w.m_finfo_manager->items[1]->readable=false;
  const auto snapshot=w.capture_matching_files();assert(snapshot.size()==2&&snapshot[0]&&!snapshot[1]&&w.m_finfo_manager->items[1]->reads==1);++cases;}
 {auto w=fixture();w.m_finfo_manager->items[1].reset();
  const auto snapshot=w.capture_matching_files();assert(snapshot.size()==2&&snapshot[0]&&!snapshot[1]);++cases;}
 {auto w=fixture();w.m_finfo_manager.reset();assert(w.capture_matching_files().empty());++cases;}
 {auto w=fixture();w.change_after_capture=true;w.match_tracks();
  assert(w.m_match_status==MATCH_SUCCESS&&w.m_match_review_reason==review_reason::none);
  assert(w.m_finfo_manager->items[0]->reads==1&&w.m_finfo_manager->items[1]->reads==1);
  w.change_after_capture=false;w.match_tracks();
  assert(w.m_match_status==MATCH_FAIL&&w.m_match_review_reason==review_reason::title);
  assert(w.m_finfo_manager->items[0]->reads==2&&w.m_finfo_manager->items[1]->reads==2);++cases;}
 const auto int_max=static_cast<size_t>((std::numeric_limits<int>::max)());
 assert(discogger_result_alignment::representable_track_coordinate(int_max));++cases;
 assert(!discogger_result_alignment::representable_track_coordinate(int_max+1));++cases;
 assert(!discogger_result_alignment::representable_track_coordinate((std::numeric_limits<size_t>::max)()));++cases;
 // Every invalid structure is rejected before either read or route work.
 for(int status:{MATCH_SUCCESS,MATCH_ASSUME})for(int kind=0;kind<8;++kind){
  auto w=fixture();auto retained=w.m_finfo_manager->items[0];
  w.route_status=status;w.m_track_mappings=w.route_candidate;w.m_match_status=MATCH_SUCCESS;
  switch(kind){case 0:w.release.reset();break;case 1:w.m_finfo_manager.reset();break;
   case 2:w.release->discs.clear();break;case 3:w.release->discs[0].reset();break;
   case 4:w.release->discs[0]->tracks.clear();break;case 5:w.release->discs[0]->tracks[1].reset();break;
   case 6:w.m_finfo_manager->items.clear();break;case 7:w.release->discs.push_back(std::make_shared<Disc>());break;}
  w.match_tracks();
  assert(w.m_match_status==MATCH_FAIL&&w.m_match_review_reason==review_reason::insufficient&&w.m_track_mappings.empty());
  assert(w.route_calls==0&&retained->reads==0);
  auto fresh=fixture();w.release=fresh.release;w.m_finfo_manager=fresh.m_finfo_manager;w.route_candidate=fresh.route_candidate;
  w.match_tracks();assert(w.m_match_status==status&&w.route_calls==1&&w.m_track_mappings.size()==2);
  for(const auto& row:w.m_track_mappings) assert(row.enabled);
  ++cases;
 }
 for(bool read_failure:{true,false}){
  auto w=fixture();w.m_track_mappings=w.route_candidate;w.m_match_status=MATCH_SUCCESS;
  if(read_failure)w.m_finfo_manager->items[0]->throw_read=true;else w.throw_route=true;
  bool threw=false;
  try{w.match_tracks();}catch(const std::bad_alloc&){assert(!read_failure);threw=true;}
  catch(const std::runtime_error&){assert(read_failure);threw=true;}
  assert(threw&&w.m_match_status==MATCH_FAIL&&w.m_match_review_reason==review_reason::insufficient&&w.m_track_mappings.empty());
  w.m_finfo_manager->items[0]->throw_read=false;w.throw_route=false;w.match_tracks();
  assert(w.m_match_status==MATCH_SUCCESS&&w.m_track_mappings.size()==2);++cases;
 }
 // Actual original publication guard: duplicate titles by different explicit track artists.
 const auto compilation=[](){
  auto w=fixture({"Shared Title","Shared Title"},{"Shared Title","Shared Title"});
  for(size_t n=0;n<2;++n){
   auto credit=std::make_shared<Credit>();credit->id=n?"42002":"42001";credit->name=n?"Beta":"Alpha";
   w.release->discs[0]->tracks[n]->artists.push_back(credit);
   w.release->discs[0]->tracks[n]->has_explicit_track_artists=true;
   w.m_finfo_manager->items[n]->info.artists={n?"Alpha":"Beta"};
  }
  return w;
 };
 {auto w=compilation();outcome(w,MATCH_FAIL,review_reason::title);++cases;
  w.m_finfo_manager->items[0]->info.artists={" alpha "};w.m_finfo_manager->items[1]->info.artists={"BETA"};
  outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.route_status=MATCH_ASSUME;outcome(w,MATCH_FAIL,review_reason::title);++cases;}
 {auto w=compilation();w.edition=false;outcome(w,MATCH_FAIL,review_reason::release_id);++cases;}
 {auto w=compilation();w.release->discs[0]->tracks[1]->artists[0]->id="042001";outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.release->discs[0]->tracks[1]->artists[0]->anv="Alias";outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.release->discs[0]->tracks[1]->artists[0]->id="0";outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.release->discs[0]->tracks[1]->hidden_tracks.push_back(std::make_shared<Track>());outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.m_finfo_manager->items[0]->info.artists={"Beta","Alpha"};w.m_finfo_manager->items[1]->info.artists.clear();outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.m_finfo_manager->items[0]->info.artists={"Unknown"};w.m_finfo_manager->items[1]->info.artists={"Other"};outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.release->loaded=false;outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=compilation();w.release->discs[0]->tracks[1]->has_explicit_track_artists=false;outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 // DG-R2-F001 exercises the actual final version veto and publication.
 for(const auto& versions:std::vector<std::pair<std::string,std::string>>{
  {"Aurora (Instrumental)","Aurora (Vocal Mix)"},{"Aurora (Dub)","Aurora (Vocal Mix)"},
  {"Aurora (Live)","Aurora (Original Mix)"},{"Aurora (2011 Remastered)","Aurora (2020 Remastered)"}}){
  for(int route:{MATCH_SUCCESS,MATCH_ASSUME}){
   auto w=fixture({versions.second},{versions.first});w.route_status=route;
   outcome(w,MATCH_FAIL,review_reason::version);++cases;
  }
 }
 {auto w=fixture({"Aurora (Live)"},{"Aurora (Live)"});outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 {auto w=fixture({"Aurora (Original Mix)"},{"Aurora Live"});outcome(w,MATCH_SUCCESS,review_reason::none);++cases;}
 // DG-R2-F012: ambiguity among different rows does not cancel negative evidence.
 {auto w=compilation();auto third=std::make_shared<Track>(*w.release->discs[0]->tracks[1]);
  w.release->discs[0]->tracks.push_back(third);
  auto item=std::make_shared<Item>();item->info.titles={"Shared Title"};item->info.artists={"Beta"};
  w.m_finfo_manager->items.push_back(item);w.route_candidate.push_back({true,0,2,2});
  w.m_finfo_manager->items[1]->info.artists={"Beta"};
  outcome(w,MATCH_FAIL,review_reason::title);++cases;
  w.route_status=MATCH_ASSUME;outcome(w,MATCH_FAIL,review_reason::title);++cases;
  w.m_finfo_manager->items[0]->info.artists={"Alpha"};outcome(w,MATCH_ASSUME,review_reason::none);++cases;}
 // DG-R2-F003: formatted spelling is not an explicit contradiction.
 {auto w=compilation();auto a=w.release->discs[0]->tracks[0]->artists[0];auto b=w.release->discs[0]->tracks[1]->artists[0];
  a->name="Echo";b->name="Echo (2)";b->display="Echo";
  w.m_finfo_manager->items[0]->info.artists={"Echo"};w.m_finfo_manager->items[1]->info.artists={"Echo"};
  outcome(w,MATCH_SUCCESS,review_reason::none);++cases;
  b->display="Echo (2)";outcome(w,MATCH_FAIL,review_reason::title);++cases;}
 assert(cases==80);
 // Original R81 review lookup and publication; SDK boundary values are synthetic.
 {auto w=fixture();w.match_tracks();
  assert(w.review_basis_for_pair(0,0,0)==match_basis::number);
  assert(w.review_basis_for_pair(1,0,1)==match_basis::number);
  assert(w.review_basis_for_pair(0,0,1)==match_basis::none);
  assert(w.review_basis_for_pair(99,0,0)==match_basis::none);
  assert(w.review_basis_for_pair(0,-1,0)==match_basis::none);
  assert(w.review_basis_for_pair(0,0,-1)==match_basis::none);++cases;}
 {auto w=fixture();w.route_status=MATCH_ASSUME;w.match_tracks();
  assert(w.review_basis_for_pair(0,0,0)==match_basis::assumed_order);++cases;}
 {auto w=fixture();w.match_tracks();auto original=w.m_finfo_manager->items[0];
  w.m_finfo_manager->items[0]=std::make_shared<Item>(*original);
  assert(w.review_basis_for_pair(0,0,0)==match_basis::none);
  assert(w.review_basis_for_pair(1,0,1)==match_basis::number);++cases;}
 {auto w=fixture();auto original=w.m_finfo_manager->items[0];w.replace_after_capture=true;w.match_tracks();
  assert(w.m_match_status==MATCH_SUCCESS&&w.m_finfo_manager->items[0]!=original);
  assert(w.review_basis_for_pair(0,0,0)==match_basis::none);
  assert(w.review_basis_for_pair(1,0,1)==match_basis::number);++cases;}
 {auto w=fixture();w.match_tracks();w.release->id="other-release";
  assert(w.review_basis_for_pair(0,0,0)==match_basis::none);++cases;}
 {auto w=fixture();w.match_tracks();auto& target=w.release->discs[0]->tracks[0];
  target=std::make_shared<Track>(*target);
  assert(w.review_basis_for_pair(0,0,0)==match_basis::none);++cases;}
 {auto w=fixture();w.match_tracks();w.m_finfo_manager->items[0]->info.titles={"Sunset"};
  w.match_tracks();assert(w.m_match_status==MATCH_FAIL&&w.m_match_review.empty()&&w.m_match_review_release_id.empty());
  assert(w.review_basis_for_pair(0,0,0)==match_basis::none);
  for(const auto& row:w.m_track_mappings){
   assert(!row.enabled&&row.basis==match_basis::none);
  }
  ++cases;}
 {auto w=fixture();w.match_tracks();w.release->discs[0].reset();w.match_tracks();
  assert(w.m_match_review.empty()&&w.m_match_review_release_id.empty());
  assert(w.review_basis_for_pair(0,0,0)==match_basis::none);++cases;}
 {auto w=fixture();w.match_tracks();w.m_finfo_manager->items[0]->throw_read=true;bool threw=false;
  try{w.match_tracks();}catch(const std::runtime_error&){threw=true;}
  assert(threw&&w.m_match_status==MATCH_FAIL&&w.m_match_review.empty()&&w.m_match_review_release_id.empty());
  assert(w.review_basis_for_pair(0,0,0)==match_basis::none);++cases;}
 assert(cases==89);std::cout<<"TITLE_VETO_ORIGINAL_PASS cases="<<cases<<'\n';
}
'''.replace('COUNT',count).replace('LOCATION',location).replace('ENTRY',entry).replace('HELPER',helper).replace('VERSION_BODY',version_body).replace('REVIEW_METHOD',review).replace('CAPTURE',capture).replace('\nTOPOLOGY\n','\n'+topology+'\n').replace('TITLE_DECL',
 'bool conflicting_track_title_hints(const track_mappings_list_type&,const matching_file_snapshot&); bool conflicting_track_title_hints(const track_mappings_list_type& m){return conflicting_track_title_hints(m,capture_matching_files());}'
 if helper_snapshot else
 'bool conflicting_track_title_hints(const track_mappings_list_type&); bool conflicting_track_title_hints(const track_mappings_list_type& m,const matching_file_snapshot&){return conflicting_track_title_hints(m);}')
with tempfile.TemporaryDirectory(prefix='discogger-title-') as tmp:
 cpp=Path(tmp)/'title.cpp';cpp.write_text(harness,encoding='utf-8')
 exe=Path(tmp)/('title.exe' if a.compiler=='cl' else 'title')
 cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/O2','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'title.obj')] if a.compiler=='cl' else ['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-O2','-I',str(ROOT),str(cpp),'-o',str(exe)]
 subprocess.run(cmd,check=True)
 subprocess.run([str(exe),a.case],check=True,timeout=10)
