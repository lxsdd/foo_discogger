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
    bool allow_suggestion(bool master, std::string_view id) {
        const auto key = canonical_release_id(id);
        if (key.empty()) return false;
        const auto& original = master ? original_masters_ : original_releases_;
        auto& emitted = master ? emitted_masters_ : emitted_releases_;
        return original.find(key) == original.end() && emitted.insert(key).second;
    }
};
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
// Separate provider result limits from legacy preview/statistics counts.
// A zero value means no optional result-limit refusal was observed, not
// that every optional provider phase necessarily succeeded.
struct optional_search_limit {
    std::size_t reported_total = 0;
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
