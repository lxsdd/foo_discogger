#!/usr/bin/env python3
"""Compile actual scalar arithmetic, sum and number parsing with synthetic SDK boundaries."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--compiler', choices=['g++', 'clang++', 'cl'], default='g++')
p.add_argument('--source', type=Path, default=ROOT/'string_encoded_array.cpp')
p.add_argument('--header', type=Path, default=ROOT/'string_encoded_array.h')
p.add_argument('--baseline-div-zero', action='store_true')
a = p.parse_args()
s = a.source.read_text(encoding='utf-8-sig')
h = a.header.read_text(encoding='utf-8-sig')
start = s.index('inline void PRINTDOUBLE(')
printer = s[start:s.index('\n}\n', start)+2]
start = s.index('bool string_encoded_array::_multi_add(')
methods = s[start:s.index('pfc::string8 string_encoded_array::print()', start)].strip()
start = h.index('inline int get_numeric_value() const {')
parsers = h[start:h.index('\n\tvoid set_value(const char c);', start)].strip()
fixture = r'''
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
namespace pfc {
struct string8 {
    std::string text;
    string8()=default;
    string8(const char* x):text(x){}
    const char* get_ptr() const{return text.c_str();}
    operator const char*() const{return get_ptr();}
    size_t get_length() const{return text.size();}
    void reset(){text.clear();}
    string8& operator<<(int n){text+=std::to_string(n);return *this;}
    string8& operator<<(const string8& x){text+=x.text;return *this;}
    friend std::ostream& operator<<(std::ostream& out,const string8& x){return out<<x.text;}
};
// Pinned SDK string_is_numeric uses ASCII digits only, rejects empty strings.
bool string_is_numeric(const char* s){bool valid=false;for(;*s;++s){if(*s<'0'||*s>'9')return false;valid=true;}return valid;}
}
struct string_encoding_exception:std::exception {
    std::string message;
    template<class T> string_encoding_exception& operator<<(const T& v){std::ostringstream s;s<<v;message+=s.str();return *this;}
    const char* what() const noexcept override{return message.c_str();}
};
#define PFC_ASSERT(x) assert(x)
template<class T> struct Array:std::vector<T>{using std::vector<T>::operator=;void force_reset(){this->clear();}};
struct string_encoded_array {
    pfc::string8 value;
    size_t m_depth=0;
    Array<string_encoded_array> sub_array;
    string_encoded_array()=default;
    explicit string_encoded_array(const char* v):value(v){}
    bool has_array() const{return m_depth>0;}
    size_t get_width() const{return sub_array.size();}
    void array_param_too_deep(size_t){string_encoding_exception e;e<<"Array parameter too deep.";throw e;}
    PARSERS
    bool _multi_add(const string_encoded_array&);bool _multi_sub(const string_encoded_array&);
    bool _multi_mul(const string_encoded_array&);bool _multi_div(const string_encoded_array&);
    bool _multi_divd(const string_encoded_array&);bool _multi_mod(const string_encoded_array&);
    bool _multi_round(const string_encoded_array&);bool _multi_min(const string_encoded_array&);
    bool _multi_max(const string_encoded_array&);bool _sum();
};
PRINTER
METHODS
using A=string_encoded_array;
using Op=bool(A::*)(const A&);
unsigned checks=0;
void check(bool ok){if(!ok)throw std::runtime_error("numeric check "+std::to_string(checks+1));++checks;}
void result(Op op,const char* x,const char* y,const char* expected){A a(x),b(y);(a.*op)(b);check(a.value.text==expected);}
void reject(Op op,const char* x,const char* y,const char* diagnostic){A a(x),b(y);bool caught=false;try{(a.*op)(b);}catch(const string_encoding_exception& e){caught=std::string(e.what()).find(diagnostic)!=std::string::npos;}check(caught&&a.value.text==x);}
int main(int argc,char**){
    if(argc>1){A a("7"),b("0");a._multi_div(b);return 0;}
    result(&A::_multi_div,"7","2","3");result(&A::_multi_div,"2147483647","1","2147483647");result(&A::_multi_div,"0","7","0");
    reject(&A::_multi_div,"7","0","Invalid integer division");reject(&A::_multi_div,"7","","Invalid integer division");
    reject(&A::_multi_div,"2147483648","1","Invalid integer parameter");reject(&A::_multi_div,"1","2147483648","Invalid integer parameter");
    reject(&A::_multi_div,"-7","2","Invalid integer parameter");reject(&A::_multi_div,"7","2x","Invalid integer parameter");
    result(&A::_multi_mod,"7","2","1");result(&A::_multi_mod,"-7","2","-1");result(&A::_multi_mod,"5.5","2","1.5");
    for(const char* zero:{"0","-0",""})reject(&A::_multi_mod,"7",zero,"Invalid modulo divisor");
    result(&A::_multi_round,"1.2","0","1");result(&A::_multi_round,"-1.2","0","-1");result(&A::_multi_round,"1.5","0","2");result(&A::_multi_round,"-1.5","0","-2");
    result(&A::_multi_round,"1.125","2","1.13");result(&A::_multi_round,"-1.125","2","-1.13");result(&A::_multi_round,"-0.1","0","0");
    result(&A::_multi_round,"1","20","1");result(&A::_multi_round,"1","308","1");result(&A::_multi_round,"0","1","0");
    reject(&A::_multi_round,"1","309","Invalid rounding precision");reject(&A::_multi_round,"0","309","Invalid rounding precision");reject(&A::_multi_round,"1","-1","Invalid integer parameter");reject(&A::_multi_round,"1e308","1","Rounding scale overflow");
    result(&A::_multi_divd,"7","2","3.5");result(&A::_multi_divd,"7","0","7");result(&A::_multi_divd,"0","0","0");reject(&A::_multi_divd,"1e308","0.1","Non-finite arithmetic result");
    result(&A::_multi_add,"2","3","5");result(&A::_multi_sub,"2","3","-1");result(&A::_multi_mul,"2.5","4","10");result(&A::_multi_min,"5","2","2");result(&A::_multi_max,"2","5","5");
    reject(&A::_multi_add,"1e308","1e308","Non-finite arithmetic result");reject(&A::_multi_sub,"1e308","-1e308","Non-finite arithmetic result");reject(&A::_multi_mul,"1e308","2","Non-finite arithmetic result");
    for(const char* bad:{"nan","inf","-inf","1e999","bad"}){reject(&A::_multi_add,"2",bad,"Invalid numeric parameter");reject(&A::_multi_add,bad,"2","Invalid numeric parameter");}
    {A a("encoded");a.m_depth=1;a.sub_array={A("1"),A("2.5"),A("")};check(a._sum()&&a.value.text=="3.5"&&a.sub_array.empty()&&a.m_depth==0);}
    {A a("encoded");a.m_depth=1;a.sub_array={A("1e308"),A("1e308")};bool caught=false;try{a._sum();}catch(const string_encoding_exception& e){caught=std::string(e.what()).find("Non-finite arithmetic result")!=std::string::npos;}check(caught&&a.value.text=="encoded"&&a.sub_array.size()==2&&a.m_depth==1);}
    {A a("encoded");a.m_depth=1;a.sub_array={A(""),A("")};check(!a._sum()&&a.value.text=="encoded"&&a.sub_array.size()==2);}
    {A a("12.5suffix");check(a.get_numeric_double_value()==12.5);}
    std::cout<<"FORMATTER_ARITHMETIC_ORIGINAL_PASS checks="<<checks<<'\n';
}
'''.replace('PARSERS', parsers).replace('PRINTER', printer).replace('METHODS', methods)
with tempfile.TemporaryDirectory(prefix='discogger-arithmetic-') as tmp:
    cpp=Path(tmp)/'test.cpp'; exe=Path(tmp)/('test.exe' if a.compiler=='cl' else 'test')
    cpp.write_text(fixture, encoding='utf-8')
    if a.compiler=='cl':
        cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'test.obj')]
    else:
        cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined,float-cast-overflow','-fno-sanitize-recover=all','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
        if a.baseline_div_zero: cmd.insert(1,'-Wno-unused-value')
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(exe)]+(['probe'] if a.baseline_div_zero else []),cwd=tmp,check=True)
