#include "../discogger_artist_search_pages.h"
#include <cassert>
#include <string>

int main() {
    using namespace discogger_search;
    std::vector<artist_search_hit> hits;
    std::unordered_set<std::string> seen;
    assert(stage_artist_search_hit(hits, seen, "38012673", "Estiva"));
    assert(stage_artist_search_hit(hits, seen, "37332711", "Kyau & Albert × Maywave"));
    assert(stage_artist_search_hit(hits, seen, "36397609", "Matt Fax"));
    assert(stage_artist_search_hit(hits, seen, "36819730", "Matt Fax"));
    assert(stage_artist_search_hit(hits, seen, "35534398", "Quivver"));
    assert(hits.size() == 5 && seen.size() == 5);
    assert(hits[1].title == "Kyau & Albert × Maywave");
    assert(!stage_artist_search_hit(hits, seen, "38012673", "duplicate"));
    assert(!stage_artist_search_hit(hits, seen, "00038012673", "padded duplicate"));
    assert(hits[0].id == "38012673");
    assert(stage_artist_search_hit(hits, seen, "000000007", "Padded first occurrence"));
    assert(hits.back().id == "7" && seen.count("7") == 1);
    assert(!stage_artist_search_hit(hits, seen, "7", "un-padded duplicate"));
    for (auto id : {"", "0", "-1", "+1", "123abc", "2147483648",
                    "999999999999999999999999"})
        assert(!stage_artist_search_hit(hits, seen, id, "invalid"));
    assert(!stage_artist_search_hit(hits, seen, "123", ""));
    assert(hits.size() == 6 && seen.size() == 6);
    // Strict exact identity is distinct from Discogs numbered aliases.
    assert(rank_artist_search_hit("Matt Fax", "Matt Fax", "MATT FAX", "MATT FAX") == 0);
    assert(rank_artist_search_hit("Matt Fax (2)", "Matt Fax",
                                  "Matt Fax (3)", "Matt Fax") == 1);
    assert(rank_artist_search_hit("Artist", "Artist", "Artist (2)", "Artist") == 1);
    // Latin/UTF-8 folding helps discovery but never marks an exact artist.
    assert(rank_artist_search_hit("Café", "Café", "Cafe", "Cafe") == 2);
    assert(rank_artist_search_hit("Música", "Música", "Musica", "Musica") == 2);
    assert(rank_artist_search_hit("Kyau – Albert", "Kyau – Albert",
                                  "Kyau - Albert", "Kyau - Albert") == 2);
    assert(rank_artist_search_hit("Kyau & Albert", "Kyau & Albert",
                                  "Kyau & Albert × Maywave",
                                  "Kyau & Albert × Maywave") == 3);
    assert(rank_artist_search_hit("Matt", "Matt",
                                  "The Matt Fax Experience",
                                  "The Matt Fax Experience") == 3);
    assert(rank_artist_search_hit("Matt", "Matt", "Matthew", "Matthew") == 4);
    assert(rank_artist_search_hit("Matt Fax", "Matt Fax",
                                  "Matt Faxology", "Matt Faxology") == 4);
    assert(rank_artist_search_hit("", "", "Some Artist", "Some Artist") == 4);
    assert(rank_artist_search_hit("DJ", "DJ", "DJ Shadow", "DJ Shadow") == 4);
    // A duplicate numeric identity on a later page can improve its
    // search-only title from a numbered alias to an exact match.
    std::vector<artist_search_hit> ranked_hits;
    std::unordered_set<std::string> ranked_seen;
    assert(!stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Artist (3)", "Artist", "00038012673", "Artist (2)", "Artist"));
    assert(ranked_hits.size() == 1 && ranked_hits[0].rank == 1);
    assert(stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Artist (3)", "Artist", "38012673", "ARTIST (3)", "ARTIST"));
    assert(ranked_hits.size() == 1 && ranked_seen.size() == 1);
    assert(ranked_hits[0].id == "38012673" &&
           ranked_hits[0].title == "ARTIST (3)" && ranked_hits[0].rank == 0);
    assert(stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Artist (3)", "Artist", "00038012673", "Artist (4)", "Artist"));
    assert(ranked_hits[0].title == "ARTIST (3)"); // never downgrade
    assert(!stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Artist (3)", "Artist", "0", "Artist (3)", "Artist"));
    assert(!stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Artist (3)", "Artist", "37332711", "   ", "   "));
    assert(ranked_hits.size() == 1 && ranked_seen.size() == 1);
    assert(!stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Café", "Café", "37332711", "Cafe", "Cafe"));
    assert(ranked_hits.back().rank == 2); // folded Unicode is review-only
    assert(!stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Matt Fax", "Matt Fax", "36397609", "Matthew", "Matthew"));
    assert(ranked_hits.back().rank == 4);
    assert(stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Matt Fax", "Matt Fax", "36397609", "Matt Fax", "Matt Fax"));
    assert(ranked_hits.back().rank == 0 && ranked_hits.size() == 3);
    assert(!stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Quivver", "Quivver", "36819730", "Other", "Other"));
    assert(stage_ranked_artist_search_hit(ranked_hits, ranked_seen,
        "Quivver", "Quivver", "35534398", "Quivver", "Quivver"));
    assert(ranked_hits.size() == 5);
    assert(continue_artist_search(1, 8, false));
    assert(continue_artist_search(4, 8, false));
    assert(!continue_artist_search(5, 8, false));
    assert(!continue_artist_search(1, 8, true));
    assert(!continue_artist_search(1, 1, false));
    assert(!continue_artist_search(0, 2, false));
    assert(!continue_artist_search(6, 8, false));
    for (std::size_t i = hits.size(); i < max_artist_search_hits; ++i)
        assert(stage_artist_search_hit(hits, seen, std::to_string(i + 100), "artist"));
    assert(hits.size() == max_artist_search_hits);
    assert(!stage_artist_search_hit(hits, seen, "99999", "over cap"));
    assert(seen.size() == max_artist_search_hits);
    assert(stage_ranked_artist_search_hit(hits, seen, "Estiva", "Estiva",
        "00038012673", "Estiva", "Estiva"));
    assert(hits[0].rank == 0 && hits[0].title == "Estiva");
    assert(!stage_ranked_artist_search_hit(hits, seen, "New", "New",
        "900000", "New", "New"));
    assert(hits.size() == max_artist_search_hits);
    // One prepared query for the entire worst-case five-page scan. The
    // independent expected rank and row order do not use the ranking helper.
    const auto prepared = prepare_artist_search_query("  Café  ", "Café");
    assert(prepared.exact == "café" && prepared.base == "café" && prepared.folded == "cafe");
    std::vector<artist_search_hit> scan;
    std::unordered_set<std::string> scan_seen;
    const char* const scan_titles[] = {"Café", "Café (2)", "Cafe", "The Cafe Experience", "Cafeteria"};
    const char* const scan_stripped[] = {"Café", "Café", "Cafe", "The Cafe Experience", "Cafeteria"};
    for (std::size_t i = 0; i < max_artist_search_hits; ++i) {
        const auto rank = i % artist_search_rank_count;
        assert(stage_ranked_artist_search_hit(scan, scan_seen, prepared,
            std::to_string(i + 1), scan_titles[rank], scan_stripped[rank]) == (rank == 0));
        assert(scan.back().rank == rank);
    }
    assert(scan.size() == max_artist_search_hits && scan_seen.size() == scan.size());
    const std::size_t per_rank = max_artist_search_hits / artist_search_rank_count;
    std::size_t visited = 0;
    const auto check_order = [&](const artist_search_hit& hit) {
        const std::size_t rank = visited / per_rank;
        const std::size_t original = (visited % per_rank) * artist_search_rank_count + rank;
        assert(&hit == &scan[original]); // original row, not a bucket copy
        assert(hit.rank == rank && hit.id == std::to_string(original + 1));
        ++visited;
    };
    assert(visit_ranked_artist_search_hits(scan, scan.size(), check_order));
    assert(visited == scan.size());
    visited = 0;
    assert(visit_ranked_artist_search_hits(scan, 137, check_order));
    assert(visited == 137); // exact rows followed by the first 37 aliases
    visited = 0;
    assert(visit_ranked_artist_search_hits(scan, 0, check_order));
    assert(visited == 0);
    // Invalid trailing rank must fail before even a capped first callback.
    scan.back().rank = artist_search_rank_count;
    assert(!visit_ranked_artist_search_hits(scan, 1, check_order));
    assert(visited == 0);
    scan.back().rank = artist_search_rank_count - 1;
    assert(visit_ranked_artist_search_hits(scan, 1, check_order));
    assert(visited == 1);
    // An abort/exception during visitation propagates; nothing is published.
    bool visit_failed = false;
    try {
        visit_ranked_artist_search_hits(scan, scan.size(), [](const artist_search_hit&) {
            throw 42;
        });
    } catch (int error) { visit_failed = error == 42; }
    assert(visit_failed);
    assert(scan.size() == max_artist_search_hits && scan.front().id == "1");

}
