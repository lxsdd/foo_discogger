#pragma once
#include "../http_status_util.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <stdexcept>
#include <string>

namespace discogger_http_qa {
struct cancelled {};
struct io_failure {};
struct http_failure { int status; };

// Original shared reader; native host instantiates it with the original PFC
// buffer. The inclusive/oversize cases read an actual disposable binary file.
template <typename Buffer>
std::size_t run(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    if (!fs::create_directory(folder)) throw std::runtime_error("Stale HTTP stream fixture");
    struct cleanup {
        fs::path path;
        ~cleanup() { std::error_code ec; fs::remove_all(path, ec); }
    } owned{folder};
    Buffer out;
    std::size_t checks = 0;
    const auto check = [&](bool ok) {
        if (!ok) throw std::runtime_error("Original bounded HTTP reader regression");
        ++checks;
    };
    const auto idle = [] {};
    const auto memory = [&](const std::string& bytes, std::size_t chunk) {
        std::size_t offset = 0;
        const bool ok = discogger_net::read_bounded_http_stream(out,
            [&](void* p, std::size_t n) {
                const auto count = (std::min)(n, (std::min)(chunk, bytes.size() - offset));
                if (count) std::memcpy(p, bytes.data() + offset, count);
                offset += count;
                return count;
            }, idle);
        check(ok && out.get_size() == bytes.size() &&
              (bytes.empty() || std::memcmp(out.get_ptr(), bytes.data(), bytes.size()) == 0));
    };
    out.set_size(17); // Empty success must not retain old caller bytes.
    memory("", 1024);
    memory("B", 1024);
    memory(std::string(1024, 'B'), 1024);
    memory(std::string(4097, 'B'), 7);

    const auto file = folder / "bounded-response.bin";
    std::array<char, 4096> block{};
    block.fill('B');
    {
        std::ofstream output(file, std::ios::binary);
        for (std::size_t i = 0; i < discogger_net::max_http_response_bytes / block.size(); ++i)
            output.write(block.data(), static_cast<std::streamsize>(block.size()));
        output.close();
        if (!output) throw std::runtime_error("Cannot create bounded response fixture");
    }
    const auto disk = [&](bool abort_at_probe = false) {
        std::ifstream input(file, std::ios::binary);
        if (!input) throw std::runtime_error("Cannot open bounded response fixture");
        bool probed = false;
        return discogger_net::read_bounded_http_stream(out,
            [&](void* p, std::size_t n) {
                if (n > discogger_net::max_http_response_bytes || out.get_size() > discogger_net::max_http_response_bytes)
                    throw std::runtime_error("HTTP buffer exceeds safety cap");
                input.read(static_cast<char*>(p), static_cast<std::streamsize>(n));
                if (input.bad()) throw io_failure{};
                if (n == 1) probed = true;
                return static_cast<std::size_t>(input.gcount());
            }, [&] { if (abort_at_probe && probed) throw cancelled{}; });
    };
    check(disk() && out.get_size() == discogger_net::max_http_response_bytes &&
          std::all_of(out.get_ptr(), out.get_ptr() + out.get_size(), [](unsigned char b) { return b == 'B'; }));
    bool cap_cancelled = false;
    try { disk(true); } catch (const cancelled&) { cap_cancelled = true; }
    check(cap_cancelled && out.get_size() == 0);
    {
        std::ofstream output(file, std::ios::binary | std::ios::app);
        output.put('X'); output.close();
        if (!output) throw std::runtime_error("Cannot extend bounded response fixture");
    }
    check(!disk() && out.get_size() == 0);

    unsigned reads = 0;
    bool caught = false;
    try {
        discogger_net::read_bounded_http_stream(out,
            [&](void*, std::size_t) -> std::size_t { ++reads; return 0; },
            [] { throw cancelled{}; });
    } catch (const cancelled&) { caught = true; }
    check(caught && reads == 0 && out.get_size() == 0);
    caught = false;
    try {
        discogger_net::read_bounded_http_stream(out,
            [&](void* p, std::size_t) -> std::size_t { ++reads; *static_cast<unsigned char*>(p) = 'B'; return 1; },
            [&] { if (reads) throw cancelled{}; });
    } catch (const cancelled&) { caught = true; }
    check(caught && reads == 1 && out.get_size() == 0);
    reads = 0; caught = false;
    try {
        discogger_net::read_bounded_http_stream(out,
            [&](void* p, std::size_t) -> std::size_t {
                if (reads++) throw io_failure{};
                *static_cast<unsigned char*>(p) = 'B'; return 1;
            }, idle);
    } catch (const io_failure&) { caught = true; }
    check(caught && reads == 2 && out.get_size() == 0);
    // Keep the injected invalid count a runtime value. A constexpr n+1 at
    // the one-byte probe makes MSVC diagnose an always-true template branch
    // under /W4 /WX instead of executing this negative case.
    volatile std::size_t excess = 1;
    check(!discogger_net::read_bounded_http_stream(out,
        [&](void*, std::size_t n) { return n + excess; }, idle) && out.get_size() == 0);
    bool eof = false; caught = false;
    try {
        discogger_net::read_bounded_http_stream(out,
            [&](void*, std::size_t) -> std::size_t { eof = true; return 0; },
            [&] { if (eof) throw cancelled{}; });
    } catch (const cancelled&) { caught = true; }
    check(caught && out.get_size() == 0);
    // Same public-boundary helper as the original Fetcher wrappers. Failures
    // after a body has been read (including decode and final abort) must not
    // expose those bytes or a previous response, and must preserve type/data.
    for (unsigned failure = 0; failure < 7; ++failure) {
        out.set_size(9);
        bool preserved = false;
        try {
            discogger_net::discard_failed_http_output([&] {
                if (failure) out.set_size(5);
                switch (failure) {
                case 0: case 1: throw cancelled{};
                case 2: throw io_failure{};
                case 3: throw http_failure{429};
                case 4: throw std::runtime_error("invalid synthetic gzip");
                case 5: throw std::bad_alloc{};
                default: throw 23;
                }
            }, [&] { out.set_size(0); });
        } catch (const cancelled&) { preserved = failure < 2; }
        catch (const io_failure&) { preserved = failure == 2; }
        catch (const http_failure& e) { preserved = failure == 3 && e.status == 429; }
        catch (const std::runtime_error& e) { preserved = failure == 4 && std::string(e.what()) == "invalid synthetic gzip"; }
        catch (const std::bad_alloc&) { preserved = failure == 5; }
        catch (int value) { preserved = failure == 6 && value == 23; }
        check(preserved && out.get_size() == 0);
    }
    discogger_net::discard_failed_http_output([&] { out.set_size(3); }, [&] { out.set_size(0); });
    check(out.get_size() == 3);
    discogger_net::discard_failed_http_output([&] { out.set_size(0); }, [&] { out.set_size(0); });
    check(out.get_size() == 0);
    discogger_net::discard_failed_http_output([&] { out.set_size(7); }, [&] { out.set_size(0); });
    check(out.get_size() == 7);
    return checks;
}
} // namespace discogger_http_qa
