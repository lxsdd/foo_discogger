#!/usr/bin/env python3
"""Compile actual branch_execute overloads and extend/append with checked synthetic SDK boundaries."""
import argparse
from pathlib import Path
import subprocess
import tempfile
HERE=Path(__file__).resolve().parent
p=argparse.ArgumentParser()
p.add_argument('--compiler',choices=['g++','clang++','cl'],default='g++')
p.add_argument('--source',type=Path,default=HERE.parent/'string_encoded_array.cpp')
p.add_argument('--baseline',choices=['zero','one','two','nested','extend-empty','extend-noop','partial'])
a=p.parse_args()
s=a.source.read_text(encoding='utf-8-sig')
start=s.index('bool string_encoded_array::branch_execute(')
branch=s[start:s.index('void string_encoded_array::unique(',start)]
start=s.index('bool string_encoded_array::_extend(')
extend=s[start:s.index('bool string_encoded_array::_contains(',start)]
# Newer source consolidates recursive append with the checked public append.
# Extract the original helper and its original limit, rather than reimplementing them.
helper_start=s.find('void string_encoded_array::append_item_checked(')
append_helpers=''
if helper_start>=0:
    append_helpers=s[helper_start:s.index('void string_encoded_array::append_item_val(',helper_start)]
    limit_start=s.index('static constexpr size_t encoded_array_depth_limit =')
    append_helpers=s[limit_start:s.index(';',limit_start)+1]+'\n'+append_helpers
fixture=r'''
#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include <stdexcept>
#include <vector>
#include <initializer_list>
#include <sstream>
static bool inject_extension_copy_failure=false;
struct str {
    std::string s;
    str()=default;
    str(const str&)=default;
    str& operator=(const str& rhs){
        if(inject_extension_copy_failure && rhs.s=="inject-copy")throw std::runtime_error("injected copy failure");
        s=rhs.s;return *this;
    }
    size_t get_length()const{return s.size();}
};
struct string_encoding_exception:std::runtime_error {
    std::string message;
    string_encoding_exception():std::runtime_error("encoding"){}
    template<class T> string_encoding_exception& operator<<(const T& v){std::ostringstream o;o<<v;message+=o.str();return *this;}
    const char* what()const noexcept override{return message.c_str();}
};
struct string_encoded_array;
template<class T> struct arr:std::vector<T>{
    size_t get_size()const{return this->size();}
    void set_size(size_t n){this->resize(n);}
    void append_single(const T& t){this->push_back(t);}
    void move_from(arr& other){this->swap(other);other.clear();}
};
namespace pfc { template<class T> using array_t=arr<T>; }
struct string_encoded_array {
    arr<string_encoded_array> sub_array;
    str value;
    bool dirty=false;
    size_t m_depth=0;
    string_encoded_array()=default;
    explicit string_encoded_array(const str& v):value(v){}
    bool has_array()const{return m_depth>0&&m_depth!=~size_t(0);}
    size_t get_width()const{return sub_array.get_size();}
    const string_encoded_array& get_citem(size_t i)const{return sub_array.at(i);}
    void array_param_too_shallow(size_t,size_t,size_t){throw std::runtime_error("shallow");}
    void array_param_wrong_width(size_t,size_t,size_t,size_t){throw std::runtime_error("width");}
    void array_param_too_deep(size_t){throw std::runtime_error("deep");}
    void recover_branch_state();
    bool branch_execute(bool(string_encoded_array::*)(),size_t depth=0);
    bool branch_execute(bool(string_encoded_array::*)(const string_encoded_array&),const string_encoded_array&,size_t depth=0,size_t other_depth=0);
    bool branch_execute(bool(string_encoded_array::*)(const string_encoded_array&,const string_encoded_array&),const string_encoded_array&,const string_encoded_array&,size_t depth=0,size_t other_depth=0);
    void append_item_checked(const string_encoded_array&,bool);
    void append_item(const string_encoded_array&);
    bool _extend(const string_encoded_array&);bool _append(const string_encoded_array&);
    bool noop(){return false;}
    bool noop1(const string_encoded_array&){return false;}
    bool noop2(const string_encoded_array&,const string_encoded_array&){return false;}
    bool mutate(){if(value.s=="fail")throw std::runtime_error("injected child failure");value.s+="!";return true;}
    bool mutate1(const string_encoded_array&){return mutate();}
    bool mutate2(const string_encoded_array&,const string_encoded_array&){return mutate();}
    bool collapse(){if(value.s=="[fail]")throw std::runtime_error("injected collapse failure");sub_array.clear();m_depth=0;value.s="ok";return true;}
    const std::string& serialize(){if(dirty){if(has_array()){std::string t="[";for(size_t i=0;i<sub_array.size();++i){if(i)t+=",";t+=sub_array[i].serialize();}value.s=t+"]";}dirty=false;}return value.s;}
};
BRANCH
EXTEND
APPEND_HELPERS
using A=string_encoded_array;
A scalar(const char* x){A a;a.value.s=x;return a;}
A array(std::initializer_list<A> x,size_t depth=1){A a;a.m_depth=depth;a.sub_array.assign(x.begin(),x.end());a.dirty=true;a.serialize();return a;}
unsigned checks=0;
void check(bool b){if(!b)throw std::runtime_error("check "+std::to_string(checks+1));++checks;}
A edited(){auto x=array({scalar("a")});x.sub_array.push_back(scalar("b"));x.dirty=true;return x;}
void run(const std::string& mode){
    const auto empty=array({}); const auto rhs=array({scalar("b")}); const auto arg=scalar("arg");
    if(mode=="zero"){auto x=edited();check(!x.branch_execute(&A::noop,1));check(x.dirty&&x.serialize()=="[a,b]");}
    else if(mode=="one"){auto x=edited();check(!x.branch_execute(&A::noop1,arg,1));check(x.dirty&&x.serialize()=="[a,b]");}
    else if(mode=="two"){auto x=edited();check(!x.branch_execute(&A::noop2,arg,arg,1));check(x.dirty&&x.serialize()=="[a,b]");}
    else if(mode=="nested"){for(int i=0;i<3;i++){auto x=array({array({scalar("a")})},2);x.sub_array[0]=edited();bool changed=false;if(i==0)changed=x.branch_execute(&A::noop,1);if(i==1)changed=x.branch_execute(&A::noop1,arg,1);if(i==2)changed=x.branch_execute(&A::noop2,arg,arg,1);check(!changed);check(x.dirty&&x.sub_array[0].dirty&&x.serialize()=="[[a,b]]");}}
    else if(mode=="extend-empty"){auto x=empty;check(x.branch_execute(&A::_extend,rhs,1));check(x.dirty&&x.get_width()==1&&x.serialize()=="[b]");}
    else if(mode=="extend-noop"){auto x=rhs;check(!x.branch_execute(&A::_extend,empty,1));check(!x.dirty&&x.serialize()=="[b]");}
    else if(mode=="partial"){auto x=array({scalar("a"),scalar("fail")});bool failed=false;try{x.branch_execute(&A::mutate);}catch(const std::runtime_error&){failed=true;}check(failed);check(x.dirty&&x.serialize()=="[a!,fail]");}
}
int main(int argc,char** argv){try{
    if(argc>1){run(argv[1]);std::cout<<"BASELINE_PROBE_PASS\n";return 0;}
    for(auto m:{"zero","one","two","nested","extend-empty","extend-noop","partial"})run(m);
    A x=array({scalar("a")});check(x.branch_execute(&A::_extend,array({scalar("b"),scalar("c")}),1));check(x.serialize()=="[a,b,c]");
    check(x.branch_execute(&A::_extend,x,1));check(x.serialize()=="[a,b,c,a,b,c]");
    x=array({scalar("a")});check(x.branch_execute(&A::_append,scalar("b"),1));check(x.serialize()=="[a,b]");
    x=array({array({scalar("a")})},2);check(x.branch_execute(&A::_extend,array({array({scalar("b")})},2),1));check(x.serialize()=="[[a,b]]");
    x=array({scalar("a"),scalar("b")});check(x.branch_execute(&A::mutate));check(x.serialize()=="[a!,b!]");
    x=array({scalar("a")});check(!x.branch_execute(&A::noop,1));check(!x.dirty&&x.serialize()=="[a]");
    x=array({scalar("a")});check(!x.branch_execute(&A::noop1,scalar("x"),1));check(!x.dirty&&x.serialize()=="[a]");
    x=array({scalar("a")});check(!x.branch_execute(&A::noop2,scalar("x"),scalar("y"),1));check(!x.dirty&&x.serialize()=="[a]");
    bool failed=false;try{x.branch_execute(&A::_extend,scalar("x"),1);}catch(const std::runtime_error&){failed=true;}check(failed&&x.serialize()=="[a]"&&!x.dirty);
    // Actual public filter passes depth=1 and other_depth=1. A scalar
    // argument is too shallow for recursion; a one-dimensional argument
    // preserves earlier dirty child state through a valid no-op.
    x=array({array({scalar("a")})},2);x.sub_array[0]=edited();
    failed=false;try{x.branch_execute(&A::noop1,scalar("absent"),1,1);}catch(const std::runtime_error&){failed=true;}
    check(failed&&x.sub_array[0].dirty);
    check(!x.branch_execute(&A::noop1,array({scalar("absent")}),1,1));
    check(x.serialize()=="[[a,b]]");
    // Each overload must propagate a failed nested child's earlier mutation.
    for(int arity=0;arity<3;++arity){
        x=array({array({scalar("a"),scalar("fail")}),scalar("untouched")},2);
        failed=false;
        try {
            if(arity==0)x.branch_execute(&A::mutate);
            else if(arity==1)x.branch_execute(&A::mutate1,scalar("x"));
            else x.branch_execute(&A::mutate2,scalar("x"),scalar("y"));
        }catch(const std::runtime_error&){failed=true;}
        check(failed&&x.dirty&&x.m_depth==2);
        check(x.serialize()=="[[a!,fail],untouched]");
        x=array({array({scalar("fail"),scalar("a")}),scalar("untouched")},2);
        failed=false;
        try {
            if(arity==0)x.branch_execute(&A::mutate);
            else if(arity==1)x.branch_execute(&A::mutate1,scalar("x"));
            else x.branch_execute(&A::mutate2,scalar("x"),scalar("y"));
        }catch(const std::runtime_error&){failed=true;}
        check(failed&&!x.dirty&&x.m_depth==2&&x.serialize()=="[[fail,a],untouched]");
    }
    x=array({array({array({scalar("a")})},2),array({scalar("fail")})},3);
    failed=false;try{x.branch_execute(&A::collapse,1);}catch(const std::runtime_error&){failed=true;}
    check(failed&&x.dirty&&x.m_depth==2&&x.serialize()=="[[ok],[fail]]");
    // Exercise the new recursive leaf contracts, including failure before publication.
    x=scalar("keep");A rec_unset;rec_unset.m_depth=~size_t(0);
    failed=false;try{x.branch_execute(&A::_append,rec_unset,0);}catch(const std::runtime_error&){failed=true;}
    check(failed&&!x.dirty&&x.m_depth==0&&x.get_width()==0&&x.serialize()=="keep");
    x=array({scalar("a")});check(x.branch_execute(&A::_append,x.get_citem(0),1));
    check(x.serialize()=="[a,a]");
    x=array({scalar("old")});
    const auto rec_copy_source=array({scalar("new"),scalar("inject-copy")});
    failed=false;inject_extension_copy_failure=true;
    try{x.branch_execute(&A::_extend,rec_copy_source,1);}catch(const std::runtime_error&){failed=true;}
    inject_extension_copy_failure=false;
    check(failed&&!x.dirty&&x.m_depth==1&&x.get_width()==1&&x.serialize()=="[old]");
    check(rec_copy_source.get_width()==2&&rec_copy_source.value.s=="[new,inject-copy]");
    check(x.branch_execute(&A::_extend,rec_copy_source,1)&&x.serialize()=="[old,new,inject-copy]");
    std::cout<<"BRANCH_STATE_ORIGINAL_PASS checks="<<checks<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<"BRANCH_CASE_FAILED "<<e.what()<<'\n';return 1;}}
'''.replace('BRANCH\nEXTEND',branch+extend).replace('APPEND_HELPERS',append_helpers)
with tempfile.TemporaryDirectory(prefix='discogger-branch-') as tmp:
    cpp=Path(tmp)/'test.cpp';exe=Path(tmp)/('test.exe' if a.compiler=='cl' else 'test');cpp.write_text(fixture,encoding='utf-8')
    if a.compiler=='cl':cmd=['cl','/nologo','/std:c++17','/EHsc','/utf-8','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'test.obj')]
    else:cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    if a.baseline:
        # Compile once; verify all seven negative baseline modes separately.
        for mode in ['zero','one','two','nested','extend-empty','extend-noop','partial']:
            r=subprocess.run([str(exe),mode],cwd=tmp)
            if r.returncode==0:raise SystemExit('Unexpected baseline PASS: '+mode)
            print('BASELINE_REPRODUCED',mode)
    else:raise SystemExit(subprocess.run([str(exe)],cwd=tmp).returncode)
