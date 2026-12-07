#include "../discogger_version_requests.h"
#include <cassert>
#include <iostream>
#include <thread>
#include <type_traits>
#include <utility>
using discogger_async::version_request_key;
using discogger_async::version_request_registry;
int main() {
    static_assert(!std::is_copy_constructible_v<version_request_registry>);
    static_assert(!std::is_move_constructible_v<version_request_registry>);
    int m=1, n=2; unsigned cases=0;
#define CHECK(x) do { ++cases; assert(x); } while(false)
    const version_request_key key{&m, 4, 8, 2, 0, 7, "12", "title"};
    version_request_registry reg;
    auto token=reg.acquire(key);
    CHECK(token && reg.owns(token));
    CHECK(!reg.acquire(key));
    CHECK(!reg.owns({}));
    version_request_registry other;
    CHECK(!other.owns(token));
    auto new_dialog=other.acquire(key);
    CHECK(new_dialog && other.owns(new_dialog) && !reg.owns(new_dialog));
    auto different=key; different.master=&n;
    auto t2=reg.acquire(different); CHECK(t2 && reg.owns(t2));
    different=key; ++different.search;
    auto t3=reg.acquire(different); CHECK(t3 && reg.owns(t3));
    different=key; ++different.filter;
    auto t4=reg.acquire(different); CHECK(t4 && reg.owns(t4));
    different=key; ++different.mode;
    auto t5=reg.acquire(different); CHECK(t5 && reg.owns(t5));
    different=key; ++different.position;
    auto t6=reg.acquire(different); CHECK(t6 && reg.owns(t6));
    different=key; ++different.tree_generation;
    auto t9=reg.acquire(different); CHECK(t9 && reg.owns(t9));
    different=key; different.artist="13";
    auto t7=reg.acquire(different); CHECK(t7 && reg.owns(t7));
    different=key; different.filter_text="other";
    auto t8=reg.acquire(different); CHECK(t8 && reg.owns(t8));
    different=key; different.master=nullptr; CHECK(!reg.acquire(different));
    different=key; different.position=-1; CHECK(!reg.acquire(different));
    // Failed start, error and cancellation release only their own lease.
    token.reset();
    auto retry=reg.acquire(key); CHECK(retry && reg.owns(retry));
    CHECK(reg.owns(t2) && reg.owns(t3)); CHECK(!reg.acquire(key));
    // A worker may release the last shared_ptr without dereferencing the UI.
    std::thread worker([lease=std::move(retry)]() mutable {lease.reset();});worker.join();
    retry=reg.acquire(key); CHECK(retry && reg.owns(retry));
    auto retained=retry; retry.reset(); CHECK(!reg.acquire(key));
    retained.reset(); retry=reg.acquire(key); CHECK(retry && reg.owns(retry));
    version_request_registry::lease orphan;
    {version_request_registry temporary;orphan=temporary.acquire(key);CHECK(temporary.owns(orphan));}
    CHECK(orphan && !reg.owns(orphan)); orphan.reset();
    for(int i=0;i<1000;++i){different=key;different.position=i+1; if(i!=0){auto transient=reg.acquire(different);CHECK(transient);}}
    CHECK(reg.owns(retry)); CHECK(!reg.acquire(key));
    std::cout << "VERSION_REQUESTS_PASS checks=" << cases << '\n';
}
