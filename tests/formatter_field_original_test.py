#!/usr/bin/env python3
"""Compile the complete original process_field with minimal SDK/provider boundaries."""
import argparse
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--compiler',choices=['g++','clang++','cl'],default='g++');p.add_argument('--source',type=Path,default=ROOT/'multiformat.cpp');a=p.parse_args()
s=a.source.read_text(encoding='utf-8-sig');start=s.index('bool titleformat_hook_impl_multiformat::process_field(');end=s.find('bool titleformat_hook_impl_multiformat::process_function(',start);body=s[start:end if end!=-1 else len(s)].strip()
fixture=r'''
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
namespace pfc {
constexpr size_t infinite_size=~size_t(0);
struct string8 {std::string value;string8()=default;string8(const char*s):value(s){}string8(const char*s,size_t n):value(s,n){}operator const char*()const{return value.c_str();}size_t get_length()const{return value.size();}};
}
#define STR_EQUALN(a,b,n) (::strncmp(a,b,n)==0)
struct cmp_str {bool operator()(const char*a,const char*b)const{return std::strcmp(a,b)<0;}};
struct foo_discogs_exception:std::exception {std::string msg;foo_discogs_exception& operator<<(const char*s){msg+=s;return *this;}const char* what()const noexcept override{return msg.c_str();}};
struct missing_data_exception{};
void log_msg(const char*){}
struct abort_callback_impl{};
pfc::string8 substr(const pfc::string8&s,size_t start,size_t n){return pfc::string8(s.value.c_str()+start,n);}
struct string_encoded_array {pfc::string8 value;size_t depth=0;void limit_depth(size_t){}void expand_depth(size_t n){depth=n;}void encode(){}const pfc::string8& get_cvalue()const{return value;}};
struct Artists {size_t size=0;size_t get_size()const{return size;}};
struct Object {std::string name;Artists artists;size_t calls=0;string_encoded_array get_data(const pfc::string8&tag,int,abort_callback_impl&){++calls;if(tag.value=="MISSING")throw missing_data_exception{};return {pfc::string8((name+":"+tag.value).c_str()),0};}};
using Ptr=std::shared_ptr<Object>;
namespace titleformat_inputtypes {constexpr int unknown=0;}
struct titleformat_text_out {std::string value;size_t writes=0;void write(int,const char*s,size_t n){++writes;value=n==pfc::infinite_size?std::string(s):std::string(s,n);}};
struct titleformat_hook_impl_multiformat {const Ptr*release=nullptr,*release_track=nullptr,*artist=nullptr,*release_disc=nullptr,*master_release=nullptr,*image=nullptr;int p_status=0;std::map<const char*,string_encoded_array,cmp_str> custom_map;bool process_field(titleformat_text_out*,const char*,size_t,bool&);};
BODY
unsigned checks=0;
void check(bool b){if(!b)throw std::runtime_error("field check "+std::to_string(checks+1));++checks;}
int main(){titleformat_hook_impl_multiformat h;Ptr r=std::make_shared<Object>(),t=std::make_shared<Object>(),a=std::make_shared<Object>(),d=std::make_shared<Object>(),m=std::make_shared<Object>(),i=std::make_shared<Object>(),empty;
 r->name="release";t->name="track";a->name="artist";d->name="disc";m->name="master";i->name="image";h.release=&r;h.release_track=&t;h.artist=&a;h.release_disc=&d;h.master_release=&m;h.image=&i;
 h.custom_map["CUSTOM"]={pfc::string8("custom"),0};
 auto run=[&](const std::string& n,const std::string& expected){std::vector<char> raw(n.begin(),n.end());titleformat_text_out out;bool found=false;check(h.process_field(&out,raw.data(),raw.size(),found)&&found&&out.writes==1&&out.value==expected);};
 auto reject=[&](const char*name,size_t n){titleformat_text_out out;bool found=true;auto before=r->calls+t->calls+a->calls+d->calls+m->calls+i->calls;check(!h.process_field(&out,name,n,found)&&!found&&!out.writes&&before==r->calls+t->calls+a->calls+d->calls+m->calls+i->calls);};
 run("RELEASE_ID","release:ID");run("<RELEASE_ID>","release:ID");run("<<RELEASE_ID>>","release:ID");run("ARTIST_NAME","artist:NAME");run("DISC_ID","disc:ID");run("TRACK_TITLE","track:TITLE");run("MASTER_RELEASE_ID","master:ID");run("IMAGE_URL","image:URL");run("ARTISTS_NAME","release:ARTISTS_NAME");t->artists.size=1;run("ARTISTS_NAME","track:ARTISTS_NAME");run("CUSTOM","custom");run("<CUSTOM>","custom");run("<<CUSTOM>>","custom");run(std::string(64,'<')+"CUSTOM"+std::string(64,'>'),"custom");const std::string too_deep_field=std::string(65,'<')+"RELEASE_ID"+std::string(65,'>');reject(too_deep_field.data(),too_deep_field.size());run("RELEASE_\xc3\xa9","release:\xc3\xa9");
 reject(nullptr,0);reject(nullptr,1);reject("",0);reject("<",1);reject("<>",2);reject("<<>>",4);reject("<<<>>>",6);reject("<RELEASE_ID",11);reject("RELEASE_ID>",11);reject("CUSTOM\0OTHER",12);reject("RELEASE_ID",pfc::infinite_size);
 for(const std::string prefix:{"RELEASE_","ARTISTS_","ARTIST_","TRACK_","DISC_","MASTER_RELEASE_","IMAGE_"}){for(size_t n=1;n<=prefix.size();++n){std::vector<char> exact(prefix.begin(),prefix.begin()+static_cast<std::ptrdiff_t>(n));reject(exact.data(),exact.size());}reject((prefix+"ID").data(),prefix.size());}
 {titleformat_text_out out;bool found=true;auto before=r->calls;check(!h.process_field(&out,"RELEASE_MISSING",15,found)&&!found&&!out.writes&&r->calls==before+1);}h.release=&empty;reject("RELEASE_ID",10);h.release=&r;h.release_track=&empty;run("ARTISTS_NAME","release:ARTISTS_NAME");reject("TRACK_TITLE",11);h.artist=&empty;reject("ARTIST_NAME",11);h.release_disc=&empty;reject("DISC_ID",7);h.master_release=&empty;reject("MASTER_RELEASE_ID",17);h.image=&empty;reject("IMAGE_URL",9);
 bool found=true;check(!h.process_field(nullptr,"CUSTOM",6,found)&&!found);
 std::cout<<"FORMATTER_FIELD_ORIGINAL_PASS checks="<<checks<<'\n';
}
'''.replace('BODY',body)
with tempfile.TemporaryDirectory(prefix='discogger-field-') as tmp:
 cpp=Path(tmp)/'field.cpp';exe=Path(tmp)/('field.exe' if a.compiler=='cl' else 'field');cpp.write_text(fixture,encoding='utf-8')
 if a.compiler=='cl':cmd=['cl','/nologo','/std:c++17','/EHsc','/W4','/WX',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'field.obj')]
 else:cmd=[a.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-g','-O1','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie',str(cpp),'-o',str(exe)]
 subprocess.run(cmd,cwd=tmp,check=True);subprocess.run([str(exe)],cwd=tmp,check=True)
