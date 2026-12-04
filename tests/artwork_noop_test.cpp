#include <cassert>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <string>
#include <vector>
// Simulate Windows.h's min() macro during SDK header compilation.
#define min(a,b) forbidden_windows_min_macro
#include "../discogger_artwork_noop.h"
#undef min

using discogger_write_safety::artwork_bytes_equal;
using discogger_write_safety::artwork_stream_matches;
// Exercise exactly the helper used by both production artwork writers.
void commit_readback_cases() {
    using discogger_write_safety::artwork_commit_result;
    using discogger_write_safety::commit_artwork_with_readback;
    const std::string expected = "synthetic-cover";
    for (int mode = 0; mode < 8; ++mode) {
        std::string disk = mode == 0 ? expected : "original-cover";
        int commits = 0, reads = 0;
        struct aborted {};
        bool failed = false, cancelled = false;
        auto outcome = artwork_commit_result::unverified;
        try {
            outcome = commit_artwork_with_readback([&]() {
                if (disk == expected) return false;
                ++commits;
                if (mode == 3) throw std::runtime_error("commit failed");
                if (mode != 2) disk = expected;
                if (mode == 6) disk.back() = 'x';
                if (mode == 7) disk.clear();
                return true;
            }, [&]() {
                ++reads;
                if (mode == 4) throw std::runtime_error("readback failed");
                if (mode == 5) throw aborted{};
                return artwork_bytes_equal(disk.data(),disk.size(),expected.data(),expected.size());
            });
        } catch (const std::runtime_error&) { failed = true; }
          catch (const aborted&) { cancelled = true; }
        assert(commits == (mode == 0 ? 0 : 1));
        assert(reads == (mode == 0 || mode == 3 ? 0 : 1));
        assert(failed == (mode == 3 || mode == 4));
        assert(cancelled == (mode == 5));
        if (mode == 0) assert(outcome == artwork_commit_result::unchanged && disk == expected);
        if (mode == 1) assert(outcome == artwork_commit_result::verified && disk == expected);
        if (mode == 2 || mode == 6 || mode == 7) assert(outcome == artwork_commit_result::unverified);
        if (mode == 4 || mode == 5) assert(disk == expected); // already committed; not rolled back
    }
}
int main() {
    commit_readback_cases();
    const std::string a = "jpeg data alpha";
    const std::string b = "jpeg data beta!";
    assert(artwork_bytes_equal(a.data(),a.size(),a.data(),a.size()));
    assert(!artwork_bytes_equal(a.data(),a.size(),b.data(),b.size()));
    assert(!artwork_bytes_equal(nullptr,a.size(),a.data(),a.size()));
    assert(!artwork_bytes_equal(a.data(),a.size(),nullptr,a.size()));
    assert(!artwork_bytes_equal(a.data(),0,a.data(),0));
    assert(!artwork_bytes_equal(a.data(),a.size()-1,a.data(),a.size()));
    std::size_t offset = 0, calls = 0;
    auto read = [&](void* dst, std::size_t sz) -> std::size_t {
        ++calls;
        std::memcpy(dst, a.data()+offset, sz);
        offset += sz;
        return sz;
    };
    assert(artwork_stream_matches(a.size(),a.data(),a.size(),read));
    assert(offset == a.size() && calls > 0);
    calls = 0;
    assert(!artwork_stream_matches(a.size()+1,a.data(),a.size(),read));
    assert(calls == 0);
    // Same-length but different on-disk bytes must not pass as a no-op.
    assert(b.size() == a.size());
    offset = 0;
    auto readDifferent = [&](void* dst, std::size_t sz)->std::size_t {
        std::memcpy(dst, b.data() + offset, sz); offset += sz; return sz;
    };
    assert(!artwork_stream_matches(b.size(),a.data(),a.size(),readDifferent));
    std::vector<unsigned char> big(64000);
    for (std::size_t i=0;i<big.size();++i) big[i] = static_cast<unsigned char>(i%251);
    offset = calls = 0;
    auto readBig = [&](void* dest, std::size_t n)->std::size_t {
        ++calls; std::memcpy(dest,big.data()+offset,n); offset+=n; return n;
    };
    assert(artwork_stream_matches(big.size(),big.data(),big.size(),readBig));
    assert(offset==big.size() && calls>=3);
    bool threw=false;
    try { artwork_stream_matches(a.size(),a.data(),a.size(),
        [](void*,std::size_t n)->std::size_t { return n-1; }); }
    catch(const std::runtime_error&) { threw=true; }
    assert(threw);
    // The decision must not invoke any writer for identical embedded/sidecar bytes.
    int writes=0;
    if (!artwork_bytes_equal(a.data(),a.size(),a.data(),a.size())) ++writes;
    assert(writes==0);
    if (!artwork_bytes_equal(a.data(),a.size(),b.data(),b.size())) ++writes;
    assert(writes==1);
}
