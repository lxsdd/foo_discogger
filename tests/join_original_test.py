#!/usr/bin/env python3
"""Compile the actual _join/_joinnames bodies, with synthetic SDK boundaries.
No network, no host or media access.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path
HERE = Path(__file__).resolve().parent
p = argparse.ArgumentParser()
p.add_argument('--compiler', choices=['g++', 'clang++', 'cl'], default='g++')
p.add_argument('--source', type=Path, default=HERE.parent/'string_encoded_array.cpp')
p.add_argument('--baseline', choices=['join', 'joinnames', 'empty', 'exception'])
a = p.parse_args()
source = a.source.read_text(encoding='utf-8-sig')
start = source.index('bool string_encoded_array::_join(')
methods = source[start:source.index('bool string_encoded_array::_zip(', start)]
fixture = r'''
#include <cassert>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <initializer_list>
#include <sstream>
#define PFC_ASSERT(x) assert(x)
#define STR_EQUAL(a,b) (std::strcmp((a).get_ptr(),(b))==0)
static int remaining_appends=-1;
namespace pfc {
struct string8 {
    std::string text;
    string8()=default;
    string8(const char* x):text(x){}
    const char* get_ptr() const{return text.c_str();}
    size_t get_length() const{return text.size();}
    void reset(){text.clear();}
    void append_check(){if(remaining_appends==0)throw std::bad_alloc();if(remaining_appends>0)--remaining_appends;}
    void add_char(char c){append_check();text+=c;}
    void add_string(const string8& s){append_check();text+=s.text;}
};
template<class T> struct array_t:std::vector<T>{
    size_t get_size() const{return this->size();}
    void force_reset(){this->clear();}
};
}
struct string_encoding_exception:std::runtime_error{
    string_encoding_exception():std::runtime_error("encoding error"){}
    string_encoding_exception& operator<<(const char*){return *this;}
};
struct string_encoded_array {
    pfc::array_t<string_encoded_array> sub_array;
    pfc::string8 value;
    size_t m_depth=0;
    bool has_array() const{return m_depth>0;}
    size_t get_width() const{return sub_array.get_size();}
    const string_encoded_array& get_citem(size_t i) const{return sub_array.at(i);}
    void array_param_too_deep(size_t){throw string_encoding_exception();}
    bool _join(const string_encoded_array&);
    bool _joinnames(const string_encoded_array&);
};
METHODS
using A=string_encoded_array;
A scalar(const char* v){A a;a.value=pfc::string8(v);return a;}
A array(std::initializer_list<const char*> v){A a;a.m_depth=1;a.value=pfc::string8("old encoded value");for(auto s:v)a.sub_array.push_back(scalar(s));return a;}
std::string snapshot(const A& a){std::string s=std::to_string(a.m_depth)+":"+std::to_string(a.value.text.size())+":"+a.value.text+":";for(auto& x:a.sub_array)s+=snapshot(x);return s;}
unsigned checks=0;
void check(bool b){if(!b)throw std::runtime_error("check "+std::to_string(checks+1));++checks;}
void run(A a,const A& delim,bool names,const std::string& expected){bool b=names?a._joinnames(delim):a._join(delim);check(b&&a.value.text==expected&&a.m_depth==0&&a.get_width()==0);}
void deny(A a,const A& delim,bool names){const auto before=snapshot(a);bool caught=false;try{if(names)a._joinnames(delim);else a._join(delim);}catch(const string_encoding_exception&){caught=true;}check(caught&&snapshot(a)==before);}
void injected(bool names){A a=array({"A","B","C"});const auto before=snapshot(a);remaining_appends=1;bool caught=false;try{if(names)a._joinnames(scalar("&"));else a._join(scalar("/"));}catch(const std::bad_alloc&){caught=true;}remaining_appends=-1;check(caught&&snapshot(a)==before);}
int main(int argc,char** argv){
    try {
        if(argc>1){
            std::string mode=argv[1];
            if(mode=="join")run(array({"A","B","C"}),array({"/","+"}),false,"A/B+C");
            else if(mode=="joinnames")run(array({"A","B","C","D","E"}),array({"&"}),true,"A & B & C & D & E");
            else if(mode=="empty")deny(array({"A","B"}),array({}),true);
            else if(mode=="exception")injected(false);
            std::cout<<"BASELINE_CASE_UNEXPECTEDLY_PASSED\n";return 0;
        }
        run(array({"A","B","C"}),array({"/","+"}),false,"A/B+C");
        run(array({"A","B","C","D","E"}),array({"/","+"}),false,"A/B+C/D+E");
        run(array({"A","B","C","D","E"}),array({"&"}),true,"A & B & C & D & E");
        run(array({"duck","frog","lion","elephant"}),array({"&",",","featuring"}),true,"duck & frog, lion featuring elephant");
        run(array({"duck","frog","lion"}),scalar(", "),false,"duck, frog, lion");
        run(array({"A","","C","D"}),array({"x","y","z"}),false,"AyCzD");
        run(array({"A","","C","D"}),array({"&",",","feat."}),true,"A, C feat. D");
        run(array({"","A","B",""}),array({"x","y"}),false,"AyB");
        run(array({"A","B","C"}),scalar(""),false,"ABC");
        run(array({"A","B"}),scalar(","),true,"A, B");
        run(array({"A","B"}),scalar("&"),true,"A & B");
        run(array({"A","B"}),scalar(""),true,"A  B");
        run(array({"Björk","Röyksopp","坂本龍一"}),array({" & "," / "}),false,"Björk & Röyksopp / 坂本龍一");
        for(bool names:{false,true}){
            run(array({""}),array({}),names,"");
            run(array({"","A",""}),array({}),names,"A");
            run(array({}),array({}),names,"");
            deny(array({"A","B"}),array({}),names);
            A nested=array({"x"});nested.m_depth=2;deny(array({"A","B"}),nested,names);
            injected(names);
        }
        A aliased=array({"A","B","C"});aliased._join(aliased.sub_array[0]);check(aliased.value.text=="AABAC");
        aliased=array({"A","B","C"});aliased._join(aliased);check(aliased.value.text=="AABBC");
        aliased=array({"A","B","C"});aliased._joinnames(aliased);check(aliased.value.text=="A A B B C");
        A long_list=array({});for(int i=0;i<1000;++i)long_list.sub_array.push_back(scalar("x"));
        std::string expected="x";for(int i=1;i<1000;++i)expected+=" / x";run(long_list,array({"/"}),true,expected);
        std::cout<<"JOIN_ORIGINAL_PASS checks="<<checks<<'\n';
        return 0;
    } catch(const std::exception& e){std::cerr<<"JOIN_CASE_FAILED "<<e.what()<<'\n';return 1;}
}
'''.replace('METHODS', methods)
with tempfile.TemporaryDirectory(prefix='discogger-join-') as tmp:
    cpp=Path(tmp)/'test.cpp'; exe=Path(tmp)/('test.exe' if a.compiler=='cl' else 'test')
    cpp.write_text(fixture, encoding='utf-8')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/utf-8','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'test.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    raise SystemExit(subprocess.run([str(exe)]+([a.baseline] if a.baseline else []),cwd=tmp).returncode)
