#pragma once
#include <cstddef>
#include <utility>
#include <set>
#include <string>
#include <string_view>
#include "discogger_release_id.h"

// An advanced Discogs search can parse several pages, try optional providers,
// and load native foobar previews before it has a complete result. Never
// mutate caller-visible exact/other buckets until all stages have succeeded
// and the caller has checked cancellation. No network, cache or tag writes.
namespace discogger_search {
inline constexpr std::string_view review_only_group_name =
    "Broader Discogs suggestions (review required)";
inline bool is_review_only_group(std::string_view id, std::string_view name) noexcept {
    return id == "0" && name == review_only_group_name;
}
class review_only_identity_filter {
    std::set<std::string> original_releases_, original_masters_;
    std::set<std::string> emitted_releases_, emitted_masters_;
public:
    void remember_original(bool master, std::string_view id) {
        const auto key = canonical_release_id(id);
        if (!key.empty()) (master ? original_masters_ : original_releases_).insert(key);
    }
    bool is_original(bool master, std::string_view id) const {
        const auto key = canonical_release_id(id);
        const auto& original = master ? original_masters_ : original_releases_;
        return !key.empty() && original.find(key) != original.end();
    }
    bool allow_suggestion(bool master, std::string_view id) {
        const auto key = canonical_release_id(id);
        if (key.empty()) return false;
        const auto& original = master ? original_masters_ : original_releases_;
        auto& emitted = master ? emitted_masters_ : emitted_releases_;
        return original.find(key) == original.end() && emitted.insert(key).second;
    }
};
// Original master identity and every already visible concrete edition are
// reserved independently; the main-release ID can exist without a pointer.
template <typename MasterPtr>
void remember_original_master(review_only_identity_filter& origin, const MasterPtr& master) {
    if (!master) return;
    origin.remember_original(true, master->id.c_str());
    origin.remember_original(false, master->main_release_id.c_str());
    if (master->main_release)
        origin.remember_original(false, master->main_release->id.c_str());
    for (const auto& child : master->sub_releases)
        if (child) origin.remember_original(false, child->id.c_str());
}

// A duplicate master is not a duplicate edition. Only children actually
// returned by search, with a matching concrete master link, may enter the
// separate review bucket. Never mutate the original or emit a master as a
// release, and never manufacture a candidate from preview main_release.
template <typename MasterPtr, typename Emit>
void collect_review_only_editions(review_only_identity_filter& origin,
        const MasterPtr& master, Emit&& emit) {
    if (!master || !origin.is_original(true, master->id.c_str())) return;
    for (const auto& child : master->sub_releases) {
        if (child &&
            same_positive_discogs_id(master->id.c_str(), child->master_id.c_str()) &&
            origin.allow_suggestion(false, child->id.c_str()))
            emit(child);
    }
}
// A single search owns both preview lanes across original and fallback
// discovery. Reserve a typed canonical ID before invoking the loader;
// neither a failure nor a duplicate can replenish the budget.
struct preview_load_counts {
    std::size_t attempted = 0, completed = 0, failed = 0, skipped = 0;
};
class preview_load_budget {
    struct lane {
        std::size_t limit;
        preview_load_counts counts{};
        std::set<std::string> seen{};
    };
    lane master_, release_;
    lane& select(bool master) noexcept { return master ? master_ : release_; }
public:
    preview_load_budget(std::size_t masters, std::size_t releases)
        : master_{masters}, release_{releases} {}
    const preview_load_counts& counts(bool master) const noexcept {
        return (master ? master_ : release_).counts;
    }
    void skip(bool master) noexcept { ++select(master).counts.skipped; }
    template <typename Loader>
    bool try_load(bool master, std::string_view id, Loader&& loader) {
        auto& current = select(master);
        auto key = canonical_release_id(id);
        if (key.empty() || current.counts.attempted >= current.limit ||
            !current.seen.insert(std::move(key)).second) {
            ++current.counts.skipped;
            return false;
        }
        ++current.counts.attempted;
        try {
            std::forward<Loader>(loader)();
            ++current.counts.completed;
        } catch (...) {
            ++current.counts.failed;
            throw;
        }
        return true;
    }
};
// Request-specific optional discovery status, distinct from legacy
// preview/statistics counters. Preserve the existing limit field and
// type name for callers. Failure is independent of a provider result cap.
struct optional_search_limit {
    std::size_t reported_total = 0;
    bool discovery_failed = false;
    int http_status = 0; // classified HTTP response only, never raw error text
    std::size_t memory_reads = 0, disk_reads = 0, network_reads = 0;
    // Set before preview filtering. A single visible row alone is insufficient.
    bool sole_original_release = false;
    bool permits_preselection() const noexcept {
        return sole_original_release && !reported_total && !discovery_failed && !http_status;
    }
    bool reached() const noexcept { return reported_total != 0; }
};
template <typename Array>
struct staged_search_result_pair {
    Array exact{};
    Array other{};

    void publish(Array& visible_exact, Array& visible_other) {
        visible_exact = std::move(exact);
        visible_other = std::move(other);
    }
};
} // namespace discogger_search
