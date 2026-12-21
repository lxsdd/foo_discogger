#include <algorithm>
#include <cassert>
#include <chrono>
// Mimic Windows headers' function-like max macro while compiling our policy.
#define max(a, b) forbidden_legacy_windows_max_macro
#include "../discogger_cache_expiry.h"
#undef max
using namespace std::chrono;
int main() {
    using discogger_cache::fresh_network_releases;
    assert(fresh_network_releases(true,false,false,3599s,1h));
    assert(!fresh_network_releases(true,false,false,3600s,1h));
    assert(!fresh_network_releases(true,true,false,1s,1h));
    assert(!fresh_network_releases(true,false,true,1s,1h));
    assert(!fresh_network_releases(false,false,false,0s,1h));
    assert(!fresh_network_releases(true,false,false,-1s,1h));
    using discogger_cache::group;
    using discogger_cache::ttl;
    using discogger_cache::expired;
    assert(discogger_cache::artist_hours(0) == 1);
    assert(discogger_cache::artist_hours(10000) == 720);
    assert(discogger_cache::entity_days(0) == 1);
    const seconds artist = ttl(group::artist_releases, 24, false, 30);
    const seconds entity = ttl(group::other_entity, 24, true, 30);
    assert(artist == hours(24) && entity == hours(720));
    assert(ttl(group::other_entity, 24, false, 30) == seconds::max());
    assert(!expired(hours(23), artist));
    assert(!expired(artist - seconds(1), artist));
    assert(expired(artist, artist) && expired(artist + seconds(1), artist));
    assert(!expired(-minutes(5), artist) && expired(-minutes(6), artist));
    assert(!expired(hours(50000), seconds::max()));
    assert(ttl(group::artist_releases, 1, true, 365) == hours(1));
    assert(ttl(group::artist_releases, 720, false, 0) == hours(720));
    assert(ttl(group::other_entity, 2, true, 0) == hours(24));
    using discogger_cache::reuse_artist_releases;
    assert(!reuse_artist_releases(false, false, true, true, false, seconds(0), artist));
    assert(reuse_artist_releases(true, true, true, true, false, hours(500), artist));
    assert(!reuse_artist_releases(true, true, true, false, false, seconds(1), artist));
    assert(reuse_artist_releases(true, false, true, false, false, artist - seconds(1), artist));
    assert(!reuse_artist_releases(true, false, true, false, false, artist, artist));
    assert(reuse_artist_releases(true, true, false, false, false, hours(23), artist));
    assert(!reuse_artist_releases(true, true, false, false, false, hours(24), artist));
    assert(!reuse_artist_releases(true, true, true, true, true, seconds(0), artist));
    assert(!reuse_artist_releases(true, false, true, true, false, -seconds(1), artist));

}
