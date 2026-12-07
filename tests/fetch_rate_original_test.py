#!/usr/bin/env python3
"""Compile the original rate transactions; only SDK strings/replies are mocked.
No network, OAuth or user data. --source accepts the pre-fix original for regression proof.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('--reply-first', action='store_true')
parser.add_argument('--source', type=Path, default=ROOT / 'fetcher.cpp')
args = parser.parse_args()
source = args.source.read_text(encoding='utf-8-sig')
if '// RATE_PREPARE_BEGIN' in source:
    prepare = source.split('// RATE_PREPARE_BEGIN:', 1)[1].split('\n', 1)[1].split('// RATE_PREPARE_END', 1)[0]
    reply = source.split('// RATE_REPLY_BEGIN:', 1)[1].split('\n', 1)[1].split('// RATE_REPLY_END', 1)[0]
else:
    # Exact old inline transactions, keeping their original state accesses.
    start = source.index('\tif (isImageUrl) {', source.index('void Fetcher::fetch_url_impl'))
    prepare = source[start:source.index('\n\ttry {\n\t\tconst http_request::ptr request', start)]
    start = source.index('\t\t\t\tpfc::string8 rate_header_buffer;')
    reply = source[start:source.index('\n\t\t\t\t// Parse the actual HTTP status', start)]
    reply = reply.replace('\t\t\t\tpfc::string8 msg_ratelimits;\n', '')

harness = r'''
#include "interruptible_wait.h"
#include "http_status_util.h"
#include <cassert>
#include <atomic>
#include <ctime>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
using DWORD = unsigned long;
namespace chrono = std::chrono;
#define ROLLING_AVG_ALPHA (0.1/5)
namespace pfc {
struct string8 {
    std::string value;
    string8() = default;
    string8(const char* s):value(s){}
    const char* c_str() const { return value.c_str(); }
    size_t length() const { return value.size(); }
    size_t get_length() const { return value.size(); }
    template<class T> string8& operator<<(const T& v) { std::ostringstream s; s << v; value += s.str(); return *this; }
};
std::ostream& operator<<(std::ostream& o, const string8& s) { return o << s.value; }
}
void log_msg(const char*) {}
void log_msg(const pfc::string8&) {}
struct aborted : std::runtime_error { aborted():runtime_error("abort"){} };
struct abort_callback {
    std::atomic<bool> cancel{false};
    std::atomic<unsigned> checks{0};
    void check() { ++checks; if(cancel.load()) throw aborted(); }
};
struct reply_mock {
    std::map<std::string,std::string> headers;
    bool get_http_header(const char* key, pfc::string8& out) {
        auto it=headers.find(key); if(it==headers.end()) return false;
        out.value=it->second; return true;
    }
};
struct Fetcher {
    std::mutex m_rate_mutex;
    chrono::steady_clock::time_point m_last_fetch=chrono::steady_clock::now();
    double m_fetch_wait_rolling_avg=1;
    size_t m_ratelimit_max=60,m_ratelimit_remaining=60,m_ratelimit_threshold=30;
    bool m_ratelimit_cruise=false;
    double m_throttle_delta=0;
    size_t m_current_minute=0;
    unsigned prepare(bool use_api, bool isImageUrl, abort_callback& p_abort) {
        bool use_oauth=false;
        (void)use_oauth;
        pfc::string8 msg_average;
        unsigned throttle_wait=0;
        PREPARE
        return throttle_wait;
    }
    pfc::string8 reply(reply_mock* r, bool use_api, bool isImageUrl, abort_callback& p_abort) {
        (void)p_abort;
        pfc::string8 msg_ratelimits;
        REPLY
        return msg_ratelimits;
    }
};
int main() {
    unsigned cases=0;
    // Both original transactions must stay untouched while queued cancellation
    // is processed. Keep the owner lock held until the worker has terminated.
    for (bool response : {false,true}) {
        Fetcher f; abort_callback abort; reply_mock r;
        r.headers={{"X-Discogs-Ratelimit","120"},{"X-Discogs-Ratelimit-Remaining","90"}};
        std::atomic<bool> stopped{false};
        std::unique_lock<std::mutex> owner(f.m_rate_mutex);
        std::thread worker([&] {
            try { if(response) f.reply(&r,true,false,abort); else f.prepare(false,true,abort); }
            catch(const aborted&) { stopped=true; }
        });
        // Pre-fix reply has no abort check: avoid waiting forever on old code.
        for(unsigned n=0; n<1000 && !abort.checks.load(); ++n)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        abort.cancel=true;
        worker.join();
        assert(stopped.load());
        assert(f.m_ratelimit_max==60 && f.m_ratelimit_remaining==60 && f.m_ratelimit_threshold==30);
        assert(!f.m_ratelimit_cruise && f.m_throttle_delta==0);
        owner.unlock(); ++cases;
        // Cancellation must not poison subsequent work on the same Fetcher.
        abort.cancel=false;
        auto message=f.reply(&r,true,false,abort);
        assert(f.m_ratelimit_max==120 && f.m_ratelimit_remaining==90 && f.m_ratelimit_threshold==90);
        assert(message.length()>0); ++cases;
    }
    Fetcher f; abort_callback abort;
    assert(f.prepare(false,false,abort)==0); ++cases;
    auto wait=f.prepare(false,true,abort);
    assert(wait==1000 && f.m_ratelimit_max==20 && f.m_ratelimit_threshold==10); ++cases;
    reply_mock image;
    f.reply(&image,false,true,abort);
    assert(f.m_ratelimit_remaining==19); ++cases;
    f.m_ratelimit_remaining=0;
    f.reply(&image,false,true,abort);
    assert(f.m_ratelimit_remaining==0); ++cases;
    Fetcher malformed; reply_mock invalid;
    invalid.headers={{"X-Discogs-Ratelimit","601"},{"X-Discogs-Ratelimit-Remaining","-1"}};
    malformed.reply(&invalid,true,false,abort);
    assert(malformed.m_ratelimit_max==60 && malformed.m_ratelimit_remaining==30); ++cases;
    // Concurrent replies decrement the actual shared rate state without loss.
    Fetcher concurrent; concurrent.m_ratelimit_remaining=20;
    auto consume=[&] { abort_callback ok; for(unsigned n=0;n<10;++n) concurrent.reply(&image,false,true,ok); };
    std::thread a(consume),b(consume); a.join();b.join();
    assert(concurrent.m_ratelimit_remaining==0); ++cases;
    assert(cases==10);
    std::cout << "FETCH_RATE_ORIGINAL_PASS cases=" << cases << '\n';
}
'''.replace('PREPARE', prepare).replace('REPLY', reply)
if args.reply_first:
    harness = harness.replace('{false,true}', '{true,false}')
harness = '#include <iostream>\n' + harness
with tempfile.TemporaryDirectory(prefix='discogger-rate-') as tmp:
    cpp=Path(tmp)/'rate.cpp'; exe=Path(tmp)/'rate'
    cpp.write_text(harness)
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-error=sign-compare','-pedantic','-O2','-pthread','-I',str(ROOT),str(cpp),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True,timeout=10)
