#!/usr/bin/env python3
"""Exercise the production insertion plan with original packed coordinates and synthetic native calls."""
import argparse
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(); p.add_argument('--compiler',choices=['g++','cl'],default='g++'); a=p.parse_args()
text=(ROOT/'find_release_utils.h').read_text(encoding='utf-8-sig')
start=text.index('const struct mounted_param {')
coordinate=text[start:text.index('\n};',start)+3].replace('const struct mounted_param {','struct mounted_param {',1)
fixture=r'''
#include "discogger_version_insert.h"
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <list>
#include <map>
#include <stdexcept>
#include <string>
using LPARAM=std::intptr_t; using t_size=std::size_t;
#define HIWORD(x) (static_cast<unsigned>((x) >> 16) & 0xffffU)
#define LOWORD(x) (static_cast<unsigned>(x) & 0xffffU)
COORDINATE_BODY
struct row_data {int id;std::list<std::pair<int,std::string>> col_data_list;};
struct flags {int ver;unsigned flag;};
using Row=std::pair<row_data,flags>; using Cache=std::map<int,Row>;
int root(size_t m){return static_cast<int>(mounted_param(m,~size_t(0),true,false).lparam());}
int child(size_t m,size_t i){return static_cast<int>(mounted_param(m,i,true,true).lparam());}
Row row(int id){return {{id,{{0,std::to_string(id)}}},{7,32}};}
struct Native {
 using handle_type=int;
 struct Node{int handle,parent,key;};
 std::vector<Node> nodes{{1,0,::root(3)},{2,0,::root(4)},{3,2,::child(4,0)}};
 int attempts=0,fail=0,next=10; bool side_effect=false,alive=true;
 auto find(int h){return std::find_if(nodes.begin(),nodes.end(),[&](auto n){return n.handle==h;});}
 size_t count(){return nodes.size();}
 int child(int h){for(auto n:nodes)if(n.parent==h)return n.handle;return 0;}
 int parent(int h){auto i=find(h);return i==nodes.end()?0:i->parent;}
 int sibling(int h){auto i=find(h);if(i==nodes.end())return 0;auto p=i->parent;for(++i;i!=nodes.end();++i)if(i->parent==p)return i->handle;return 0;}
 bool key(int h,int& k){auto i=find(h);if(i==nodes.end())return false;k=i->key;return true;}
 int insert(int p,int k){++attempts;int h=next++;bool ok=attempts!=fail;if(ok||side_effect)nodes.push_back({h,p,k});return ok?h:0;}
};
unsigned checks=0;
void check(bool b){if(!b)throw std::runtime_error("version insertion check "+std::to_string(checks+1));++checks;}
int main(){
 using namespace discogger_tree;
 const std::vector<int> expected{child(3,0),child(3,1),child(3,2)};
 auto ensure=[](Native& n,const std::vector<int>& keys){return ensure_version_children<mounted_param>(n,1,3,keys,[&]{return n.alive;},[&](int p,int k){return n.insert(p,k);});};
 for(int fail=1;fail<=3;++fail)for(bool effect:{false,true}){
  Native n;n.fail=fail;n.side_effect=effect;auto r=ensure(n,expected);
  check(r.status==insert_status::interrupted&&r.confirmed==static_cast<size_t>(fail-1));
  n.fail=0;auto retry=ensure(n,expected);check(retry.status==insert_status::complete&&retry.confirmed==3);
  check(n.count()==6&&n.child(2)==3);int before=n.attempts;
  check(ensure(n,expected).status==insert_status::complete&&n.attempts==before);
 }
 for(int mode=0;mode<7;++mode){Native n;auto keys=expected;check(ensure(n,keys).status==insert_status::complete);int before=n.attempts;
  if(mode==0)n.nodes[3].key=child(4,0);
  if(mode==1)n.nodes[3].key=child(3,1);
  if(mode==2)n.nodes.push_back({99,n.nodes[3].handle,child(3,4)});
  if(mode==3)keys.pop_back();
  if(mode==4)keys[1]=keys[0];
  if(mode==5)std::swap(keys[0],keys[1]);
  if(mode==6)n.nodes[0].key=root(4);
  check(ensure(n,keys).status==insert_status::rejected&&n.attempts==before);
 }
 {Native n;check(ensure(n,{}).status==insert_status::complete&&n.attempts==0);}
 {Native n;auto r=ensure_version_children<mounted_param>(n,1,3,expected,[&]{return n.alive;},[&](int p,int k){auto h=n.insert(p,k);n.alive=false;return h;});check(r.status==insert_status::interrupted&&n.attempts==1);}
 {Native n;auto r=ensure_version_children<mounted_param>(n,1,3,expected,[&]{return n.alive;},[&](int p,int k){auto h=n.insert(p,k);n.insert(p,k);return h;});check(r.status==insert_status::interrupted);check(ensure(n,expected).status==insert_status::rejected);}
 auto plan=[](const Cache& c,size_t m,const std::vector<int>& ids,std::vector<int>& keys){return plan_authoritative_children<mounted_param>(c,m,ids.size(),[&](size_t i){return ids[i];},[](int,const Row& r){return (r.second.flag&32)!=0;},keys);};
 const Cache original{{child(3,0),row(102)},{child(3,1),row(103)},{child(3,2),row(104)},{child(4,0),row(201)}};
 {auto c=original;std::vector<int> keys;check(plan(c,3,{102,103,104},keys)&&keys==expected);c.at(child(3,1)).second.flag=0;check(plan(c,3,{102,103,104},keys)&&keys==std::vector<int>({child(3,0),child(3,2)}));check(plan(c,3,{102},keys)&&keys==std::vector<int>({child(3,0)}));check(plan(c,3,{},keys)&&keys.empty());}
 for(int mode=0;mode<7;++mode){auto c=original;std::vector<int> keys{123},ids{102,103,104};
  if(mode==0)c.erase(child(3,1));
  if(mode==1)c.at(child(3,1)).first.id=999;
  if(mode==2)c.at(child(3,1)).first.col_data_list.clear();
  if(mode==3)ids[1]=0;
  if(mode==4){ids[1]=102;c.at(child(3,1)).first.id=102;}
  if(mode==5)ids.resize(10001,42);
  if(mode==6)ids.resize(10000,42);
  check(!plan(c,3,ids,keys)&&keys==std::vector<int>({123}));
 }
 {std::vector<int> keys{123};check(!plan(original,9999,{},keys)&&keys==std::vector<int>({123}));}
 std::cout<<"VERSION_INSERT_ORIGINAL_COORDINATES_PASS checks="<<checks<<'\n';
}
'''.replace('COORDINATE_BODY',coordinate)
with tempfile.TemporaryDirectory(prefix='discogger-version-insert-') as tmp:
 cpp=Path(tmp)/'test.cpp';exe=Path(tmp)/('test.exe' if a.compiler=='cl' else 'test');cpp.write_text(fixture,encoding='utf-8')
 if a.compiler=='cl':cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX','/I'+str(ROOT),str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'test.obj')]
 else:cmd=['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie','-I',str(ROOT),str(cpp),'-o',str(exe)]
 subprocess.run(cmd,cwd=tmp,check=True);subprocess.run([str(exe)],cwd=tmp,check=True)
