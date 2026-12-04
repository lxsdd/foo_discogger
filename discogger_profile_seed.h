#pragma once
// First-run database installation must never replace a user's existing profile.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif

namespace discogger_profile_seed {
namespace fs = std::filesystem;
enum class result { existing, installed, failed };

// A startup sanity check, not a full integrity check or a migration of user DBs.
inline bool sqlite_header(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(path, ec)) || ec) return false;
    const auto size = fs::file_size(path, ec);
    if (ec || size < 100) return false;
    std::ifstream in(path, std::ios::binary);
    std::array<char, 16> actual{};
    constexpr std::array<char, 16> expected{'S','Q','L','i','t','e',' ','f','o','r','m','a','t',' ','3','\0'};
    return static_cast<bool>(in.read(actual.data(), static_cast<std::streamsize>(actual.size()))) && actual == expected;
}

inline bool missing(const fs::path& path) {
    std::error_code ec;
    const auto status = fs::symlink_status(path, ec);
    return status.type() == fs::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory);
}

// Reserve our own staging directory. Never delete or overwrite another caller's
// temporary directory; its existence is not evidence that it is ours.
inline fs::path reserve_stage(const fs::path& parent) {
    static std::atomic<std::uint64_t> seq{0};
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned attempt = 0; attempt < 16; ++attempt) {
        const auto candidate = parent / (".discogger-db-pending-" + std::to_string(tick) + "-" + std::to_string(seq.fetch_add(1)));
        std::error_code ec;
        if (fs::create_directory(candidate, ec)) return candidate;
        if (ec && ec != std::errc::file_exists) return {};
    }
    return {};
}
struct stage_cleanup {
    fs::path path;
    ~stage_cleanup() noexcept {
        try { std::error_code ec; fs::remove_all(path, ec); } catch (...) {}
    }
};

inline bool same_bytes(const fs::path& source, const fs::path& staged) {
    std::ifstream a(source, std::ios::binary), b(staged, std::ios::binary);
    if (!a || !b) return false;
    std::array<char, 4096> left{}, right{};
    for (;;) {
        a.read(left.data(), static_cast<std::streamsize>(left.size()));
        b.read(right.data(), static_cast<std::streamsize>(right.size()));
        const auto count = a.gcount();
        if (a.bad() || b.bad() || count != b.gcount() || count < 0 ||
            count > static_cast<std::streamsize>(left.size())) return false;
        // gcount() is a streamsize, which can be wider than ptrdiff_t on x86.
        // Only convert after checking the count against the fixed buffer size.
        if (std::memcmp(left.data(), right.data(), static_cast<std::size_t>(count)) != 0) return false;
        if (a.eof() || b.eof()) return a.eof() && b.eof();
        if (!a || !b) return false;
    }
}

inline bool publish_new(const fs::path& staged, const fs::path& destination) {
#ifdef _WIN32
    // No MOVEFILE_REPLACE_EXISTING and no cross-volume copy fallback.
    return MoveFileExW(staged.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
#else
    // POSIX rename would replace an existing destination; a hard link won't.
    std::error_code ec;
    fs::create_hard_link(staged, destination, ec);
    return !ec;
#endif
}

template<class Copier>
result ensure(const fs::path& source, const fs::path& destination, Copier&& copier) {
    try {
        if (!missing(destination)) return sqlite_header(destination) ? result::existing : result::failed;
        if (!sqlite_header(source)) return result::failed;
        const auto parent = destination.parent_path();
        if (parent.empty()) return result::failed;
        std::error_code ec;
        fs::create_directories(parent, ec);
        if (ec || !fs::is_directory(parent, ec) || ec) return result::failed;
        const auto stage = reserve_stage(parent);
        if (stage.empty()) return result::failed;
        stage_cleanup cleanup{stage};
        const auto staged = stage / "seed.db";
        if (!copier(source, staged) || !sqlite_header(staged)) return result::failed;
        const auto source_size = fs::file_size(source, ec);
        if (ec) return result::failed;
        const auto staged_size = fs::file_size(staged, ec);
        if (ec || source_size != staged_size || !same_bytes(source, staged)) return result::failed;
        if (publish_new(staged, destination)) return result::installed;
        // Another valid initialization may have won the race. Never replace it.
        return sqlite_header(destination) ? result::existing : result::failed;
    } catch (...) {
        return result::failed;
    }
}

inline result ensure(const fs::path& source, const fs::path& destination) {
    return ensure(source, destination, [](const fs::path& from, const fs::path& to) {
        return fs::copy_file(from, to, fs::copy_options::none);
    });
}
} // namespace discogger_profile_seed
