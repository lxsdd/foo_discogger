#pragma once
#include <cstddef>
#include <limits>

// Missing DISCNUMBER and multiple numbering conventions can identify more
// than one release track. Never silently choose the first matching track.
namespace discogger_number_matching {
// Accept a positive decimal position, optionally followed by a positive total
// (the conventional TRACKNUMBER "1/12"). Consume the entire value; a numeric
// prefix, overflow or inconsistent total is not evidence for a track match.
inline bool parse_number(const char* text, int& number, int* total_out = nullptr) noexcept {
    if (!text) return false;
    const auto space = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    };
    const char* p = text;
    const auto positive = [&p](int& value) {
        int parsed = 0;
        const char* start = p;
        while (*p >= '0' && *p <= '9') {
            const int digit = *p++ - '0';
            if (parsed > ((std::numeric_limits<int>::max)() - digit) / 10) return false;
            parsed = parsed * 10 + digit;
        }
        if (p == start || parsed == 0) return false;
        value = parsed;
        return true;
    };
    while (space(*p)) ++p;
    int position = 0;
    int declared_total = 0;
    if (!positive(position)) return false;
    while (space(*p)) ++p;
    if (*p == '/') {
        ++p;
        while (space(*p)) ++p;
        if (!positive(declared_total) || position > declared_total) return false;
        while (space(*p)) ++p;
    }
    if (*p != '\0') return false;
    number = position; // A rejected value must leave the caller's output intact.
    if (total_out) *total_out = declared_total;
    return true;
}

// Standalone counters are scalar totals, not another position/total pair.
inline bool parse_total(const char* text, int& total) noexcept {
    int value = 0, denominator = 0;
    if (!parse_number(text, value, &denominator) || denominator != 0) return false;
    total = value;
    return true;
}

inline bool track_total_matches(int total, std::size_t release_tracks,
                                std::size_t disc_tracks) noexcept {
    // Both whole-release and per-disc track counters occur in file metadata.
    return total > 0 && (static_cast<std::size_t>(total) == release_tracks ||
                         static_cast<std::size_t>(total) == disc_tracks);
}

inline bool disc_total_matches(int total, std::size_t release_discs) noexcept {
    return total > 0 && static_cast<std::size_t>(total) == release_discs;
}

// Shared by number discovery and final verification of the chosen target.
inline bool matches_position(int requested_disc, int requested_track,
    int release_disc, int release_track, int release_disc_track,
    std::size_t absolute_track_number) noexcept {
    if (requested_disc < 0 || requested_track <= 0) return false;
    const bool disc_matches = requested_disc == 0 || requested_disc == release_disc;
    const bool local_match = disc_matches &&
        (requested_track == release_track || requested_track == release_disc_track);
    const bool absolute_match = requested_disc == 0 &&
        static_cast<std::size_t>(requested_track) == absolute_track_number;
    return local_match || absolute_match;
}

class unique_number_match {
public:
    void consider(int requested_disc, int requested_track,
        int release_disc, int release_track, int release_disc_track,
        std::size_t absolute_track_number,
        std::size_t disc_index, std::size_t track_index) noexcept {
        if (matches_position(requested_disc, requested_track, release_disc,
                             release_track, release_disc_track, absolute_track_number)) {
            if (++matches_ == 1) {
                disc_index_ = disc_index;
                track_index_ = track_index;
            }
        }
    }
    bool unique() const noexcept { return matches_ == 1; }
    bool ambiguous() const noexcept { return matches_ > 1; }
    std::size_t disc_index() const noexcept { return disc_index_; }
    std::size_t track_index() const noexcept { return track_index_; }
private:
    std::size_t matches_ = 0;
    std::size_t disc_index_ = 0;
    std::size_t track_index_ = 0;
};
} // namespace discogger_number_matching
