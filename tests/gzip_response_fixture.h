#pragma once
#include <zlib.h>
#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

// Shared by the portable ORIGINAL-function build and the actual component's
// myUncompress call in both original Windows hosts. No HTTP or media writes.
template <typename Decode>
std::size_t run_gzip_response_fixture(Decode decode) {
    const std::string expected = "{\"discogger\":\"complete-response\"}";
    const std::vector<Bytef> gzip = {
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03,
        0xab, 0x56, 0x4a, 0xc9, 0x2c, 0x4e, 0xce, 0x4f, 0x4f, 0x4f,
        0x2d, 0x52, 0xb2, 0x52, 0x4a, 0xce, 0xcf, 0x2d, 0xc8, 0x49,
        0x2d, 0x49, 0xd5, 0x2d, 0x4a, 0x2d, 0x2e, 0xc8, 0xcf, 0x2b,
        0x4e, 0x55, 0xaa, 0x05, 0x00, 0x9d, 0x07, 0x8a, 0x77, 0x21,
        0x00, 0x00, 0x00
    };
    std::size_t checks = 0;
    auto valid = [&](const std::vector<Bytef>& source, std::size_t capacity) {
        std::vector<Bytef> out(capacity + 8, 0xa5);
        uLongf length = static_cast<uLongf>(capacity);
        if (decode(out.data(), &length, source.data(), static_cast<uLong>(source.size())) != Z_OK ||
            length != expected.size() ||
            !std::equal(expected.begin(), expected.end(), out.begin()) ||
            !std::all_of(out.begin() + capacity, out.end(), [](Bytef b) { return b == 0xa5; }))
            throw std::runtime_error("Original gzip decoder rejected or damaged a valid response");
        ++checks;
    };
    auto invalid = [&](const std::vector<Bytef>& source, std::size_t capacity, const char* name) {
        std::vector<Bytef> out(capacity + 8, 0xa5);
        uLongf length = static_cast<uLongf>(capacity);
        if (decode(out.data(), &length, source.data(), static_cast<uLong>(source.size())) == Z_OK)
            throw std::runtime_error(std::string("Original gzip decoder accepted ") + name);
        if (!std::all_of(out.begin() + capacity, out.end(), [](Bytef b) { return b == 0xa5; }))
            throw std::runtime_error("Original gzip decoder exceeded destination capacity");
        ++checks;
    };
    valid(gzip, expected.size());
    valid(gzip, expected.size() + 16);
    invalid({}, expected.size(), "empty input");
    invalid(gzip, expected.size() - 1, "undersized destination");
    invalid(std::vector<Bytef>(gzip.begin(), gzip.end() - 1), expected.size(), "truncated trailer");
    invalid(std::vector<Bytef>(gzip.begin(), gzip.end() - 8), expected.size(), "missing trailer");
    auto broken = gzip;
    broken[gzip.size() - 8] ^= 0x40;
    invalid(broken, expected.size(), "corrupt CRC");
    broken = gzip;
    broken.back() ^= 0x01;
    invalid(broken, expected.size(), "corrupt decoded size");
    broken = gzip;
    broken[2] = 0xff;
    invalid(broken, expected.size(), "unsupported compression method");
    broken = gzip;
    broken.push_back(0);
    invalid(broken, expected.size(), "trailing byte after complete gzip member");
    broken = gzip;
    // The fetchers allocate from the final four bytes. A suffix carrying the
    // same ISIZE bypassed their decoded-size equality guard in the old code.
    broken.insert(broken.end(), {'j', 'u', 'n', 'k'});
    broken.insert(broken.end(), gzip.end() - 4, gzip.end());
    invalid(broken, expected.size(), "trailing payload with plausible final ISIZE");
    broken = gzip;
    broken.insert(broken.end(), gzip.begin(), gzip.end());
    invalid(broken, expected.size(), "unconsumed second gzip member");
    return checks;
}
