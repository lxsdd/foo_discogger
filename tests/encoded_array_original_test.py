#!/usr/bin/env python3
"""Compile actual encoded-array setters/encoder with synthetic SDK boundaries."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--compiler', choices=['g++', 'clang++', 'cl'], default='g++')
p.add_argument('--source', type=Path, default=ROOT/'string_encoded_array.cpp')
p.add_argument('--baseline', action='store_true')
a = p.parse_args()
s = a.source.read_text(encoding='utf-8-sig')
start = s.index('void string_encoded_array::set_value(const char c)')
if 'static constexpr size_t encoded_array_depth_limit = 64;' in s[:start]:
    start = s.index('static constexpr size_t encoded_array_depth_limit = 64;')
setters = s[start:s.index('void string_encoded_array::append_item(', start)].strip()
start = s.index('void string_encoded_array::encode()')
encoder = s[start:s.index('bool string_encoded_array::limit_depth', start)].strip()
fixture = r'''
#include <algorithm>
#include <cassert>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
using std::max;
constexpr char LIST_START=1, LIST_SEP=2, LIST_END=3;
namespace pfc {
struct string8 {
    std::string text;
    string8()=default;
    string8(const char* s):text(s){}
    const char* get_ptr() const{return text.c_str();}
    size_t get_length() const{return text.size();}
    operator const char*() const{return get_ptr();}
    void reset(){text.clear();}
    void add_char(char c){text.push_back(c);}
    void add_byte(char c){text.push_back(c);}
    void add_string(const string8& s){text+=s.text;}
};
template<class T> struct array_t:std::vector<T>{
    using std::vector<T>::operator=;
    void force_reset(){this->clear();}
    void set_size(size_t n){this->resize(n);}
    size_t get_size() const{return this->size();}
    void append_single(const T& t){this->push_back(t);}
    void move_from(array_t& other){this->swap(other);other.clear();}
};
}
struct string_encoding_exception:std::exception{
    std::string message;
    string_encoding_exception& operator<<(const char* s){message+=s;return *this;}
    const char* what() const noexcept override{return message.c_str();}
};
struct string_encoded_array {
    pfc::array_t<string_encoded_array> sub_array;
    pfc::string8 value;
    bool dirty=false;
    size_t m_depth=~size_t(0);
    string_encoded_array()=default;
    explicit string_encoded_array(const pfc::string8& s){set_value(s.get_ptr());}
    bool has_array() const{return m_depth>0 && m_depth!=~size_t(0);}
    size_t get_width() const{return sub_array.get_size();}
    size_t get_depth() const{return m_depth;}
    const pfc::string8& get_cvalue(){if(dirty)encode();return value;}
    void set_value(char);void set_value(const char*);void set_value(const pfc::array_t<pfc::string8>&);void encode();
};
SETTERS
ENCODER
using A=string_encoded_array;
std::string enc(const std::vector<std::string>& items){std::string s(1,LIST_START);for(size_t i=0;i<items.size();++i){if(i)s+=LIST_SEP;s+=items[i];}return s+LIST_END;}
std::string nested(size_t depth){return std::string(depth,LIST_START)+"x"+std::string(depth,LIST_END);}
unsigned checks=0;
void check(bool b){if(!b)throw std::runtime_error("array check "+std::to_string(checks+1));++checks;}
void reject(A& a,const char* s){const auto previous=a.get_cvalue().text;const auto width=a.get_width(),depth=a.get_depth();bool caught=false;try{a.set_value(s);}catch(const string_encoding_exception&){caught=true;}check(caught&&a.get_cvalue().text==previous&&a.get_width()==width&&a.get_depth()==depth&&!a.dirty);}
int main(int argc,char**){
    const auto sample=enc({"a",enc({"b","c"}),"d"});
    if(argc>1){A a{pfc::string8(sample.c_str())};a.set_value('z');check(a.get_width()==0);return 0;}
    A a{pfc::string8(sample.c_str())};check(a.get_depth()==2&&a.get_width()==3&&a.get_cvalue().text==sample);
    check(a.sub_array[1].get_width()==2&&a.sub_array[1].get_depth()==1);
    a.set_value('z');check(a.get_depth()==0&&a.get_width()==0&&a.get_cvalue().text=="z"&&!a.dirty);
    a.set_value(sample.c_str());a.set_value("scalar");check(a.get_depth()==0&&a.get_width()==0&&a.get_cvalue().text=="scalar"&&!a.dirty);
    a.set_value("");check(a.get_depth()==0&&a.get_width()==0&&a.get_cvalue().text.empty());
    const auto empty=enc({});a.set_value(empty.c_str());check(a.get_depth()==1&&a.get_width()==1&&a.sub_array[0].get_cvalue().text.empty());
    const auto blanks=enc({"","",""});a.set_value(blanks.c_str());check(a.get_width()==3&&a.get_cvalue().text==blanks);
    a.set_value(sample.c_str());
    for(const auto& bad:std::vector<std::string>{std::string(1,LIST_START),std::string(1,LIST_END),std::string(1,LIST_SEP),std::string(1,LIST_START)+"a",std::string("a")+LIST_END,enc({"a",std::string(1,LIST_START)+"b"}),enc({"a",std::string(1,LIST_END)+"b"}),enc({"a",enc({"b"})+"c"}),enc({"a",std::string("b")+enc({"c"})}),nested(65)})reject(a,bad.c_str());
    reject(a,nullptr);
    a.set_value(nested(64).c_str());check(a.get_depth()==64&&a.get_cvalue().text==nested(64));
    a.set_value(sample.c_str());a.set_value(a.get_cvalue().get_ptr());check(a.get_cvalue().text==sample&&a.get_width()==3);
    a.set_value(a.sub_array[1].get_cvalue().get_ptr());check(a.get_cvalue().text==enc({"b","c"})&&a.get_width()==2&&a.get_depth()==1);
    a.set_value("prefix-suffix");a.set_value(a.get_cvalue().get_ptr()+7);check(a.get_cvalue().text=="suffix");
    pfc::array_t<pfc::string8> values;values.append_single("a");values.append_single(pfc::string8(enc({"b","c"}).c_str()));
    a.set_value(values);check(a.dirty&&a.get_depth()==2&&a.get_width()==2);check(a.get_cvalue().text==enc({"a",enc({"b","c"})})&&!a.dirty);
    const auto prior=a.get_cvalue().text;values.append_single(pfc::string8(nested(64).c_str()));bool caught=false;try{a.set_value(values);}catch(const string_encoding_exception&){caught=true;}check(caught&&a.get_cvalue().text==prior&&a.get_width()==2&&a.get_depth()==2);
    values.pop_back();values.append_single(pfc::string8("\x01"));caught=false;try{a.set_value(values);}catch(const string_encoding_exception&){caught=true;}check(caught&&a.get_cvalue().text==prior&&a.get_width()==2);
    values.pop_back();a.set_value(values);check(a.dirty);a.set_value('q');check(!a.dirty&&a.get_width()==0&&a.get_cvalue().text=="q");
    a.set_value(values);check(a.dirty);a.set_value("new");check(!a.dirty&&a.get_width()==0&&a.get_cvalue().text=="new");
    a.set_value(values);check(a.dirty);a.set_value(sample.c_str());check(!a.dirty&&a.get_width()==3&&a.get_cvalue().text==sample);
    values.clear();a.set_value(values);check(a.get_width()==0&&a.get_depth()==1&&a.get_cvalue().text==empty&&!a.dirty);
    a.set_value('r');a.dirty=true;a.encode();check(!a.dirty&&a.get_cvalue().text=="r");
    std::cout<<"ENCODED_ARRAY_ORIGINAL_PASS checks="<<checks<<'\n';
}
'''.replace('SETTERS', setters).replace('ENCODER', encoder)
with tempfile.TemporaryDirectory(prefix='discogger-encoded-array-') as tmp:
    cpp=Path(tmp)/'test.cpp'; exe=Path(tmp)/('test.exe' if a.compiler=='cl' else 'test')
    cpp.write_text(fixture, encoding='utf-8')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'test.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe)]+(['probe'] if a.baseline else []),cwd=tmp,check=True)
