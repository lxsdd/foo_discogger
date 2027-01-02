#include "../discogger_lazy_artwork.h"
#include <iostream>
using namespace discogger_ui;
int main() {
  int assertions=0, failed=0;
  auto check=[&](bool ok, const char* label){ ++assertions; if(!ok){++failed;std::cout<<"FAIL "<<label<<"\n";}};
  auto scenario=[&](preview_slot slot,bool network){
    lazy_artwork_requests r;
    r.open_artwork(); auto first=r.begin(slot,network);
    check(bool(first),"initial"); if(!first)return;
    check(r.complete(slot,first,false),"settle fail or empty");
    for(int i=0;i<100;++i){r.open_artwork();check(!r.begin(slot,network),"no loop while open");}
    r.close_artwork();r.open_artwork();
    auto second=r.begin(slot,network);
    check(bool(second)&&second!=first,"retry on user reopen");
    if(!second)return;
    check(!r.complete(slot,first,true),"stale callback cannot settle replacement");
    check(r.complete(slot,second,true),"retry success");
    r.close_artwork();r.open_artwork();
    check(!r.begin(slot,network),"successful result preserved");
  };
  scenario({preview_job_kind::remote,0,false},true);
  scenario({preview_job_kind::remote,1,false},false);
  scenario({preview_job_kind::local,0,false},false);
  const preview_slot cover{preview_job_kind::remote,0,false}, links{preview_job_kind::links,0,false};
  lazy_artwork_requests a;
  auto in_flight=a.begin(cover,true,false,true);
  check(bool(in_flight),"cover before pane");a.open_artwork();
  check(!a.begin(cover,true),"inflight coalesced");
  a.close_artwork();check(!preview_cancelled(in_flight),"preview cover preserved");
  check(a.complete(cover,in_flight,false),"cover failed while closed");
  a.open_artwork();auto new_cover=a.begin(cover,true);
  check(bool(new_cover),"failed hidden cover recover on pane open");
  auto link=a.begin(links,true,true);
  check(bool(link)&&a.complete(links,link,false),"link failure");
  a.close_artwork();a.open_artwork();
  check(!a.begin(links,true,false),"link still explicit only");
  check(bool(a.begin(links,true,true)),"explicit link retry preserved");
  lazy_artwork_requests b;b.open_artwork();
  auto old=b.begin(cover,false);auto upgrade=b.begin(cover,true);
  check(bool(old)&&bool(upgrade)&&preview_cancelled(old),"cache network upgrade");
  b.close_artwork();check(preview_cancelled(upgrade),"nonpreview work cancelled");
  b.open_artwork();auto again=b.begin(cover,true);
  check(bool(again)&&!b.complete(cover,upgrade,true),"old canceled completion rejected");
  std::cout<<assertions-failed<<"/"<<assertions<<" assertions PASS\n";
  return failed?1:0;
}
