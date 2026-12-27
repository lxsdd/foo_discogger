#include "../discogger_search_responses.h"
#include <future>
#include <iostream>
using namespace discogger_search;
struct cancellation {
    int remaining = 10000;
    void check() { if (--remaining == 0) throw std::runtime_error("cancelled"); }
};
static void require(bool ok) { if (!ok) throw std::logic_error("search cache invariant"); }
int main() {
    using session = response_store::session;
    response_store cache;
    cancellation token;
    const auto now = response_store::clock::now();
    const auto end = now + response_store::lifetime;
    require(public_search_endpoint("https://api.discogs.com/database/search"));
    require(public_search_endpoint("https://api.discogs.com/releases/12"));
    for (auto url : {"https://api.discogs.com/releases/12/rating/user",
        "https://api.discogs.com/users/me", "https://api.discogs.com/masters/2?x",
        "http://api.discogs.com/artists/2"}) require(!public_search_endpoint(url));
    std::future<bool> waiter;
    {
        session s(cache, "same", token);
        s.stage("page1", "abc", now);
        require(*s.lookup("page1", now) == "abc" && !s.lookup("page2"));
        require(std::async(std::launch::async, [&] {
            cancellation stop{2};
            try { session blocked(cache, "same", stop); }
            catch (const std::runtime_error&) { return true; }
            return false;
        }).get());
        waiter = std::async(std::launch::async, [&] {
            cancellation other;
            session next(cache, "same", other);
            return bool(next.lookup("page1", now));
        });
        s.commit(now);
    }
    require(waiter.get());
    {
        session s(cache, "same", token);
        require(bool(s.lookup("page1", end - std::chrono::milliseconds(1))));
        require(!s.lookup("page1", end));
        s.stage("bad", "failed");
        s.reject();
        s.commit();
    }
    { session s(cache, "same", token); s.stage("cancel", "x"); }
    {
        session s(cache, "same", token);
        require(!s.lookup("bad") && !s.lookup("cancel"));
        s.stage("old", "x");
        cache.clear();
        s.commit();
    }
    {
        session s(cache, "same", token);
        require(!s.lookup("old"));
        s.stage("keep","old",now);
        s.commit(now);
    }
    {
        session s(cache, "same", token);
        s.stage("keep","new",now+std::chrono::seconds(1));
        s.stage("large", std::string(response_store::capacity, 'x'));
        s.commit(now+std::chrono::seconds(1));
    }
    {
        session s(cache, "same", token);
        require(*s.lookup("keep",now+std::chrono::seconds(1))=="old");
        for (int i=0; i<257; ++i) s.stage(std::to_string(i), "x", now);
        s.commit(now);
    }
    {
        session s(cache, "same", token);
        require(!s.lookup("large") && !s.lookup("256") && !s.lookup("255") && !s.lookup("0"));
    }
    for (int failure=0; failure<3; ++failure) {
        cache.clear();
        {
            session s(cache, "same", token);
            s.stage("a","first",now);
            s.stage("b","next",now+std::chrono::seconds(1));
            if (failure==1) s.stage("a","conflict",now);
            if (failure==2) s.stage("c","",now);
            s.commit(failure==0 ? end : now+std::chrono::seconds(1));
        }
        session s(cache, "same", token);
        require(!s.lookup("a",end) && !s.lookup("b",end));
    }
    cache.clear();
    {
        session s(cache,"boundary",token);
        for (int i=0; i<256; ++i) s.stage(std::to_string(i),"x",now);
        s.stage("0","x",now);
        s.commit(now);
    }
    {
        session s(cache,"boundary",token);
        for (int i=0; i<256; ++i) require(bool(s.lookup(std::to_string(i),now)));
    }
    for (int mode = 0; mode < 3; ++mode) {
        std::array<long long,30> times{};
        for (auto& sample : times) {
            cache.clear();
            if (mode) {
                session seed(cache,"probe",token);
                seed.stage("probe","complete",now);
                seed.commit(now);
            }
            const auto start = response_store::clock::now();
            session probe(cache,"probe",token);
            const auto row = probe.lookup("probe",mode==2 ? end : now);
            sample = std::chrono::duration_cast<std::chrono::nanoseconds>(
                response_store::clock::now()-start).count();
            require(bool(row)==(mode==1));
            if (row) require(*row=="complete");
        }
        std::sort(times.begin(),times.end());
        std::cout << "R115 lookup mode=" << mode << " n=30 median_ns="
                  << (times[14]+times[15])/2 << " p95_ns=" << times[28] << "\n";
    }
    std::cout << "R99 search cache PASS\n";
}
