#include "discogger_tree_snapshot.h"
#include "discogger_version_detach.h"
#include "discogger_version_insert.h"
#include "discogger_version_publication.h"
#include <cassert>
#include <cstdint>
#include <iostream>
#include <list>
#include <map>
#include <string>
#include <functional>
using LPARAM=std::intptr_t; using t_size=std::size_t;
#define HIWORD(x) (static_cast<unsigned>((x) >> 16) & 0xffffU)
#define LOWORD(x) (static_cast<unsigned>(x) & 0xffffU)
#include "mounted_param_source.inc"
struct row_col_data {int id=-1;std::list<std::pair<int,std::string>> col_data_list;};
struct flagreg {int ver;std::uint32_t flag;};
using Row=std::pair<row_col_data,flagreg>;
using Cache=std::map<int,Row>;
using Visible=std::vector<std::pair<Cache::iterator,int>>;
using Plan=discogger_tree::child_cache_replacement<Row,mounted_param>;
using Status=discogger_tree::detach_status;
static unsigned checks=0;
static void check(bool b){assert(b);++checks;}
static int root(std::size_t m){return static_cast<int>(mounted_param(m,~std::size_t(0),true,false).lparam());}
static int child(std::size_t m,std::size_t i){return static_cast<int>(mounted_param(m,i,true,true).lparam());}
static int single(std::size_t i){return static_cast<int>(mounted_param(~std::size_t(0),i,false,true).lparam());}
static Row row(int id){return {{id,{{0,std::to_string(id)}}},{7,32}};}
struct FakeNative {
    using handle_type=int;
    struct Node {int handle,parent,key;};
    std::vector<Node> nodes{{1,0,::root(3)},{2,1,::child(3,0)},{3,1,::child(3,1)},{4,1,::child(3,2)},{5,0,::root(4)},{6,5,::child(4,0)},{7,0,single(0)}};
    int fail=0,attempts=0,insert_attempts=0,insert_fail=0,next_handle=20;
    bool insert_on_fail=false;bool delete_on_fail=false,alive=true;int count_adjust=0;
    std::function<void(FakeNative&)> after_delete;
    std::size_t count(){return static_cast<std::size_t>(static_cast<int>(nodes.size())+count_adjust);}
    auto find(int h){return std::find_if(nodes.begin(),nodes.end(),[&](auto n){return n.handle==h;});}
    int child(int h){for(auto n:nodes)if(n.parent==h)return n.handle;return 0;}
    int root(){return child(0);}
    int parent(int h){auto i=find(h);return i==nodes.end()?0:i->parent;}
    int sibling(int h){auto i=find(h);if(i==nodes.end())return 0;auto p=i->parent;for(++i;i!=nodes.end();++i)if(i->parent==p)return i->handle;return 0;}
    bool key(int h,int& k){auto i=find(h);if(i==nodes.end())return false;k=i->key;return true;}
    int insert(int p,int k){++insert_attempts;int h=next_handle++;bool ok=insert_attempts!=insert_fail;if(ok||insert_on_fail)nodes.push_back({h,p,k});return ok?h:0;}
    bool erase(int h){++attempts;auto i=find(h);if(i==nodes.end())return false;bool ok=attempts!=fail;if(ok||delete_on_fail)nodes.erase(i);if(after_delete)after_delete(*this);return ok;}
};
struct Fixture {
    FakeNative n; Cache c; Visible v; std::vector<int> cleared;
    Fixture(){for(auto x:n.nodes)c.emplace(x.key,row(x.handle+100));v={{c.find(root(3)),1},{c.find(child(3,0)),2},{c.find(child(3,1)),0},{c.find(child(3,2)),4},{c.find(root(4)),5},{c.find(single(0)),7}};cleared.reserve(3);}
    auto detach(){return discogger_tree::detach_version_children<mounted_param>(c,v,n,1,3,[&]{return n.alive;},[&](int h,int){cleared.push_back(h);});}
};
int main(){
    {Fixture f;Plan p(f.c,3,2,7);check(p.append(103,row(103))&&p.append(102,row(102)));auto other=f.c.find(child(4,0));auto* addr=&*other;
     auto r=f.detach();check(r.status==Status::detached&&r.deleted==3);check(f.v.size()==3&&f.c.size()==7);check(f.n.nodes.size()==4&&f.n.child(1)==0);check(p.commit_detached(f.c,f.v,7));check(f.c.at(child(3,0)).first.id==103&&!f.c.count(child(3,2)));check(&*other==addr&&f.n.child(5)==6);}
    {Fixture f;Plan p(f.c,3,0,7);auto r=f.detach();check(r.status==Status::detached);check(p.commit_detached(f.c,f.v,7)&&f.c.size()==4);}
    for(int fail=1;fail<=3;++fail)for(bool partial:{false,true}){Fixture f;Plan p(f.c,3,1,7);check(p.append(222,row(222)));f.n.fail=fail;f.n.delete_on_fail=partial;auto r=f.detach();check(r.status==Status::interrupted&&r.deleted==static_cast<unsigned>(fail-1));check(f.c.size()==7&&f.v.size()==6);check(!p.commit_detached(f.c,f.v,7));check(f.c.at(child(3,0)).first.id==102);for(auto x:f.v)if(x.second)check(f.n.find(x.second)!=f.n.nodes.end());check(f.n.child(5)==6);}
    for(int mode=0;mode<10;++mode){Fixture f;
     if(mode==0)f.n.find(2)->parent=5;
     if(mode==1)f.n.find(2)->key=child(4,1);
     if(mode==2)f.n.find(3)->key=child(3,0);
     if(mode==3)f.n.find(1)->key=root(4);
     if(mode==4)f.c.erase(child(3,1)),f.v.erase(f.v.begin()+2);
     if(mode==5)f.v[1].second=6;
     if(mode==6)f.n.nodes.push_back({8,2,child(3,3)});
     if(mode==7)f.n.count_adjust=1;
     if(mode==8)f.n.find(5)->key=root(3);
     if(mode==9)f.v[4].second=2;
     auto r=f.detach();check(r.status==Status::rejected&&f.n.attempts==0&&f.cleared.empty());}
    {Fixture f;f.n.after_delete=[](auto& n){n.alive=false;};auto r=f.detach();check(r.status==Status::interrupted&&r.deleted==1&&f.c.size()==7);check(f.v[1].second==0);}
    {Fixture f;f.n.after_delete=[](auto& n){n.find(3)->key=child(4,0);};auto r=f.detach();check(r.status==Status::interrupted&&r.deleted==1&&f.c.size()==7);}
    {Fixture f;f.n.after_delete=[](auto& n){if(n.attempts==3)n.find(5)->key=child(3,0);};auto r=f.detach();check(r.status==Status::interrupted&&r.deleted==3&&f.c.size()==7);check(f.v.size()==6);}
    {Fixture f;f.n.nodes.erase(f.n.nodes.begin()+1,f.n.nodes.begin()+4);f.v[1].second=f.v[3].second=0;auto r=f.detach();check(r.status==Status::detached&&r.deleted==0&&f.v.size()==3);}
    {Fixture f;f.n.nodes.erase(f.n.nodes.begin()+1,f.n.nodes.begin()+4);auto r=f.detach();check(r.status==Status::rejected&&f.n.attempts==0);}
    std::cout<<"NATIVE_DETACH_MODEL_PASS checks="<<checks<<"\n";
    const unsigned detach_checks=checks;
    using InsertStatus=discogger_tree::insert_status;
    const std::vector<int> expected{child(3,0),child(3,1),child(3,2)};
    auto ensure=[&](FakeNative& n,const std::vector<int>& keys){
        return discogger_tree::ensure_version_children<mounted_param>(n,1,3,keys,[&]{return n.alive;},[&](int owner,int key){return n.insert(owner,key);});};
    {Fixture f;auto r=ensure(f.n,expected);check(r.status==InsertStatus::complete&&r.confirmed==3&&f.n.insert_attempts==0);}
    for(int fail=1;fail<=3;++fail)for(bool partial:{false,true}){
        Fixture f;check(f.detach().status==Status::detached);f.n.insert_fail=fail;f.n.insert_on_fail=partial;
        auto r=ensure(f.n,expected);check(r.status==InsertStatus::interrupted&&r.confirmed==static_cast<unsigned>(fail-1));
        f.n.insert_fail=0;auto retry=ensure(f.n,expected);check(retry.status==InsertStatus::complete&&retry.confirmed==3);
        check(f.n.nodes.size()==7&&f.n.child(5)==6);
        const int attempts=f.n.insert_attempts;check(ensure(f.n,expected).status==InsertStatus::complete&&f.n.insert_attempts==attempts);
    }
    for(int mode=0;mode<7;++mode){Fixture f;auto keys=expected;
        if(mode==0)f.n.find(2)->key=child(4,0);
        if(mode==1)f.n.find(2)->key=child(3,1);
        if(mode==2)f.n.nodes.push_back({8,2,child(3,4)});
        if(mode==3)keys.pop_back();
        if(mode==4)keys[1]=keys[0];
        if(mode==5)std::swap(keys[0],keys[1]);
        if(mode==6)f.n.find(1)->key=root(4);
        auto r=ensure(f.n,keys);check(r.status==InsertStatus::rejected&&f.n.insert_attempts==0);
    }
    {Fixture f;check(f.detach().status==Status::detached);check(ensure(f.n,{}).status==InsertStatus::complete&&f.n.child(1)==0);}
    {Fixture f;check(f.detach().status==Status::detached);auto r=discogger_tree::ensure_version_children<mounted_param>(f.n,1,3,expected,[&]{return f.n.alive;},[&](int owner,int key){auto h=f.n.insert(owner,key);f.n.alive=false;return h;});check(r.status==InsertStatus::interrupted&&f.n.insert_attempts==1);}
    {Fixture f;check(f.detach().status==Status::detached);auto r=discogger_tree::ensure_version_children<mounted_param>(f.n,1,3,expected,[&]{return f.n.alive;},[&](int owner,int key){auto h=f.n.insert(owner,key);f.n.insert(owner,key);return h;});check(r.status==InsertStatus::interrupted);check(ensure(f.n,expected).status==InsertStatus::rejected);}
    std::cout<<"NATIVE_INSERT_MODEL_PASS checks="<<checks-detach_checks<<"\n";
    const unsigned native_checks=checks;
    auto plan_keys=[](const Cache& c,std::size_t m,const std::vector<int>& ids,std::vector<int>& out){
        return discogger_tree::plan_authoritative_children<mounted_param>(c,m,ids.size(),[&](std::size_t i){return ids[i];},[](int,const Row& r){return (r.second.flag&32)!=0;},out);};
    {Fixture f;std::vector<int> keys;check(plan_keys(f.c,3,{102,103,104},keys)&&keys==expected);
     f.c.at(child(3,1)).second.flag=0;check(plan_keys(f.c,3,{102,103,104},keys)&&keys==std::vector<int>({child(3,0),child(3,2)}));
     f.c.emplace(child(3,3),row(999));check(plan_keys(f.c,3,{102},keys)&&keys==std::vector<int>({child(3,0)}));
     check(plan_keys(f.c,3,{},keys)&&keys.empty());}
    for(int mode=0;mode<7;++mode){Fixture f;std::vector<int> keys{123};std::vector<int> ids{102,103,104};
        if(mode==0)f.c.erase(child(3,1));
        if(mode==1)f.c.at(child(3,1)).first.id=999;
        if(mode==2)f.c.at(child(3,1)).first.col_data_list.clear();
        if(mode==3)ids[1]=0;
        if(mode==4)ids[1]=102,f.c.at(child(3,1)).first.id=102;
        if(mode==5)ids.resize(10001,42);
        if(mode==6)ids.resize(10000,42);
        check(!plan_keys(f.c,3,ids,keys)&&keys==std::vector<int>({123}));}
    {Fixture f;std::vector<int> keys{123};check(!plan_keys(f.c,9999,{},keys)&&keys==std::vector<int>({123}));}
    std::cout<<"AUTHORITATIVE_CHILD_PLAN_PASS checks="<<checks-native_checks<<"\n";
    const unsigned plan_checks=checks;
    using PubStatus=discogger_tree::publication_status;
    auto publish=[](Fixture& f,Plan& p,std::vector<int>& graph,std::vector<int>& next){
        return discogger_tree::publish_version_cache<mounted_param>(p,f.c,f.v,f.n,1,3,7,
            [&]{return f.n.alive;},[]{return true;},[&](int h,int){f.cleared.push_back(h);},[&]() noexcept {graph.swap(next);});};
    {Fixture f;Plan p(f.c,3,2,7);check(p.append(103,row(103))&&p.append(102,row(102)));std::vector<int> graph{102,103,104},next{103,102};
     auto r=publish(f,p,graph,next);check(r.status==PubStatus::published&&r.deleted==3);check(graph==std::vector<int>({103,102})&&next==std::vector<int>({102,103,104}));
     check(f.c.at(child(3,0)).first.id==103&&!f.c.count(child(3,2))&&f.n.child(1)==0);
     check(publish(f,p,graph,next).status==PubStatus::rejected&&f.n.attempts==3);}
    for(int fail=1;fail<=3;++fail){Fixture f;Plan p(f.c,3,1,7);check(p.append(222,row(222)));std::vector<int> graph{102,103,104},next{222};f.n.fail=fail;
     auto r=publish(f,p,graph,next);check(r.status==PubStatus::native_incomplete&&r.deleted==static_cast<unsigned>(fail-1));
     check(graph==std::vector<int>({102,103,104})&&f.c.at(child(3,0)).first.id==102);}
    {Fixture f;Plan p(f.c,3,1,7);std::vector<int> graph{102,103,104},next{222};check(publish(f,p,graph,next).status==PubStatus::rejected&&f.n.attempts==0);}
    {Fixture f;Plan p(f.c,3,1,7);check(p.append(222,row(222)));std::vector<int> graph{102,103,104},next{222};
     f.n.after_delete=[&](auto& n){if(n.attempts==3)f.c.at(child(3,0)).first.id=777;};
     auto r=publish(f,p,graph,next);check(r.status==PubStatus::native_incomplete&&r.deleted==3);check(graph==std::vector<int>({102,103,104})&&f.c.at(child(3,0)).first.id==777);}
    {Fixture f;Plan p(f.c,3,0,7);std::vector<int> graph{102,103,104},next;auto r=publish(f,p,graph,next);check(r.status==PubStatus::published&&graph.empty()&&f.c.size()==4);}
    for(bool before:{true,false}){Fixture f;Plan p(f.c,3,1,7);check(p.append(222,row(222)));int calls=0;bool graph_committed=false;
     auto r=discogger_tree::publish_version_cache<mounted_param>(p,f.c,f.v,f.n,1,3,7,[&]{return f.n.alive;},[&]{++calls;return !before&&calls==1;},[](int,int){},[&]()noexcept{graph_committed=true;});
     check(!graph_committed&&f.c.size()==7&&f.c.at(child(3,0)).first.id==102);
     check(before?(r.status==PubStatus::rejected&&f.n.attempts==0):(r.status==PubStatus::native_incomplete&&f.n.attempts==3));}
    std::cout<<"STAGED_PUBLICATION_MODEL_PASS checks="<<checks-plan_checks<<"\n";
}
