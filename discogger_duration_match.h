#pragma once
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
#include <utility>

// Automatic duration matching is safe only with a uniquely closest,
// unclaimed Discogs track. Claimed tracks with an equal/better score make
// the greedy mapping ambiguous, so the caller must request manual matching.
namespace discogger_matching {
inline bool duration_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

// Discogs duration text is minutes:seconds or hours:minutes:seconds.
// Retain the legacy dot separator, but never accept a numeric prefix, a
// signed field, an out-of-range clock field or overflowing arithmetic.
// Missing text is zero; malformed present text is a separate failure.
inline bool parsed_duration_seconds(const char* text, int& seconds) noexcept {
    if (!text) { seconds = 0; return true; }
    const char* p = text;
    while (duration_space(*p)) ++p;
    if (!*p) { seconds = 0; return true; }
    int total = 0;
    unsigned fields = 0;
    for (;;) {
        while (duration_space(*p)) ++p;
        if (*p < '0' || *p > '9') return false;
        int field = 0;
        do {
            const int digit = *p++ - '0';
            if (field > ((std::numeric_limits<int>::max)() - digit) / 10) return false;
            field = field * 10 + digit;
        } while (*p >= '0' && *p <= '9');
        if (fields && field > 59) return false;
        if (total > ((std::numeric_limits<int>::max)() - field) / 60) return false;
        total = total * 60 + field;
        ++fields;
        while (duration_space(*p)) ++p;
        if (!*p) break;
        if ((*p != ':' && *p != '.') || fields == 3) return false;
        ++p;
    }
    if (fields < 2) return false;
    seconds = total;
    return true;
}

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

// Once one merged member is invalid, a later valid member cannot recover
// that aggregate. -1 is internal unknown/invalid evidence, never a duration.
inline bool accumulate_duration(int& total, int part) noexcept {
    int combined = 0;
    if (!combined_duration(total, part, combined)) { total = -1; return false; }
    total = combined;
    return true;
}

inline bool duration_difference(int left, int right, int& difference) noexcept {
    if (left < 0 || right < 0) return false;
    difference = left >= right ? left - right : right - left;
    return true;
}

// Zero means missing evidence, not a zero-second match. Do not let an
// otherwise good album absorb a different mix's individual duration error.
// Retain the existing five-second tolerance as a per-track maximum.
inline bool track_duration_admissible(int file_length, int release_length) noexcept {
    int difference = 0;
    return file_length > 0 && release_length > 0 &&
        duration_difference(file_length, release_length, difference) && difference <= 5;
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

// A uniquely numbered row may break a duration tie, but it
// cannot overrule a strictly closer track, even if that track is claimed.
inline std::size_t numbered_nearest(const std::vector<int>& deltas,
    const std::vector<bool>& claimed, std::size_t target) noexcept {
    const std::size_t none = static_cast<std::size_t>(-1);
    if (deltas.size() != claimed.size() || target >= deltas.size() || claimed[target])
        return none;
    const int score = deltas[target];
    for (const int delta : deltas)
        if (delta < 0 || delta < score) return none;
    return target;
}
// A complete bipartite assignment is authoritative only if it is unique.
// Find a perfect matching using bounded iterative augmenting paths, then
// reject any alternating cycle (which would supply another perfect matching).
// No score optimization, recursion, partial output or first-hit authority.
inline constexpr std::size_t joint_assignment_limit = 256;
// Explicit, read-only inspection is linear and retains only a few display rows.
// Keep its budget independent of the joint assignment solver.
inline constexpr std::size_t manual_review_limit = 1024;
inline constexpr bool review_fits(std::size_t used, std::size_t extra) noexcept {
    return used <= manual_review_limit && extra <= manual_review_limit - used;
}
enum class joint_assignment_result { unavailable, none, ambiguous, unique };
inline joint_assignment_result solve_assignment_group(
    const std::vector<std::vector<std::size_t>>& edges,
    std::vector<std::size_t>& output) {
    const std::size_t n = edges.size(), missing = static_cast<std::size_t>(-1);
    if (!n || n > joint_assignment_limit) return joint_assignment_result::unavailable;
    for (const auto& row : edges) {
        if (row.empty()) return joint_assignment_result::none;
        std::vector<bool> seen(n, false);
        for (auto col : row) {
            if (col >= n || seen[col]) return joint_assignment_result::unavailable;
            seen[col] = true;
        }
    }
    std::vector<std::size_t> owner(n, missing), assignment(n, missing);
    for (std::size_t start = 0; start < n; ++start) {
        std::vector<std::size_t> parent(n, missing), queue{start};
        std::vector<bool> reached(n, false);
        reached[start] = true;
        std::size_t free_col = missing;
        for (std::size_t q = 0; q < queue.size() && free_col == missing; ++q) {
            const auto row = queue[q];
            for (auto col : edges[row]) {
                if (parent[col] != missing) continue;
                parent[col] = row;
                if (owner[col] == missing) { free_col = col; break; }
                if (!reached[owner[col]]) {
                    reached[owner[col]] = true;
                    queue.push_back(owner[col]);
                }
            }
        }
        if (free_col == missing) return joint_assignment_result::none;
        while (free_col != missing) {
            const auto row = parent[free_col];
            const auto previous = assignment[row];
            owner[free_col] = row;
            assignment[row] = free_col;
            free_col = previous;
        }
    }
    // Every nonmatching edge row->col induces row->owner[col].
    // The matching is unique precisely when this directed graph is acyclic.
    std::vector<std::size_t> indegree(n, 0), queue;
    for (std::size_t row = 0; row < n; ++row)
        for (auto col : edges[row])
            if (col != assignment[row]) ++indegree[owner[col]];
    for (std::size_t row = 0; row < n; ++row)
        if (!indegree[row]) queue.push_back(row);
    for (std::size_t q = 0; q < queue.size(); ++q) {
        const auto row = queue[q];
        for (auto col : edges[row])
            if (col != assignment[row] && --indegree[owner[col]] == 0)
                queue.push_back(owner[col]);
    }
    if (queue.size() != n) return joint_assignment_result::ambiguous;
    output = std::move(assignment);
    return joint_assignment_result::unique;
}
// A release can be large while each group of competing tracks is small.
// Files that share any candidate must stay together, even across disc boundaries.
// Do not publish a partial mapping if a later group fails.
inline joint_assignment_result unique_complete_assignment(
    const std::vector<std::vector<std::size_t>>& edges,
    std::vector<std::size_t>& output) {
    const auto n = edges.size();
    if (n <= joint_assignment_limit) return solve_assignment_group(edges, output);
    if (n > manual_review_limit) return joint_assignment_result::unavailable;
    std::vector<std::size_t> parent(n), first(n,n), local(n,n), staged(n,n);
    for (std::size_t i=0; i<n; ++i) parent[i]=i;
    const auto root = [&](std::size_t i) {
        while (parent[i]!=i) {
            parent[i]=parent[parent[i]];
            i=parent[i];
        }
        return i;
    };
    for (std::size_t i=0; i<n; ++i) {
        // An empty row is an incompatible singleton. Still inspect other groups for ambiguity.
        if (edges[i].size()>joint_assignment_limit) return joint_assignment_result::unavailable;
        for (auto col : edges[i]) {
            if (col>=n) return joint_assignment_result::unavailable;
            if (first[col]==n) first[col]=i;
            else parent[root(i)]=root(first[col]);
        }
    }
    std::vector<std::vector<std::size_t>> groups(n);
    for (std::size_t i=0; i<n; ++i) groups[root(i)].push_back(i);
    bool saw_incompatible = false, saw_unavailable = false, saw_ambiguous = false;
    for (const auto& rows : groups) {
        if (rows.empty()) continue;
        if (rows.size()>joint_assignment_limit) { saw_unavailable = true; continue; }
        std::vector<std::size_t> columns, mapped;
        std::vector<std::vector<std::size_t>> block(rows.size());
        for (std::size_t r=0; r<rows.size(); ++r) {
            for (auto col : edges[rows[r]]) {
                if (local[col]==n) {
                    local[col]=columns.size();
                    columns.push_back(col);
                }
                block[r].push_back(local[col]);
            }
        }
        if (columns.size()!=rows.size()) { saw_incompatible = true; continue; }
        const auto result=solve_assignment_group(block,mapped);
        if (result==joint_assignment_result::ambiguous) { saw_ambiguous = true; continue; }
        if (result==joint_assignment_result::none) { saw_incompatible = true; continue; }
        if (result==joint_assignment_result::unavailable) { saw_unavailable = true; continue; }
        for (std::size_t r=0; r<rows.size(); ++r) staged[rows[r]]=columns[mapped[r]];
    }
    // A proven ambiguous component is a review veto, even if a separate
    // component is incomplete or exceeds the supported solver budget.
    // The caller falls back to weaker matching on none/unavailable, but
    // rejects ambiguous. Never make that decision depend on row ordering.
    // This does not claim that the *whole* graph has multiple perfect maps.
    if (saw_ambiguous) return joint_assignment_result::ambiguous;
    if (saw_incompatible) return joint_assignment_result::none;
    if (saw_unavailable) return joint_assignment_result::unavailable;
    output.swap(staged);
    return joint_assignment_result::unique;
}

} // namespace discogger_matching
