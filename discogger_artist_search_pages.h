#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#include "discogger_release_id.h"
#include "discogger_search_fallback.h"

// Bounded, review-only artist discovery. The network layer validates each
// page's complete pagination and item count before staging any row.
// This helper never approves an identity or writes media metadata.
namespace discogger_search {
inline constexpr std::size_t max_artist_search_pages = 5;
inline constexpr std::size_t max_artist_search_hits = max_artist_search_pages * 100;

inline constexpr std::size_t artist_search_rank_count = 5;
struct artist_search_hit {
    std::string id;
    std::string title;
    std::size_t rank = artist_search_rank_count - 1;
};

inline bool stage_artist_search_hit(std::vector<artist_search_hit>& hits,
                                    std::unordered_set<std::string>& seen,
                                    std::string_view id, std::string_view title) {
    const std::string canonical_id = canonical_release_id(id);
    if (canonical_id.empty() || title.empty() ||
        hits.size() >= max_artist_search_hits) return false;
    const auto inserted = seen.emplace(canonical_id);
    if (!inserted.second) return false;
    try {
        hits.push_back({canonical_id, std::string(title)});
    } catch (...) {
        seen.erase(inserted.first);
        throw;
    }
    return true;
}

// Only byte-exact (ASCII case-insensitive) names enter the native exact
// bucket. Stripped Discogs aliases, folded Latin accents and whole-word
// partials remain review-only: Artist (2) is not Artist (3).
struct artist_search_query {
    std::string exact;
    std::string base;
    std::string folded;
};

// Prepare once for the complete bounded provider scan, including later pages.
inline artist_search_query prepare_artist_search_query(
    std::string_view query, std::string_view stripped_query) {
    return {ascii_lower(trim_copy(query)), ascii_lower(trim_copy(stripped_query)),
            fold_title_words(query)};
}

inline std::size_t rank_artist_search_hit(
    const artist_search_query& prepared,
    std::string_view title, std::string_view stripped_title) {
    const auto exact_title = ascii_lower(trim_copy(title));
    if (!prepared.exact.empty() && exact_title == prepared.exact) return 0;

    const auto base_title = ascii_lower(trim_copy(stripped_title));
    if (!prepared.base.empty() && base_title == prepared.base) return 1;

    const auto& folded_query = prepared.folded;
    const auto folded_title = fold_title_words(title);
    if (folded_query.size() < 3) return 4;
    if (folded_title == folded_query) return 2;

    // A substring within a different artist word (Matt vs Matthew) is
    // not a matching artist. Only whole-word spans rank as partial hints.
    auto at = folded_title.find(folded_query);
    while (at != std::string::npos) {
        const auto end = at + folded_query.size();
        if ((at == 0 || folded_title[at - 1] == ' ') &&
            (end == folded_title.size() || folded_title[end] == ' '))
            return 3;
        at = folded_title.find(folded_query, at + 1);
    }
    return 4;
}

inline std::size_t rank_artist_search_hit(
    std::string_view query, std::string_view stripped_query,
    std::string_view title, std::string_view stripped_title) {
    return rank_artist_search_hit(prepare_artist_search_query(query, stripped_query),
                                  title, stripped_title);
}

// Duplicate provider IDs can carry better titles on later pages. Keep the
// first position, improve only the staged rank/title, never cached Artists.
inline bool stage_ranked_artist_search_hit(
    std::vector<artist_search_hit>& hits,
    std::unordered_set<std::string>& seen,
    const artist_search_query& prepared,
    std::string_view id, std::string_view title,
    std::string_view stripped_title) {
    const std::string canonical_id = canonical_release_id(id);
    if (canonical_id.empty() || trim_copy(title).empty()) return false;
    const std::size_t rank = rank_artist_search_hit(
        prepared, title, stripped_title);
    if (seen.find(canonical_id) != seen.end()) {
        for (auto& existing : hits) {
            if (existing.id != canonical_id) continue;
            if (rank < existing.rank) {
                existing.title = std::string(title);
                existing.rank = rank;
            }
            return existing.rank == 0;
        }
        return false;
    }
    if (!stage_artist_search_hit(hits, seen, id, title)) return false;
    hits.back().rank = rank;
    return rank == 0;
}

inline bool stage_ranked_artist_search_hit(
    std::vector<artist_search_hit>& hits,
    std::unordered_set<std::string>& seen,
    std::string_view query, std::string_view stripped_query,
    std::string_view id, std::string_view title,
    std::string_view stripped_title) {
    return stage_ranked_artist_search_hit(hits, seen,
        prepare_artist_search_query(query, stripped_query), id, title, stripped_title);
}

// Only five ranks and at most 500 hits: scan the immutable staged rows in
// rank order instead of allocating and copying a second set of buckets.
// Validate every rank before visiting even a single row. The display cap
// and provider order within a rank are identical to the former bucket walk.
template <typename Visit>
inline bool visit_ranked_artist_search_hits(
    const std::vector<artist_search_hit>& hits, std::size_t limit, Visit&& visit) {
    for (const auto& hit : hits)
        if (hit.rank >= artist_search_rank_count) return false;
    if (!limit) return true;
    std::size_t emitted = 0;
    for (std::size_t rank = 0; rank < artist_search_rank_count; ++rank) {
        for (const auto& hit : hits) {
            if (hit.rank != rank) continue;
            visit(hit);
            if (++emitted == limit) return true;
        }
    }
    return true;
}

inline bool continue_artist_search(std::size_t page, std::size_t pages,
                                   bool exact_name_found) noexcept {
    return page > 0 && page < pages &&
           page < max_artist_search_pages && !exact_name_found;
}
} // namespace discogger_search
