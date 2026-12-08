#!/usr/bin/env python3
"""Compile selected actual function branches and their common error path with synthetic SDK boundaries."""
import argparse
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--compiler',choices=['g++','clang++','cl'],default='g++');p.add_argument('--source',type=Path,default=ROOT/'multiformat.cpp');p.add_argument('--excerpt',action='store_true');a=p.parse_args()
s=a.source.read_text(encoding='utf-8-sig');s=s[s.index('bool titleformat_hook_impl_multiformat::process_function('):]
def branch(name):return s.index('\t\telse if (pfc::strcmp_ex(p_name, p_name_length, "'+name+'",')
body=s if a.excerpt else s[:branch('zip')]+s[branch('split'):branch('array')]+s[branch('first'):branch('length')]+s[s.rindex('\n\t\telse {\n\t\t\tp_found_flag = false;'):]
fixture=r'''
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
namespace pfc {
constexpr size_t infinite_size=~size_t(0);
struct string8 {std::string value;string8()=default;string8(const char*s):value(s){}string8(const char*s,size_t n):value(s,n){}operator const char*()const{return value.c_str();}size_t get_length()const{return value.size();}};
int strcmp_ex(const char*s,size_t n,const char*t,size_t){return std::string(s,n).compare(t);}
template<class T> struct array_t {std::vector<T> v;void set_count(size_t n){v.resize(n);}T& operator[](size_t i){return v.at(i);}};
}
struct foo_discogs_exception:std::exception {std::string msg;foo_discogs_exception& operator<<(const char*s){msg+=s;return *this;}const char* what()const noexcept override{return msg.c_str();}};
struct string_encoded_array {pfc::string8 value;bool array=false;std::vector<string_encoded_array> children;
 string_encoded_array()=default;explicit string_encoded_array(const pfc::string8&s):value(s){if(s.value=="[]")array=true;if(s.value=="[ab]"){array=true;children.emplace_back(pfc::string8("a"));children.emplace_back(pfc::string8("b"));}}
 bool has_array()const{return array;}size_t get_width()const{return children.size();}string_encoded_array& get_item_unsafe(size_t i){return children.at(i);}size_t get_numeric_value()const{return std::stoul(value.value);}
 void set_value(const char*s){value=s;array=false;children.clear();}void join(){set_value("joined");}void join(const string_encoded_array&){join();}void joinnames(const string_encoded_array&){set_value("names");}void split(){set_value("split");}void split(const pfc::string8&){split();}const pfc::string8&get_pure_cvalue()const{return value;}const pfc::string8&get_cvalue()const{return value;}void encode(){}
};
namespace titleformat_inputtypes {constexpr int unknown=0;}
struct titleformat_text_out {std::string value;size_t writes=0;void write(int,const char*s){++writes;value=s;}};
struct titleformat_hook_function_params {std::vector<std::string> args;int invalid=0;size_t get_param_count(){return args.size();}void get_param(size_t i,const char*&s,size_t&n){if(invalid==1){s=nullptr;n=1;}else if(invalid==2){s="a";n=pfc::infinite_size;}else if(invalid==3){s=nullptr;n=0;}else{s=args.at(i).data();n=args.at(i).size();}}};
struct titleformat_hook_impl_multiformat {bool process_function(titleformat_text_out*,const char*,size_t,titleformat_hook_function_params*,bool&);};
BODY
unsigned checks=0;
void check(bool b){if(!b)throw std::runtime_error("function check "+std::to_string(checks+1));++checks;}
int main(){titleformat_hook_impl_multiformat h;
 auto run=[&](const std::string& n,std::vector<std::string> values,const std::string& expected,int invalid=0){titleformat_hook_function_params p{values,invalid};titleformat_text_out out;bool found=true;check(h.process_function(&out,n.data(),n.size(),&p,found)&&found==!expected.empty()&&out.writes==1&&out.value==expected);};
 auto error=[&](const std::string& n,std::vector<std::string> values,const std::string& text,int invalid=0){titleformat_hook_function_params p{values,invalid};titleformat_text_out out;bool found=true;bool caught=false;try{h.process_function(&out,n.data(),n.size(),&p,found);}catch(const foo_discogs_exception&e){caught=std::string(e.what()).find(text)!=std::string::npos;}check(caught&&!found&&!out.writes);};
 for(const std::string n:{"join","joinnames","split","first","last","element"}){error(n,{},"invalid number of arguments");error(n,{"a","b","c"},"invalid number of arguments");}
 error("joinnames",{"a"},"invalid number of arguments");error("split",{"a","[]"},"invalid number of arguments");
 run("join",{"a"},"joined");run("join",{"a","b"},"joined");run("joinnames",{"a","b"},"names");run("split",{"a"},"split");run("split",{"a","b"},"split");run("first",{"[ab]"},"a");run("last",{"[ab]"},"b");run("first",{"scalar"},"scalar");run("last",{"scalar"},"scalar");run("first",{"[]"},"");run("last",{"[]"},"");run("element",{"[ab]","1"},"b");run("element",{"[ab]","2"},"");
 error("first",{"a"},"Invalid titleformat argument buffer",1);error("first",{"a"},"Invalid titleformat argument buffer",2);run("first",{"a"},"",3);
 titleformat_hook_function_params p{};titleformat_text_out out;bool found=true;check(!h.process_function(&out,"unknown",7,&p,found)&&!found&&!out.writes);found=true;check(!h.process_function(&out,nullptr,0,&p,found)&&!found);found=true;check(!h.process_function(&out,"join",4,nullptr,found)&&!found);found=true;check(!h.process_function(nullptr,"join",4,&p,found)&&!found);found=true;check(!h.process_function(&out,"join",pfc::infinite_size,&p,found)&&!found);
 std::cout<<"FORMATTER_FUNCTION_ORIGINAL_BRANCHES_PASS checks="<<checks<<'\n';
}
'''.replace('BODY',body)
with tempfile.TemporaryDirectory(prefix='discogger-function-') as tmp:
 cpp=Path(tmp)/'function.cpp';exe=Path(tmp)/('function.exe' if a.compiler=='cl' else 'function');cpp.write_text(fixture,encoding='utf-8')
 if a.compiler=='cl':cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'function.obj')]
 else:cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
 subprocess.run(cmd,cwd=tmp,check=True);subprocess.run([str(exe)],cwd=tmp,check=True)
