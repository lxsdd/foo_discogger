#!/usr/bin/env python3
"""Compile original OAuth state/methods with synthetic credential/transport mocks.
No network, secrets or OAuth acceptance. Can compile with MSVC on either native lane.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser()
p.add_argument('--source',type=Path,default=ROOT/'fetcher.cpp')
p.add_argument('--header',type=Path,default=ROOT/'fetcher.h')
p.add_argument('--compiler',choices=['g++','cl'],default='g++')
p.add_argument('--qa',action='store_true')
p.add_argument('--case',choices=['all','allocation','replacement','signing'],default='all')
a=p.parse_args()
source=a.source.read_text(encoding='utf-8-sig'); header=a.header.read_text(encoding='utf-8-sig')
methods=source[source.index('void Fetcher::set_oauth('):]
modern='// OAUTH_STATE_BEGIN:' in header
if modern:
    fields=header.split('// OAUTH_STATE_BEGIN:',1)[1].split('\n',1)[1].split('// OAUTH_STATE_END',1)[0]
    lifecycle='Fetcher() = default; ~Fetcher() = default; bool has_client() { return m_oauth_state && m_oauth_state->client; }'
else:
    fields=header[header.index('\t// OAuth stuff'):header.index('\t// Guards all rate state')]
    lifecycle='Fetcher():consumer(nullptr),oauth(nullptr),access_token(nullptr),request_token(nullptr){} ~Fetcher(){delete oauth;delete access_token;delete consumer;delete request_token;} bool has_client(){return oauth!=nullptr;}'
harness=r'''
#include <string>
#include "HTTP_HEADER_PATH"
#ifdef _WIN32
#define NOMINMAX
#include "PERSONAL_HEADER_PATH"
#else
namespace discogger_auth {
constexpr char marker[] = "discogger:personal:dpapi:v1";
std::string header(std::string_view) { return {}; }
}
#endif
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
namespace pfc {
struct string8 {
 std::string value;
 string8()=default; string8(const char* v):value(v){}
 const char* get_ptr() const{return value.c_str();}
 size_t get_length() const{return value.size();}
 string8& operator<<(const char* s){value+=s;return *this;}
 string8& operator<<(const string8& s){value+=s.value;return *this;}
 bool operator==(const string8& s)const{return value==s.value;}
};
}
struct network_exception:std::runtime_error{using runtime_error::runtime_error;};
struct foo_discogs_exception:std::runtime_error{using runtime_error::runtime_error;};
struct aborted:std::runtime_error{aborted():runtime_error("abort") {}};
struct abort_callback{bool cancel=false;void check(){if(cancel)throw aborted();}};
void log_msg(const char*){}
namespace OAuth {
struct life{std::atomic<bool> alive{true};};
inline int consumers=0,tokens=0,clients=0;
inline bool fail_token=false,fail_client=false;
inline std::function<void()> signing_hook;
struct Consumer{
 std::string k,s;std::shared_ptr<life> lease=std::make_shared<life>();
 Consumer(const std::string& key,const std::string& secret):k(key),s(secret){++consumers;}
 ~Consumer(){lease->alive=false;--consumers;}
 const std::string& key()const{return k;} const std::string& secret()const{return s;}
};
using KeyValuePairs=std::string;
inline KeyValuePairs ParseKeyValuePairs(const char* s){return s;}
struct Token{
 std::string k,s,p; std::shared_ptr<life> lease=std::make_shared<life>();
 Token(const std::string& key,const std::string& secret):Token(key,secret,""){}
 Token(const std::string& key,const std::string& secret,const std::string& pin):k(key),s(secret),p(pin){if(fail_token)throw std::bad_alloc();++tokens;}
 ~Token(){lease->alive=false;--tokens;}
 const std::string& key()const{return k;} const std::string& secret()const{return s;}
 const std::string& pin()const{return p;} void setPin(const std::string& v){p=v;}
 static Token extract(const std::string& data){return Token(data,"synthetic-secret");}
};
struct Http{enum Method{Get};};
struct Client{
 const Consumer* c;const Token* t;std::shared_ptr<life> lease=std::make_shared<life>();
 Client(const Consumer* consumer,const Token* token=nullptr):c(consumer),t(token){if(fail_client)throw std::bad_alloc();++clients;}
 ~Client(){lease->alive=false;--clients;}
 std::string getFormattedHttpHeader(Http::Method,const char* url){
  auto own=lease,consumer=c->lease,token=t?t->lease:nullptr;
  std::string result=c->key()+":"+(t?t->key():"")+":"+url;
  if(signing_hook)signing_hook();
  if(!own->alive||!consumer->alive||(token&&!token->alive))throw network_exception("dead signing dependency");
  return result;
 }
 std::string getURLQueryString(Http::Method,const char* url,const char* ="",bool=false){return std::string(url)+":"+(t?t->pin():"");}
};
}
#define CONSUMER_KEY "synthetic-key"
#define CONSUMER_SECRET "synthetic-secret"
#define REQUEST_TOKEN_URL "https://api.discogs.com/oauth/request_token"
#define AUTHORIZE_URL "https://www.discogs.com/oauth/authorize"
#define ACCESS_TOKEN_URL "https://api.discogs.com/oauth/access_token"
bool valid_identity(const char* body){return std::string(body)=="synthetic-request";}
class Fetcher {
public:
 FIELDS
 LIFECYCLE
 int requests=0;
 std::function<void(const pfc::string8&,const pfc::string8&,pfc::string8&,abort_callback&)> transport;
 void fetch_html(const pfc::string8& url,const pfc::string8& params,pfc::string8& out,abort_callback& abort,bool){
  ++requests; abort.check(); if(transport)transport(url,params,out,abort);else out="synthetic-request";
 }
 void set_oauth(const pfc::string8&,const pfc::string8&);
 void init_oauth(); void update_oauth(const pfc::string8&,const pfc::string8&);
 void test_oauth(const pfc::string8&,const pfc::string8&,abort_callback&);
 pfc::string8 oauth_sign_url_header(const pfc::string8&,const pfc::string8&);
 pfc::string8 get_oauth_authorize_url(abort_callback&);
 OAuth::Token* generate_oauth(pfc::string8&,abort_callback&);
};
METHODS
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
void synthetic_env(const char* name,const char* value){
#if defined(_WIN32)
 assert(_putenv_s(name,value)==0);
#else
 assert(setenv(name,value,1)==0);
#endif
}
#endif
void signing_race(){
 Fetcher f;f.set_oauth("old","secret");
  // Hold actual signing in the library mock while another original method updates.
  std::atomic<bool> entered{false},release{false},started{false},done{false};
  OAuth::signing_hook=[&]{entered=true;while(!release.load())std::this_thread::yield();};
  std::string signed_value;
  std::thread signer([&]{signed_value=f.oauth_sign_url_header("url","").value;});
  while(!entered.load())std::this_thread::yield();
  std::thread updater([&]{started=true;f.update_oauth("new","secret");done=true;});
  while(!started.load())std::this_thread::yield();
  std::this_thread::sleep_for(std::chrono::milliseconds(30));assert(!done.load());
  release=true;signer.join();updater.join();OAuth::signing_hook={};
  assert(signed_value=="synthetic-key:old:url");assert(f.oauth_sign_url_header("url","").value=="synthetic-key:new:url");
}
int main(int argc,char** argv){
#ifdef _WIN32
 {
  const std::string synthetic = "SyntheticFixtureOnly12345678901234567890";
  const auto sealed = discogger_auth::protect(synthetic);
  assert(!sealed.empty() && sealed.find(synthetic)==std::string::npos);
  assert(discogger_auth::recover(sealed)==synthetic);
  assert(discogger_auth::protect(synthetic+"\r\nX: bad").empty());
  assert(discogger_auth::recover(sealed.substr(4)).empty());
  Fetcher probe;
  probe.update_oauth(sealed.c_str(),discogger_auth::marker);
  abort_callback cancel;
  probe.test_oauth(sealed.c_str(),discogger_auth::marker,cancel);
  for(auto url:{"https://api.discogs.com/oauth/identity","https://api.discogs.com/database/search"})
   assert(probe.oauth_sign_url_header(url,"").value=="Authorization: Discogs token="+synthetic);
  for(auto url:{"https://api.discogs.com.invalid/", "http://api.discogs.com/", "https://i.discogs.com/"}) {
   bool denied=false;
   try{probe.oauth_sign_url_header(url,"");}catch(const network_exception&){denied=true;}
   assert(denied);
  }
  std::cout<<"R100 protected token roundtrip, origin, identity and search header PASS\n";
 }
#endif
 assert(argc==2); std::string selected=argv[1];unsigned cases=0;
 if(selected=="allocation"||selected=="all"){
  Fetcher f;f.set_oauth("old","secret");
  OAuth::fail_client=true;bool failed=false;
  try{f.update_oauth("new","secret");}catch(const std::bad_alloc&){failed=true;}
  OAuth::fail_client=false;assert(failed);assert(f.has_client());
  assert(f.oauth_sign_url_header("url","").value=="synthetic-key:old:url");++cases;
 }
 if(selected=="replacement"||selected=="all"){
  const int before=OAuth::consumers;
  {Fetcher f;f.set_oauth("one","secret");f.set_oauth("two","secret");
   assert(OAuth::consumers==before+1);++cases;}
  assert(OAuth::consumers==before);++cases;
 }
 if(selected=="signing"){signing_race();++cases;}
 if(selected!="all"){std::cout<<"OAUTH_ORIGINAL_PASS cases="<<cases<<'\n';return 0;}
 {
  Fetcher f;bool rejected=false;
  try{f.oauth_sign_url_header("url","");}catch(const network_exception&){rejected=true;}
  assert(rejected);++cases;
  f.init_oauth();assert(f.oauth_sign_url_header("url","").value=="synthetic-key::url");++cases;
  f.update_oauth("old","secret");assert(f.oauth_sign_url_header("url","q=1").value=="synthetic-key:old:url?q=1");++cases;
  OAuth::fail_token=true;bool failed=false;
  try{f.update_oauth("new","secret");}catch(const std::bad_alloc&){failed=true;}
  OAuth::fail_token=false;assert(failed);assert(f.oauth_sign_url_header("url","").value=="synthetic-key:old:url");++cases;
  OAuth::fail_client=true;failed=false;
  try{f.set_oauth("new","secret");}catch(const std::bad_alloc&){failed=true;}
  OAuth::fail_client=false;assert(failed);assert(f.oauth_sign_url_header("url","").value=="synthetic-key:old:url");++cases;
  signing_race();++cases;
  f.update_oauth("new","secret");
  abort_callback abort;pfc::string8 pin("1234");
  assert(f.generate_oauth(pin,abort)==nullptr);assert(f.requests==0);++cases;
  auto url=f.get_oauth_authorize_url(abort);assert(url.value.find("synthetic-request")!=std::string::npos);++cases;
  f.update_oauth("new","secret"); // no-op must retain the active PIN exchange
  f.transport=[](const pfc::string8&,const pfc::string8& query,pfc::string8& out,abort_callback&){assert(query.value.find(":1234")!=std::string::npos);out="synthetic-access";};
  std::unique_ptr<OAuth::Token> token(f.generate_oauth(pin,abort));assert(token&&token->key()=="synthetic-access");++cases;
  // Configuration can change during transport: no mutex held, stale reply refused.
  f.transport=[&](const pfc::string8&,const pfc::string8&,pfc::string8& out,abort_callback&){f.update_oauth("changed","secret");out="stale";};
  rejected=false;try{token.reset(f.generate_oauth(pin,abort));}catch(const network_exception&){rejected=true;}assert(rejected);++cases;
  rejected=false;try{f.get_oauth_authorize_url(abort);}catch(const network_exception&){rejected=true;} // same update becomes no-op: valid response now
  assert(!rejected);++cases;
  f.transport=[&](const pfc::string8&,const pfc::string8&,pfc::string8& out,abort_callback&){f.update_oauth("again","secret");out="stale";};
  rejected=false;try{f.get_oauth_authorize_url(abort);}catch(const network_exception&){rejected=true;}assert(rejected);++cases;
  // Newer authorization response wins over an older in-flight request.
  bool nested=false;
  f.transport=[&](const pfc::string8&,const pfc::string8&,pfc::string8& out,abort_callback& callback){
   if(!nested){nested=true;f.get_oauth_authorize_url(callback);out="older";}else out="newer";
  };
  rejected=false;try{f.get_oauth_authorize_url(abort);}catch(const network_exception&){rejected=true;}assert(rejected);++cases;
  f.transport=[](const pfc::string8&,const pfc::string8&,pfc::string8& out,abort_callback&){out="access";};
  token.reset(f.generate_oauth(pin,abort));assert(token);++cases;
  // A new request token invalidates an older access exchange.
  f.transport=[&](const pfc::string8& target,const pfc::string8&,pfc::string8& out,abort_callback& callback){if(target.value==ACCESS_TOKEN_URL)f.get_oauth_authorize_url(callback);out="replacement";};
  rejected=false;try{token.reset(f.generate_oauth(pin,abort));}catch(const network_exception&){rejected=true;}assert(rejected);++cases;
  abort.cancel=true;int before=f.requests;bool cancelled=false;
  try{f.get_oauth_authorize_url(abort);}catch(const aborted&){cancelled=true;}assert(cancelled&&f.requests==before);++cases;
  cancelled=false;try{token.reset(f.generate_oauth(pin,abort));}catch(const aborted&){cancelled=true;}assert(cancelled&&f.requests==before);++cases;
  abort.cancel=false;
  f.transport=[](const pfc::string8&,const pfc::string8&,pfc::string8& out,abort_callback& callback){out="partial";callback.cancel=true;};
  cancelled=false;try{f.get_oauth_authorize_url(abort);}catch(const aborted&){cancelled=true;}assert(cancelled);++cases;
  abort.cancel=false;assert(f.generate_oauth(pin,abort)==nullptr);++cases;
 }
 assert(OAuth::consumers==0&&OAuth::tokens==0&&OAuth::clients==0);++cases;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
 {
  Fetcher f; bool rejected=false;
  synthetic_env("DISCOGS_OAUTH_CONSUMER_KEY","synthetic-qa-key");
  synthetic_env("GITHUB_ACTIONS","true");
  try{f.set_oauth("ignored","ignored");}catch(const foo_discogs_exception&){rejected=true;}
  assert(rejected&&!f.has_client());++cases;
  synthetic_env("DISCOGS_OAUTH_CONSUMER_SECRET","synthetic-qa-secret");
  synthetic_env("DISCOGS_OAUTH_ACCESS_TOKEN","synthetic-qa-access");
  synthetic_env("DISCOGS_OAUTH_TOKEN_SECRET","synthetic-qa-token-secret");
  synthetic_env("GITHUB_ACTIONS","false");rejected=false;
  try{f.set_oauth("ignored","ignored");}catch(const foo_discogs_exception&){rejected=true;}
  assert(rejected&&!f.has_client());++cases;
  synthetic_env("GITHUB_ACTIONS","true");f.set_oauth("ignored","ignored");
  assert(f.oauth_sign_url_header("url","").value=="synthetic-qa-key:synthetic-qa-access:url");++cases;
  f.update_oauth("updated","secret");
  assert(f.oauth_sign_url_header("url","").value=="synthetic-qa-key:updated:url");++cases;
 }
 assert(OAuth::consumers==0&&OAuth::tokens==0&&OAuth::clients==0);
 assert(cases==27);
#else
 assert(cases==23);
#endif
 std::cout<<"OAUTH_ORIGINAL_PASS cases="<<cases<<'\n';
}
'''.replace('HTTP_HEADER_PATH',(ROOT/'http_status_util.h').as_posix()).replace('PERSONAL_HEADER_PATH',(ROOT/'personal_auth.h').as_posix()).replace('FIELDS',fields).replace('LIFECYCLE',lifecycle).replace('METHODS',methods)
with tempfile.TemporaryDirectory(prefix='discogger-oauth-') as tmp:
 cpp=Path(tmp)/'oauth.cpp';cpp.write_text(harness)
 exe=Path(tmp)/('oauth.exe' if a.compiler=='cl' else 'oauth')
 cmd=['cl','/D_CRT_SECURE_NO_DEPRECATE','/nologo','/std:c++17','/EHsc','/W4','/WX','/O2',str(cpp),'/Fe:'+str(exe),'/Fo:'+str(Path(tmp)/'oauth.obj')] if a.compiler=='cl' else ['g++','-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-pthread','-O2',str(cpp),'-o',str(exe)]
 if a.qa: cmd.insert(1, "/DDISCOGGER_RUNNER_MEDIA_QA" if a.compiler=="cl" else "-DDISCOGGER_RUNNER_MEDIA_QA")
 # Match the existing real Release project's CRT declaration policy; retain
 # /W4 /WX and all lifetime/concurrency assertions (no numeric warning disables).
 if a.compiler=='cl':
  assert '_CRT_SECURE_NO_DEPRECATE' in (ROOT/'foo_discogger.vcxproj').read_text(encoding='utf-8-sig')
 subprocess.run(cmd,check=True)
 env={k:v for k,v in os.environ.items() if not k.startswith("DISCOGS_OAUTH_")}
 subprocess.run([str(exe),a.case],check=True,timeout=15,env=env)
