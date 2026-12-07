"""Execute the exact public Fetcher wrappers with a synthetic SDK transport boundary.

No HTTP/OAuth or real user data. The production definitions are extracted verbatim;
only the private transport implementation and SDK value types are supplied here.
--html-source permits proving the old stale-text behavior with its original body.
"""
import argparse
import hashlib
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]


def definition(source, name):
    start = source.index('void Fetcher::' + name + '(')
    opening = source.index('{', start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--html-source', type=pathlib.Path)
    args = parser.parse_args()
    source = (ROOT / 'fetcher.cpp').read_text(encoding='utf-8-sig')
    html_source = args.html_source.read_text(encoding='utf-8-sig') if args.html_source else source
    wrappers = definition(html_source, 'fetch_html') + '\n' + definition(source, 'fetch_url')
    prelude = r'''
#include <cassert>
#include <cstring>
#include <iostream>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>
#include "http_status_util.h"
using t_uint8 = unsigned char;
namespace pfc {
struct string8 {
    std::string value;
    string8() = default;
    string8(const char* p) : value(p) {}
    string8(const char* p, std::size_t n) : value(n ? std::string(p, n) : std::string()) {}
    string8& operator=(const char* p) { value = p; return *this; }
    const char* get_ptr() const { return value.c_str(); }
};
template<class T> struct array_t {
    std::vector<T> bytes;
    void set_size(std::size_t n) { bytes.resize(n); }
    std::size_t get_size() const { return bytes.size(); }
    T* get_ptr() { return bytes.data(); }
};
}
struct aborted { int code = 17; };
struct http_error { int code = 429; };
struct io_error { int code = 31; };
struct abort_callback {
    bool fail = false;
    unsigned calls = 0, fail_at = 0;
    void check() { ++calls; if (fail || (fail_at && calls == fail_at)) throw aborted{}; }
};
struct Fetcher {
    int mode = 0, calls = 0;
    std::string seen_url, seen_params;
    void fetch_html(const pfc::string8&, const pfc::string8&, pfc::string8&, abort_callback&, bool = true);
    void fetch_url(const pfc::string8&, const pfc::string8&, pfc::array_t<t_uint8>&, abort_callback&, bool, const pfc::string8&);
    void fetch_url_impl(const pfc::string8& url, const pfc::string8& params,
                        pfc::array_t<t_uint8>& out, abort_callback& abort, bool, const pfc::string8&) {
        ++calls;
        seen_url = url.value; seen_params = params.value;
        abort.check();
        out.set_size(3); std::memcpy(out.get_ptr(), "new", 3);
        switch (mode) {
        case 1: throw aborted{};
        case 2: throw http_error{};
        case 3: throw io_error{};
        case 4: throw std::runtime_error("invalid synthetic gzip");
        case 5: throw std::bad_alloc{};
        case 6: throw 23;
        case 7: abort.fail = true; break;
        case 8: out.set_size(0); break;
        }
    }
};
template<class Call> bool preserves(int mode, Call call) {
    try { call(); }
    catch (const aborted& e) { return mode == 1 && e.code == 17; }
    catch (const http_error& e) { return mode == 2 && e.code == 429; }
    catch (const io_error& e) { return mode == 3 && e.code == 31; }
    catch (const std::runtime_error& e) { return mode == 4 && std::string(e.what()) == "invalid synthetic gzip"; }
    catch (const std::bad_alloc&) { return mode == 5; }
    catch (int value) { return mode == 6 && value == 23; }
    return false;
}
'''
    tests = r'''
int main() {
    Fetcher fetcher;
    pfc::string8 url("synthetic-url"), params("synthetic-query"), html("old-result");
    pfc::array_t<t_uint8> bytes;
    abort_callback abort;
    unsigned checks = 0;
    for (int mode = 1; mode <= 6; ++mode) {
        fetcher.mode = mode;
        bytes.set_size(9);
        const auto calls = fetcher.calls;
        assert(preserves(mode, [&] { fetcher.fetch_url(url, params, bytes, abort, false, "synthetic"); }));
        assert(bytes.get_size() == 0 && fetcher.calls == calls + 1); ++checks;
        html = "old-result";
        assert(preserves(mode, [&] { fetcher.fetch_html(url, params, html, abort, false); }));
        assert(html.value.empty() && fetcher.calls == calls + 2); ++checks;
    }
    fetcher.mode = 0; abort.fail = true; html = "old-result";
    assert(preserves(1, [&] { fetcher.fetch_html(url, params, html, abort, false); }));
    assert(html.value.empty()); ++checks;
    abort.fail = false; fetcher.mode = 7; html = "old-result";
    assert(preserves(1, [&] { fetcher.fetch_html(url, params, html, abort, false); }));
    assert(html.value.empty()); ++checks;
    abort.fail = false; fetcher.mode = 7; bytes.set_size(9);
    assert(preserves(1, [&] { fetcher.fetch_url(url, params, bytes, abort, false, "synthetic"); }));
    assert(bytes.get_size() == 0); ++checks;
    abort.fail = false; abort.calls = 0; abort.fail_at = 3; fetcher.mode = 0; html = "old-result";
    assert(preserves(1, [&] { fetcher.fetch_html(url, params, html, abort, false); }));
    assert(html.value.empty()); ++checks;
    abort.fail_at = 0;
    abort.fail = false; fetcher.mode = 0;
    fetcher.fetch_html(url, params, html, abort, false);
    assert(html.value == "new"); ++checks;
    fetcher.mode = 8; html = "old-result";
    fetcher.fetch_html(url, params, html, abort, false);
    assert(html.value.empty()); ++checks;
    fetcher.mode = 0; html = "aliased-url";
    fetcher.fetch_html(html, params, html, abort, false);
    assert(html.value == "new" && fetcher.seen_url == "aliased-url"); ++checks;
    html = "aliased-query";
    fetcher.fetch_html(url, html, html, abort, false);
    assert(html.value == "new" && fetcher.seen_params == "aliased-query"); ++checks;
    assert(checks == 20);
    std::cout << "ORIGINAL_FETCH_OUTPUT_BOUNDARIES=PASS checks=" << checks << '\n';
}
'''
    with tempfile.TemporaryDirectory(prefix='discogger-original-fetch-output-') as name:
        root = pathlib.Path(name)
        unit = root / 'original.cpp'
        unit.write_text(prelude + wrappers + tests, encoding='utf-8')
        exe = root / 'test'
        subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-pedantic',
                        '-O2', '-I', str(ROOT), str(unit), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print('ORIGINAL_FETCH_WRAPPERS_SHA256=' + hashlib.sha256(wrappers.encode()).hexdigest())


if __name__ == '__main__':
    main()
