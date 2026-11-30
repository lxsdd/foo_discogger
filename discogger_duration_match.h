#pragma once
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

// Automatic duration matching is safe only with a uniquely closest,
// unclaimed Discogs track. Claimed tracks with an equal/better score make
// the greedy mapping ambiguous, so the caller must request manual matching.
namespace discogger_matching {
inline bool rounded_duration(double value, int& seconds) noexcept {
    // /fp:fast and -ffast-math may optimize isfinite() away. Inspect the
    // binary64 exponent as integer data before performing any FP arithmetic.
    static_assert(sizeof(double) == sizeof(std::uint64_t) &&
        std::numeric_limits<double>::is_iec559, "duration matching requires IEEE binary64");
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint64_t exponent = 0x7ff0000000000000ULL;
    if ((bits & exponent) == exponent || value < 0) return false;
    const double rounded = std::round(value);
    if (rounded > (std::numeric_limits<int>::max)()) return false;
    seconds = static_cast<int>(rounded);
    return true;
}

inline bool combined_duration(int main, int hidden, int& seconds) noexcept {
    if (main < 0 || hidden < 0 || hidden > (std::numeric_limits<int>::max)() - main)
        return false;
    seconds = main + hidden;
    return true;
}

inline bool duration_difference(int left, int right, int& difference) noexcept {
    if (left < 0 || right < 0) return false;
    difference = left >= right ? left - right : right - left;
    return true;
}

inline bool duration_budget(std::size_t count, std::size_t& budget) noexcept {
    if (count > (std::numeric_limits<std::size_t>::max)() / 5) return false;
    budget = count * 5;
    return true;
}

inline bool add_duration_difference(std::size_t difference, std::size_t budget,
                                    std::size_t& total) noexcept {
    if (total > budget || difference > budget - total) return false;
    total += difference;
    return true;
}

inline std::size_t unique_nearest_unclaimed(
    const std::vector<int>& deltas, const std::vector<bool>& claimed) noexcept {
    const std::size_t none = static_cast<std::size_t>(-1);
    if (deltas.empty() || deltas.size() != claimed.size()) return none;
    int best = (std::numeric_limits<int>::max)(); // Windows SDK defines max as macro
    std::size_t winner = none;
    bool ambiguous = false;
    for (std::size_t i = 0; i < deltas.size(); ++i) {
        if (deltas[i] < 0) return none;
        if (claimed[i]) continue;
        if (winner == none || deltas[i] < best) {
            best = deltas[i];
            winner = i;
            ambiguous = false;
        } else if (deltas[i] == best) {
            ambiguous = true;
        }
    }
    if (winner == none || ambiguous) return none;
    for (std::size_t i = 0; i < deltas.size(); ++i)
        if (claimed[i] && deltas[i] <= best) return none;
    return winner;
}
} // namespace discogger_matching
