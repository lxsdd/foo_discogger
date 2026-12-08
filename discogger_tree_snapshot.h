#pragma once
#include <cstddef>
#include <limits>
#include <map>
#include <utility>
#include <set>
#include <vector>

// Read-only tree label accounting; a cached release may be absent or partial.
namespace discogger_tree {
// Release-tree rows may outlive a cache rebuild. Index and row-type
// validation is independent of the foobar GUI and tested on both architectures.
enum class row_kind { master, subrelease, standalone, invalid };
inline bool valid_row_indices(row_kind kind, std::size_t master_index,
                              std::size_t release_index, std::size_t master_count,
                              std::size_t subrelease_count, std::size_t release_count) noexcept {
    switch (kind) {
    case row_kind::master: return master_index < master_count;
    case row_kind::subrelease:
        return master_index < master_count && release_index < subrelease_count;
    case row_kind::standalone: return release_index < release_count;
    default: return false;
    }
}

template <typename ReleasePtr>
std::pair<std::size_t, std::size_t> count_cached_tracks(const ReleasePtr& release) {
    if (!release) return {0, 0};
    std::size_t disc_count = 0, track_count = 0;
    for (std::size_t i = 0; i < release->discs.get_count(); ++i) {
        const auto& disc = release->discs[i];
        if (!disc) continue;
        const auto tracks = static_cast<std::size_t>(disc->tracks.size());
        if (tracks > (std::numeric_limits<std::size_t>::max)() - track_count)
            return {0, 0};
        ++disc_count;
        track_count += tracks;
    }
    return {disc_count, track_count};
}
// A cache entry can outlive an interrupted release-tree rebuild and contain
// no display columns. Never dereference begin() on an empty cached row.
// On a cache miss/invalid row, preserve caller outputs for safe regeneration.
template<typename Cache, typename Text, typename Row>
bool copy_cached_display_row(const Cache* cache, int key, Text& text, Row& row) {
    if (!cache) return false;
    const auto it = cache->find(key);
    if (it == cache->end() || it->second.first.col_data_list.empty()) return false;
    text = it->second.first.col_data_list.begin()->second;
    row = it->second.first;
    return true;
}
// Ordered, deduplicated filter keys. Planning never changes live cache flags.
class filter_row_plan {
public:
    bool contains(int key) const { return seen_.count(key) != 0; }
    const std::vector<int>& keys() const noexcept { return keys_; }

    template<typename Cache>
    bool append(const Cache& cache, int key) {
        const auto found = cache.find(key);
        if (found == cache.end() || found->second.first.col_data_list.empty())
            return false;
        if (contains(key)) return true;
        // A failed allocation aborts the entire uncommitted plan.
        keys_.push_back(key);
        seen_.insert(key);
        return true;
    }
private:
    std::set<int> seen_;
    std::vector<int> keys_;
};
// Portable preparation for replacing a master's positional child-cache rows.
// This does NOT detach native TreeView items or publish the canonical graph.
// Caller must finish native child detachment and verify the original master,
// request, filter and tree generation on the UI thread before calling commit.
// Coordinates is the existing mounted_param type (no second key encoding).
template<typename Mapped, typename Coordinates>
class child_cache_replacement {
public:
    using cache_type = std::map<int, Mapped>;

    child_cache_replacement(const cache_type& live, std::size_t master_index,
                            std::size_t expected_count, int generation)
        : live_(&live), master_index_(master_index), count_(expected_count),
          generation_(generation) {
        const Coordinates root(master_index_, ~std::size_t(0), true, false);
        // Child positions are contiguous; a reserved or unrepresentable
        // coordinate anywhere in the range makes the whole plan invalid.
        const Coordinates last(master_index_, count_ ? count_ - 1 : 0, true, true);
        // A contiguous range cannot cross the legacy absent-field sentinel.
        valid_ = root.is_master() && (!count_ || last.is_release());
        for (std::size_t i = 0; valid_ && i < count_; ++i)
            valid_ = Coordinates(master_index_, i, true, true).is_release();
        if (valid_) prior_ = snapshot(live);
    }

    child_cache_replacement(const child_cache_replacement&) = delete;
    child_cache_replacement& operator=(const child_cache_replacement&) = delete;
    child_cache_replacement(child_cache_replacement&&) = delete;
    child_cache_replacement& operator=(child_cache_replacement&&) = delete;

    // expected_id comes from the authoritative staged release, not its row.
    bool append(int expected_id, Mapped row) {
        if (!valid_ || consumed_ || staged_.size() >= count_ ||
            expected_id <= 0 || row.first.id != expected_id ||
            row.first.col_data_list.empty()) return invalidate();
        const Coordinates c(master_index_, staged_.size(), true, true);
        if (!c.is_release()) return invalidate();
        const auto raw = c.lparam();
        if (raw > static_cast<unsigned long long>((std::numeric_limits<int>::max)()))
            return invalidate();
        const int key = static_cast<int>(raw);
        if (!belongs(key) || ids_.count(expected_id) || staged_.count(key))
            return invalidate();
        try {
            ids_.insert(expected_id);
            staged_.emplace(key, std::move(row));
        } catch (...) {
            valid_ = false;
            throw;
        }
        return true;
    }

    bool ready() const noexcept {
        return valid_ && !consumed_ && staged_.size() == count_;
    }

    // Check before destructive native detachment, then again at commit.
    // All copies/allocations for the old scope were made during preparation.
    bool can_detach(const cache_type& live, int generation) const {
        return ready() && &live == live_ && generation == generation_ &&
            matches_live(live);
    }

    // Visible rows retain map iterators. Never erase an entry still held by
    // that vector. Native HWND rows are outside this portable contract.
    // All allocations and validation precede the erase/node-transfer phase.
    template<typename Visible>
    bool commit_detached(cache_type& live, const Visible& visible, int generation) {
        if (!can_detach(live, generation)) return false;
        for (const auto& entry : visible)
            if (belongs(entry.first->first)) return false;
        // Default std::map comparator/allocator; transfer preallocated nodes.
        // Unrelated nodes and their retained iterators are not invalidated.
        for (const auto& old : prior_) live.erase(old.first);
        live.merge(staged_);
        consumed_ = true;
        return true;
    }

private:
    bool invalidate() noexcept { valid_ = false; return false; }
    bool belongs(int key) const {
        const Coordinates c(key);
        return c.is_release() && c.master_ndx == master_index_;
    }
    using old_scope = std::vector<std::pair<int, Mapped>>;
    auto scope_begin(const cache_type& live) const {
        // mounted_param orders packed keys by master then child position.
        const auto first = Coordinates(master_index_, 0, true, true).lparam();
        return live.lower_bound(static_cast<int>(first));
    }
    old_scope snapshot(const cache_type& live) const {
        old_scope result;
        for (auto it = scope_begin(live); it != live.end(); ++it) {
            const Coordinates c(it->first);
            if (c.master_ndx != master_index_) break;
            if (c.is_release()) result.emplace_back(it->first, it->second);
        }
        return result;
    }
    // Do not allocate a second snapshot after native detachment. Check every
    // previous key, provider ID, display column and versioned flag value.
    bool matches_live(const cache_type& live) const {
        auto expected = prior_.cbegin();
        for (auto it = scope_begin(live); it != live.end(); ++it) {
            const Coordinates c(it->first);
            if (c.master_ndx != master_index_) break;
            if (!c.is_release()) continue;
            if (expected == prior_.cend() || expected->first != it->first)
                return false;
            const auto& old = expected->second;
            const auto& now = it->second;
            if (old.first.id != now.first.id ||
                old.first.col_data_list != now.first.col_data_list ||
                old.second.ver != now.second.ver || old.second.flag != now.second.flag)
                return false;
            ++expected;
        }
        return expected == prior_.cend();
    }
    const cache_type* live_;
    std::size_t master_index_, count_;
    int generation_;
    bool valid_ = false, consumed_ = false;
    old_scope prior_;
    std::set<int> ids_;
    cache_type staged_;
};
} // namespace discogger_tree
