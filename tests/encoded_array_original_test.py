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
append_start = s.find('void string_encoded_array::append_item_checked(', start)
if append_start < 0: append_start = s.index('void string_encoded_array::append_item(', start)
setters = s[start:append_start].strip()
start = s.index('void string_encoded_array::encode()')
encoder = s[start:s.index('bool string_encoded_array::limit_depth', start)].strip()
start = s.index('bool string_encoded_array::branch_execute(')
recursion = s[start:s.index('void string_encoded_array::unique()', start)].strip()
def method(name):
    start = s.index('bool string_encoded_array::' + name + '(')
    return s[start:s.index('\n}\n', start)+2]
comparisons = '\n'.join(method(name) for name in ('_multi_longer', '_multi_not', '_multi_if', '_any', '_replace_exp', '_search_exp', '_pad', '_pad_right'))
def void_method(name):
    start = s.index('void string_encoded_array::' + name + '(')
    return s[start:s.index('\n}\n', start)+2]
shape_methods = '\n'.join(void_method(name) for name in ('flatten', 'increase_width', 'split', 'force_array', 'append_item_checked', 'append_item', 'append_item_val', 'set_item')) + '\n' + '\n'.join(method(name) for name in ('expand_depth', '_extend', '_append'))
h = (ROOT/'string_encoded_array.h').read_text(encoding='utf-8-sig')
numeric_start = h.index('inline int get_numeric_value() const {')
numeric_parser = h[numeric_start:h.index('\n\tinline double get_numeric_double_value()', numeric_start)].strip()
wrappers = h[h.index('inline void extend('):h.index('inline void contains(')].strip()
fixture = r'''
#include <algorithm>
#include <cassert>
#include <cstring>
#include <iostream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
using std::max;
#define PFC_ASSERT(x) assert(x)
constexpr char LIST_START=1, LIST_SEP=2, LIST_END=3;
namespace pfc {
struct string8 {
    std::string text;
    string8()=default;
    string8(const char* s):text(s){}
    string8(const char* s,size_t n):text(s,n){}
    const char* get_ptr() const{return text.c_str();}
    const char* c_str() const{return text.c_str();}
    std::string toString() const{return text;}
    void set_string(const char* s){text=s;}
    size_t get_length() const{return text.size();}
    // Match integer literals without competing with the implicit const char* conversion on MSVC x86.
    char operator[](int i) const{return text.at(static_cast<size_t>(i));}
    char operator[](size_t i) const{return text.at(i);}
    operator const char*() const{return get_ptr();}
    void reset(){text.clear();}
    void add_char(char c){text.push_back(c);}
    void add_byte(char c){text.push_back(c);}
    void add_string(const string8& s){text+=s.text;}
    string8& operator<<(const string8& s){text+=s.text;return *this;}
    friend std::ostream& operator<<(std::ostream& out,const string8& s){return out<<s.text;}
};
bool string_is_numeric(const char* s){bool valid=false;for(;*s;++s){if(*s<'0'||*s>'9')return false;valid=true;}return valid;}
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
    template<class T> string_encoding_exception& operator<<(const T& v){std::ostringstream s;s<<v;message+=s.str();return *this;}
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
    const string_encoded_array& get_citem(size_t i) const{return sub_array.at(i);}
    void array_param_too_deep(size_t){throw string_encoding_exception();}
    void array_param_too_shallow(size_t,size_t,size_t){throw string_encoding_exception();}
    void array_param_wrong_width(size_t,size_t,size_t,size_t){throw string_encoding_exception();}
    void recover_branch_state();
    bool branch_execute(bool(string_encoded_array::*)(),size_t depth=0);
    bool branch_execute(bool(string_encoded_array::*)(const string_encoded_array&),const string_encoded_array&,size_t depth=0,size_t other_depth=0);
    bool branch_execute(bool(string_encoded_array::*)(const string_encoded_array&,const string_encoded_array&),const string_encoded_array&,const string_encoded_array&,size_t depth=0,size_t other_depth=0);
    pfc::string8 print() const{return value;}
    NUMERIC_PARSER
    void flatten();void increase_width(size_t);void split(const pfc::string8&);bool expand_depth(size_t);
    void force_reset(){sub_array.force_reset();value.reset();m_depth=~size_t(0);dirty=false;}
    void force_array(size_t depth=1);void append_item_checked(const string_encoded_array&,bool);
    void append_item(const string_encoded_array&);void append_item_val(const string_encoded_array);void set_item(size_t,string_encoded_array&);
    bool _extend(const string_encoded_array&);bool _append(const string_encoded_array&);
    RECURSIVE_WRAPPERS
    bool _pad(const string_encoded_array&,const string_encoded_array&);
    bool _pad_right(const string_encoded_array&,const string_encoded_array&);
    bool _replace_exp(const string_encoded_array&,const string_encoded_array&);
    bool _search_exp(const string_encoded_array&);
    bool _multi_longer(const string_encoded_array&);bool _multi_not();
    bool _multi_if(const string_encoded_array&,const string_encoded_array&);bool _any();
    void set_value(char);void set_value(const char*);void set_value(const pfc::array_t<pfc::string8>&);void encode();
};
SETTERS
ENCODER
RECURSION
COMPARISONS
SHAPE_METHODS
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
    for(const char* left:{"","a","ab"})for(const char* right:{"","a","ab"}){
        A l{pfc::string8(left)},r{pfc::string8(right)};
        l._multi_longer(r);
        check(l.get_cvalue().text==(std::strlen(left)>std::strlen(right)?"1":""));
    }
    const A needle{pfc::string8("x")},yes{pfc::string8("yes")},no{pfc::string8("no")};
    const auto nested_input=enc({"abc","0"});
    for(bool reverse:{false,true}){
        const auto mixed=reverse?enc({"zz",nested_input}):enc({nested_input,"zz"});
        auto expected=[&](const std::string& inner,const std::string& scalar){return reverse?enc({scalar,inner}):enc({inner,scalar});};
        a.set_value(mixed.c_str());check(a.branch_execute(&A::_multi_not));
        check(a.get_depth()==2&&a.get_cvalue().text==expected(enc({"","1"}),""));
        a.set_value(mixed.c_str());check(a.branch_execute(&A::_multi_longer,needle));
        check(a.get_depth()==2&&a.get_cvalue().text==expected(enc({"1",""}),"1"));
        a.set_value(mixed.c_str());check(a.branch_execute(&A::_multi_if,yes,no));
        check(a.get_depth()==2&&a.get_cvalue().text==expected(enc({"yes","no"}),"yes"));
        a.set_value(mixed.c_str());check(a.branch_execute(&A::_any,1));
        check(a.get_depth()==1&&a.get_cvalue().text==expected("1","zz"));
    }
    a.set_value(enc({enc({""}),"zz"}).c_str());check(a.branch_execute(&A::_multi_not));
    check(a.get_depth()==2&&a.get_cvalue().text==enc({enc({""}),""}));
    a.set_value(enc({enc({""}),""}).c_str());check(!a.branch_execute(&A::_multi_not));
    check(a.get_depth()==2&&!a.dirty);
    const A invalid{pfc::string8("[")},pattern{pfc::string8("a")},replacement{pfc::string8("z")};
    const auto regex_input=enc({enc({"abc","xyz"}),"a"});
    A replace_error{pfc::string8("abc")},search_error{pfc::string8("abc")};
    check(replace_error.branch_execute(&A::_replace_exp,invalid,replacement));
    check(search_error.branch_execute(&A::_search_exp,invalid));
    const auto re=replace_error.get_cvalue().text,se=search_error.get_cvalue().text;
    check(!re.empty()&&re!="abc"&&!se.empty()&&se!="abc");
    a.set_value(regex_input.c_str());check(a.branch_execute(&A::_replace_exp,invalid,replacement));
    check(a.get_depth()==2&&a.get_cvalue().text==enc({enc({re,re}),re}));
    a.set_value(regex_input.c_str());check(a.branch_execute(&A::_search_exp,invalid));
    check(a.get_depth()==2&&a.get_cvalue().text==enc({enc({se,se}),se}));
    a.set_value(regex_input.c_str());check(a.branch_execute(&A::_replace_exp,pattern,replacement));
    check(a.get_cvalue().text==enc({enc({"zbc","xyz"}),"z"}));
    a.set_value(regex_input.c_str());check(!a.branch_execute(&A::_replace_exp,pattern,pattern));
    check(!a.dirty&&a.get_cvalue().text==regex_input);
    a.set_value(regex_input.c_str());check(a.branch_execute(&A::_search_exp,pattern));
    check(a.get_cvalue().text==enc({enc({"1",""}),"1"}));
    a.set_value(enc({"abc","xyz"}).c_str());
    const A patterns{pfc::string8(enc({"[","x"}).c_str())};
    check(a.branch_execute(&A::_replace_exp,patterns,replacement));
    check(a.get_cvalue().text==enc({re,"zyz"}));
    {
    // Shape consistency: preserve order, flatten nested and ragged arrays,
    // re-encode on resize, reject impossible expansion before mutation.
    a.set_value(enc({enc({"a","b"}),"c",enc({enc({"d"}),"e"})}).c_str());
    a.flatten();check(a.get_depth()==1&&a.get_width()==5&&a.get_cvalue().text==enc({"a","b","c","d","e"}));
    a.flatten();check(!a.dirty&&a.get_depth()==1);
    a.set_value("scalar");a.flatten();check(a.get_depth()==0&&a.get_cvalue().text=="scalar");
    a.set_value(enc({"a","b"}).c_str());a.increase_width(3);
    check(a.get_depth()==1&&a.get_width()==3&&a.get_cvalue().text==enc({"a","a","a"}));
    a.increase_width(1);check(a.get_width()==1&&a.get_cvalue().text==enc({"a"}));
    a.increase_width(0);check(a.get_depth()==1&&a.get_width()==0&&a.get_cvalue().text==enc({}));
    bool denied=false;try{a.increase_width(1);}catch(const string_encoding_exception&){denied=true;}
    check(denied&&a.get_width()==0&&a.get_cvalue().text==enc({}));
    a.set_value(enc({enc({"b","c"})}).c_str());a.increase_width(2);
    check(a.get_depth()==2&&a.get_width()==2&&a.get_cvalue().text==enc({enc({"b","c"}),enc({"b","c"})}));
    const auto repeat_prior=a.get_cvalue().text;
    denied=false;try{a.increase_width(65537);}catch(const string_encoding_exception&){denied=true;}
    check(denied&&a.get_cvalue().text==repeat_prior);
    a.set_value(enc({std::string(32,'x')}).c_str());const auto large_prior=a.get_cvalue().text;
    denied=false;try{a.increase_width(65536);}catch(const string_encoding_exception&){denied=true;}
    check(denied&&a.get_cvalue().text==large_prior);
    const A len{pfc::string8("4")},too_big{pfc::string8("1048577")},empty_pad{pfc::string8("")},dot{pfc::string8(".")};
    a.set_value("x");check(a.branch_execute(&A::_pad,len,dot)&&a.get_cvalue().text=="x...");
    a.set_value("x");check(a.branch_execute(&A::_pad_right,len,dot)&&a.get_cvalue().text=="...x");
    a.set_value("abcd");check(!a.branch_execute(&A::_pad,len,empty_pad)&&a.get_cvalue().text=="abcd");
    check(!a.branch_execute(&A::_pad_right,len,empty_pad)&&a.get_cvalue().text=="abcd");
    for(bool left:{false,true}){
        a.set_value("x");denied=false;
        try{if(left)a.branch_execute(&A::_pad_right,len,empty_pad);else a.branch_execute(&A::_pad,len,empty_pad);}
        catch(const string_encoding_exception&){denied=true;}
        check(denied&&a.get_cvalue().text=="x");
        denied=false;
        try{if(left)a.branch_execute(&A::_pad_right,too_big,dot);else a.branch_execute(&A::_pad,too_big,dot);}
        catch(const string_encoding_exception&){denied=true;}
        check(denied&&a.get_cvalue().text=="x");
    }
    }
    {
    // Split: exact token order, historical empty-token policy and unchanged rejection.
    const auto split_case=[&](const char* input,const char* delimiter,const std::vector<std::string>& expected){
        a.set_value(input);a.split(pfc::string8(delimiter));
        check(a.get_depth()==1&&a.get_width()==expected.size()&&a.get_cvalue().text==enc(expected));
    };
    split_case("Single",";",{"Single"});
    split_case("a;b",";",{"a","b"});
    split_case("",";",{});
    split_case(";a;;b;",";",{"","a","","b"});
    split_case(";",";",{""});
    split_case("a::b::","::",{"a","b"});
    split_case("a\xC2\xB7" "b","\xC2\xB7",{"a","b"});
    a.set_value("single");bool split_denied=false;
    try{a.split(pfc::string8(""));}catch(const string_encoding_exception&){split_denied=true;}
    check(split_denied&&a.get_depth()==0&&a.get_cvalue().text=="single");
    a.set_value("");split_denied=false;
    try{a.split(pfc::string8(""));}catch(const string_encoding_exception&){split_denied=true;}
    check(split_denied&&a.get_depth()==0&&a.get_cvalue().text.empty());
    a.set_value(enc({"a","b"}).c_str());split_denied=false;
    try{a.split(pfc::string8(";"));}catch(const string_encoding_exception&){split_denied=true;}
    check(split_denied&&a.get_width()==2&&a.get_cvalue().text==enc({"a","b"}));
    a.set_value(static_cast<char>(LIST_START));split_denied=false;
    try{a.split(pfc::string8(";"));}catch(const string_encoding_exception&){split_denied=true;}
    check(split_denied&&a.get_depth()==0&&a.get_cvalue().text==std::string(1,LIST_START));
    }
    {
    a.set_value("Title");
    check(a.expand_depth(1)&&a.get_depth()==1&&a.get_width()==1&&a.get_cvalue().text==enc({"Title"}));
    check(!a.expand_depth(1)&&!a.dirty);
    check(a.expand_depth(2)&&a.get_depth()==2&&a.get_cvalue().text==enc({enc({"Title"})}));
    a.set_value("");check(a.expand_depth(2)&&a.get_cvalue().text==enc({enc({""})}));
    a.set_value(enc({"a","b"}).c_str());check(a.expand_depth(2)&&a.get_cvalue().text==enc({enc({"a"}),enc({"b"})}));
    a.set_value(enc({"left",enc({"right"})}).c_str());check(a.expand_depth(2)&&a.get_cvalue().text==enc({enc({"left"}),enc({"right"})}));
    a.set_value("kept");bool depth_denied=false;
    try{a.expand_depth(65);}catch(const string_encoding_exception&){depth_denied=true;}
    check(depth_denied&&a.get_depth()==0&&a.get_cvalue().text=="kept");
    check(a.expand_depth(64)&&a.get_depth()==64&&a.get_cvalue().text==std::string(64,LIST_START)+"kept"+std::string(64,LIST_END));
    const auto deep_before=a.get_cvalue().text;depth_denied=false;
    try{a.expand_depth(1);}catch(const string_encoding_exception&){depth_denied=true;}
    check(depth_denied&&a.get_depth()==64&&a.get_cvalue().text==deep_before);
    check(!a.expand_depth(0)&&a.get_cvalue().text==deep_before);
    pfc::array_t<pfc::string8> no_children;a.set_value(no_children);
    check(a.expand_depth(2)&&a.get_cvalue().text==enc({enc({""})}));
    }
    {
    const A append_nested{pfc::string8(enc({"n"}).c_str())},append_new{pfc::string8("new")};
    for(bool byval:{false,true}){
        a.set_value("keep");bool append_denied=false;
        try{if(byval)a.append_item_val(append_nested);else a.append_item(append_nested);}catch(const string_encoding_exception&){append_denied=true;}
        check(append_denied&&a.get_depth()==0&&!a.get_width()&&!a.dirty&&a.get_cvalue().text=="keep");
        if(byval)a.append_item_val(append_new);else a.append_item(append_new);
        check(a.get_depth()==1&&a.get_width()==2&&a.get_cvalue().text==enc({"keep","new"}));
    }
    a.force_reset();a.force_array();bool append_denied=false;
    try{a.append_item(append_nested);}catch(const string_encoding_exception&){append_denied=true;}
    check(append_denied&&a.get_depth()==1&&!a.get_width());
    a.append_item_val(append_nested);check(a.get_depth()==2&&a.get_width()==1&&a.get_cvalue().text==enc({enc({"n"})}));
    a.force_reset();a.append_item(append_nested);check(a.get_depth()==2&&a.get_width()==1&&a.get_cvalue().text==enc({enc({"n"})}));
    a.force_reset();a.append_item_val(append_new);check(a.get_depth()==1&&a.get_width()==1&&a.get_cvalue().text==enc({"new"}));
    a.append_item(a.get_citem(0));check(a.get_width()==2&&a.get_cvalue().text==enc({"new","new"}));
    a.set_value("self");a.append_item(a);check(a.get_width()==2&&a.get_cvalue().text==enc({"self","self"}));
    const A too_deep_append{pfc::string8(nested(64).c_str())},unset_append;
    for(const A* invalid_append:{&too_deep_append,&unset_append}){
        a.force_reset();append_denied=false;
        try{a.append_item_val(*invalid_append);}catch(const string_encoding_exception&){append_denied=true;}
        check(append_denied&&a.get_depth()==~size_t(0)&&!a.get_width()&&!a.dirty);
    }
    a.force_reset();a.append_item(A(pfc::string8(nested(63).c_str())));check(a.get_depth()==64&&a.get_width()==1&&a.get_cvalue().text==nested(64));
    a.force_reset();a.force_array(2);append_denied=false;
    try{a.append_item_val(append_new);}catch(const string_encoding_exception&){append_denied=true;}
    check(append_denied&&a.get_depth()==2&&!a.get_width());
    }
    {
    const auto force_wrap=[](const char* text,size_t depth){return std::string(depth,LIST_START)+text+std::string(depth,LIST_END);};
    const auto force_denied=[](auto f){try{f();}catch(const string_encoding_exception&){return true;}return false;};
    a.set_value("keep");a.force_array(2);check(a.get_depth()==2&&a.get_width()==1&&a.get_cvalue().text==force_wrap("keep",2));
    a.set_value("keep");a.force_array();check(a.get_depth()==1&&a.get_cvalue().text==force_wrap("keep",1));
    a.force_array(2);check(a.get_depth()==1&&!a.dirty&&a.get_cvalue().text==force_wrap("keep",1));
    a.set_value("");a.force_array(3);check(a.get_depth()==3&&a.get_cvalue().text==force_wrap("",3));
    for(size_t depth:{size_t(0),size_t(65)}){
        a.set_value("keep");check(force_denied([&]{a.force_array(depth);})&&a.get_depth()==0&&!a.get_width()&&!a.dirty&&a.get_cvalue().text=="keep");
        a.force_reset();check(force_denied([&]{a.force_array(depth);})&&a.get_depth()==~size_t(0)&&!a.get_width()&&!a.dirty);
    }
    a.force_reset();a.force_array(2);check(a.get_depth()==2&&!a.get_width()&&a.get_cvalue().text==enc({}));
    a.set_value("x");a.force_array(64);check(a.get_depth()==64&&a.get_cvalue().text==force_wrap("x",64));
    A force_replacement{pfc::string8("new")},nested_item{pfc::string8("n")},unset_item;nested_item.force_array();
    a.set_value("keep");check(force_denied([&]{a.set_item(0,force_replacement);})&&a.get_depth()==0&&a.get_cvalue().text=="keep");
    a.force_reset();check(force_denied([&]{a.set_item(0,force_replacement);})&&a.get_depth()==~size_t(0)&&!a.dirty);
    a.set_value("old");a.force_array();a.get_cvalue();
    check(force_denied([&]{a.set_item(1,force_replacement);})&&!a.dirty&&a.get_cvalue().text==force_wrap("old",1));
    check(force_denied([&]{a.set_item(0,nested_item);})&&!a.dirty&&a.get_cvalue().text==force_wrap("old",1));
    check(force_denied([&]{a.set_item(0,unset_item);})&&!a.dirty&&a.get_cvalue().text==force_wrap("old",1));
    a.set_item(0,force_replacement);check(a.dirty&&a.get_cvalue().text==force_wrap("new",1));
    a.set_value("left");a.force_array();a.append_item(force_replacement);a.set_item(0,a.sub_array[1]);check(a.get_width()==2&&a.get_cvalue().text==enc({"new","new"}));
    a.set_value("x");a.force_array(64);a.get_cvalue();A deep_item{pfc::string8("y")};deep_item.force_array(64);
    check(force_denied([&]{a.set_item(0,deep_item);})&&!a.dirty&&a.get_cvalue().text==force_wrap("x",64));
    }
    {
    const auto rec_denied=[](auto f){try{f();}catch(const string_encoding_exception&){return true;}return false;};
    A rec_unset,rec_more{pfc::string8("more")},rec_empty,rec_nested{pfc::string8(enc({"n"}).c_str())};
    rec_empty.force_array();
    a.set_value("keep");
    check(rec_denied([&]{a.shallow_append(rec_unset);})&&a.get_depth()==0&&!a.get_width()&&!a.dirty&&a.get_cvalue().text=="keep");
    a.shallow_extend(rec_more);check(a.get_depth()==0&&!a.get_width()&&a.get_cvalue().text=="keep");
    a.force_array();a.shallow_append(rec_more);check(a.get_cvalue().text==enc({"keep","more"}));
    check(rec_denied([&]{a.shallow_append(rec_nested);})&&!a.dirty&&a.get_cvalue().text==enc({"keep","more"}));
    check(rec_denied([&]{a.shallow_extend(rec_more);})&&!a.dirty&&a.get_cvalue().text==enc({"keep","more"}));
    a.shallow_extend(rec_empty);check(!a.dirty&&a.get_cvalue().text==enc({"keep","more"}));
    a.shallow_extend(a);check(a.get_cvalue().text==enc({"keep","more","keep","more"}));
    a.shallow_append(a.get_citem(0));check(a.get_cvalue().text==enc({"keep","more","keep","more","keep"}));
    a.set_value(enc({enc({"x"}),"y"}).c_str());a.shallow_extend(a);
    check(a.get_depth()==2&&a.get_cvalue().text==enc({enc({"x"}),"y",enc({"x"}),"y"}));
    a.set_value(enc({enc({"a","b"}),enc({"c","d"})}).c_str());
    A rec_rows{pfc::string8(enc({"x","y"}).c_str())};a.append(rec_rows);
    check(a.get_depth()==2&&a.get_cvalue().text==enc({enc({"a","b","x"}),enc({"c","d","y"})}));
    A rec_extra{pfc::string8(enc({enc({"u"}),enc({"v"})}).c_str())};a.extend(rec_extra);
    const auto rec_expected=enc({enc({"a","b","x","u"}),enc({"c","d","y","v"})});
    check(a.get_depth()==2&&a.get_cvalue().text==rec_expected);
    A rec_wrong{pfc::string8(enc({"x","y","z"}).c_str())};
    check(rec_denied([&]{a.append(rec_wrong);})&&!a.dirty&&a.get_cvalue().text==rec_expected);
    a.force_reset();a.force_array(64);A rec_deep{pfc::string8(nested(63).c_str())};
    a.shallow_append(rec_deep);check(a.get_depth()==64&&a.get_width()==1&&a.get_cvalue().text==nested(64));
    }
    std::cout<<"ENCODED_ARRAY_ORIGINAL_PASS checks="<<checks<<'\n';
}
'''.replace('SETTERS', setters).replace('ENCODER', encoder).replace('RECURSION', recursion).replace('COMPARISONS', comparisons).replace('SHAPE_METHODS', shape_methods).replace('NUMERIC_PARSER', numeric_parser).replace('RECURSIVE_WRAPPERS', wrappers)
with tempfile.TemporaryDirectory(prefix='discogger-encoded-array-') as tmp:
    cpp=Path(tmp)/'test.cpp'; exe=Path(tmp)/('test.exe' if a.compiler=='cl' else 'test')
    cpp.write_text(fixture, encoding='utf-8')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'test.obj')]
    else:
        # GCC 15 regex automaton emits optimizer-dependent maybe-uninitialized
        # diagnostics inside libstdc++ at O1. Keep Werror and both sanitizers;
        # run this correctness (not performance) fixture unoptimized with GCC.
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O0' if a.compiler == 'g++' else '-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe)]+(['probe'] if a.baseline else []),cwd=tmp,check=True)
