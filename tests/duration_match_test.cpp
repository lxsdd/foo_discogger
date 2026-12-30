#include "../discogger_review_display.h"
#include "../discogger_duration_match.h"
#include "../discogger_match_policy.h"
#include "../discogger_number_match.h"
#include <string_view>
#include <cassert>
#include <cstddef>
#include <algorithm>
// A single mismatched mix cannot borrow unused tolerance from other tracks.
void per_track_duration_cases() {
    using namespace discogger_matching;
    const int maximum = (std::numeric_limits<int>::max)();
    const int minimum = (std::numeric_limits<int>::min)();
    assert(track_duration_admissible(120, 120));
    assert(track_duration_admissible(125, 120));
    assert(track_duration_admissible(115, 120));
    assert(track_duration_admissible(1, 6));
    assert(!track_duration_admissible(126, 120));
    assert(!track_duration_admissible(114, 120));
    assert(!track_duration_admissible(0, 0));
    assert(!track_duration_admissible(0, 1));
    assert(!track_duration_admissible(1, 0));
    assert(!track_duration_admissible(-1, 1));
    assert(!track_duration_admissible(1, -1));
    assert(!track_duration_admissible(minimum, maximum));
    assert(!track_duration_admissible(maximum, minimum));
    assert(track_duration_admissible(maximum, maximum - 5));
    assert(!track_duration_admissible(maximum, maximum - 6));
    std::size_t budget = 0, total = 0;
    assert(duration_budget(12, budget) && budget == 60);
    // Legacy aggregate alone admits this 59-second discrepancy.
    assert(add_duration_difference(59, budget, total));
    assert(!track_duration_admissible(239, 180));
    assert(!track_duration_admissible(180, 239));
    int length = 0;
    assert(combined_duration(0, 120, length) && track_duration_admissible(120, length));
    assert(rounded_duration(0.49, length) && !track_duration_admissible(length, 1));
    assert(rounded_duration(0.5, length) && track_duration_admissible(length, 1));
}

// Shared synthetic FB-SHARED-06B parser cases; no production dependency.
void numbering_parser_cases() {
    using namespace discogger_number_matching;
    struct number_case { const char* text; bool valid; int position; int total; };
    const number_case cases[] = {
        {"1", true, 1, 0}, // NUM-01
        {"2", true, 2, 0}, // NUM-02
        {"02", true, 2, 0}, // NUM-03
        {"2/12", true, 2, 12}, // NUM-04
        {" 2 ", true, 2, 0}, // NUM-05
        {"\t02 / 012\r\n", true, 2, 12}, // NUM-06
        {"256", true, 256, 0}, // NUM-07
        {"257", true, 257, 0}, // NUM-08
        {"2147483647", true, 2147483647, 0}, // NUM-09
        {"1/2147483647", true, 1, 2147483647}, // NUM-10
        {"2/1", false, 0, 0}, // NUM-11
        {"2junk", false, 0, 0}, // NUM-12
        {"0", false, 0, 0}, // NUM-13
        {"-1", false, 0, 0}, // NUM-14
        {"+2", false, 0, 0}, // NUM-15
        {"2147483648", false, 0, 0}, // NUM-16
        {"1/2147483648", false, 0, 0}, // NUM-17
        {"", false, 0, 0}, // NUM-18
        {" ", false, 0, 0}, // NUM-19
        {"2/", false, 0, 0}, // NUM-20
        {"2/0", false, 0, 0}, // NUM-21
        {"2/12/14", false, 0, 0}, // NUM-22
        {"2.0", false, 0, 0}, // NUM-23
        {"\xEF\xBC\x92", false, 0, 0}, // NUM-24
        {"1/ 2", true, 1, 2}, // NUM-25
        {"0002", true, 2, 0}, // NUM-26
    };
    for (const auto& test : cases) {
        int position = -17, total = -23;
        assert(parse_number(test.text, position, &total) == test.valid);
        assert(position == (test.valid ? test.position : -17));
        assert(total == (test.valid ? test.total : -23));
        int standalone = -31;
        const bool scalar = test.valid && test.total == 0;
        assert(parse_total(test.text, standalone) == scalar);
        assert(standalone == (scalar ? test.position : -31));
    }
}

void joint_assignment_cases() {
    using namespace discogger_matching;
    using result = joint_assignment_result;
    // Independent exhaustive enumeration of all 3x3 bipartite graphs,
    // including disconnected rows, Hall failures and alternating cycles.
    for (unsigned mask = 0; mask < 512; ++mask) {
        std::vector<std::vector<std::size_t>> edges(3);
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned j = 0; j < 3; ++j)
                if (mask & (1u << (i * 3 + j))) edges[i].push_back(j);
        std::vector<std::size_t> permutation{0, 1, 2}, winner;
        unsigned solutions = 0;
        do {
            bool valid = true;
            for (unsigned i = 0; i < 3; ++i)
                if (!(mask & (1u << (i * 3 + permutation[i])))) valid = false;
            if (valid) { ++solutions; winner = permutation; }
        } while (std::next_permutation(permutation.begin(), permutation.end()));
        std::vector<std::size_t> actual{99};
        const auto found = unique_complete_assignment(edges, actual);
        assert(found == (solutions == 0 ? result::none :
            solutions == 1 ? result::unique : result::ambiguous));
        assert(actual == (solutions == 1 ? winner : std::vector<std::size_t>{99}));
        // Reversed candidate ordering cannot affect the solution/ambiguity.
        for (auto& row : edges) std::reverse(row.begin(), row.end());
        actual = {99};
        assert(unique_complete_assignment(edges, actual) == found);
        assert(actual == (solutions == 1 ? winner : std::vector<std::size_t>{99}));
    }
    std::vector<std::size_t> output{99};
    for (unsigned discs : {2u, 3u}) {
        const unsigned n = 7 * discs;
        for (unsigned offset = 0; offset < n; ++offset) {
            std::vector<std::vector<std::size_t>> edges(n);
            std::vector<std::size_t> expected, actual;
            for (unsigned i = 0; i < n; ++i) {
                unsigned row = (5 * i + offset) % n;
                expected.push_back(row);
                for (unsigned j = 0; j < n; ++j)
                    if (j % 7 == row % 7 && j / 7 == row / 7) edges[i].push_back(j);
            }
            assert(unique_complete_assignment(edges, actual) == result::unique && actual == expected);
            edges[0].push_back(expected[7]);
            edges[7].push_back(expected[0]);
            assert(unique_complete_assignment(edges, actual) == result::ambiguous && actual == expected);
        }
    }
    assert(unique_complete_assignment({{1, 0}, {1}}, output) == result::unique);
    assert((output == std::vector<std::size_t>{0, 1}));
    assert(unique_complete_assignment({{0, 0}}, output) == result::unavailable);
    assert(unique_complete_assignment({{1}}, output) == result::unavailable);
    assert(unique_complete_assignment({}, output) == result::unavailable);
    for (std::size_t n : {255u, 256u, 257u, 512u, 1024u}) {
        std::vector<std::vector<std::size_t>> edges(n);
        std::vector<std::size_t> mapping{9999};
        for (std::size_t i = 0; i < n; ++i) edges[i] = {n-1-i};
        assert(review_fits(n/2, n-n/2));
        assert(!review_fits(n, 1025-n));
        assert(!review_fits(n, (std::numeric_limits<std::size_t>::max)()));
        assert(unique_complete_assignment(edges, mapping) == result::unique);
        for (std::size_t i=0; i<n; ++i) assert(mapping.at(i)==n-1-i);
        edges[0] = edges[1] = {0, 1};
        edges[n-1] = {n-1};
        edges[n-2] = {n-2};
        const auto previous = mapping;
        assert(unique_complete_assignment(edges, mapping) == result::ambiguous);
        assert(mapping == previous);
    }
    std::vector<std::vector<std::size_t>> linked(257);
    for (std::size_t i=0; i<257; ++i) linked[i]={i,(i+1)%257};
    assert(unique_complete_assignment(linked,output)==result::unavailable);
    linked.back()={256};
    linked[255]={255};
    assert(unique_complete_assignment(linked,output)==result::unique && output.size()==257);
    // A disconnected unresolved component must not erase known ambiguity
    // and send an order-dependent candidate into weaker duration fallback.
    std::vector<std::vector<std::size_t>> mixed(257);
    for (std::size_t i=4; i<mixed.size(); ++i) mixed[i]={i};
    mixed[0]={0,1}; mixed[1]={0,1}; mixed[2]={2}; mixed[3]={2};
    output={99};
    assert(unique_complete_assignment(mixed,output)==result::ambiguous);
    std::swap(mixed[0],mixed[2]); std::swap(mixed[1],mixed[3]);
    assert(unique_complete_assignment(mixed,output)==result::ambiguous);
    assert((output==std::vector<std::size_t>{99}));
    mixed[0].clear();
    assert(unique_complete_assignment(mixed,output)==result::ambiguous);
    std::reverse(mixed.begin(),mixed.end());
    assert(unique_complete_assignment(mixed,output)==result::ambiguous);
    assert((output==std::vector<std::size_t>{99}));
    std::vector<std::vector<std::size_t>> budget_mixed(259);
    budget_mixed[0]={0,1}; budget_mixed[1]={0,1};
    for (std::size_t i=2; i<budget_mixed.size(); ++i) budget_mixed[i]={i,2+(i-2+1)%257};
    assert(unique_complete_assignment(budget_mixed,output)==result::ambiguous);
    std::reverse(budget_mixed.begin(),budget_mixed.end());
    assert(unique_complete_assignment(budget_mixed,output)==result::ambiguous);
    assert((output==std::vector<std::size_t>{99}));
    output={0,1};
    std::vector<std::vector<std::size_t>> large(manual_review_limit + 1);
    assert(unique_complete_assignment(large, output) == result::unavailable);
    assert((output == std::vector<std::size_t>{0, 1}));
}

int main() {
    using discogger_ui::review_display_text;
    assert(review_display_text("a\nb")=="a\\x0Ab");
    assert(review_display_text("\xE2\x80\xAE")=="\\u202E");
    assert(review_display_text("\xFF")=="\\xFF");
    const auto mix=review_display_text((std::string(109,'x')+"\xC3\xA9"+std::string(200,'y')+" (Dub)").c_str());
    assert(mix.find(" [middle omitted] ")==109 && mix.substr(mix.size()-6)==" (Dub)");
    assert(review_display_text(std::string(4097,'x').c_str()).find("not fully inspected")!=std::string::npos);
    using discogger_match_policy::match_basis;
    using discogger_match_policy::basis_label;
    using discogger_match_policy::action;
    using discogger_match_policy::for_status;
    struct basis_case { match_basis basis; const char* label; };
    const basis_case bases[] = {
        {match_basis::none, "No recorded automatic evidence for this pair"},
        {match_basis::number, "Track/disc numbering"},
        {match_basis::number_duration, "Numbering and duration"},
        {match_basis::duration, "Unique duration assignment"},
        {match_basis::duration_title, "Duration tie resolved by exact title"},
        {match_basis::joint_title_duration, "Joint exact title and duration assignment"},
        {match_basis::joint_title_artist, "Joint title, explicit artist and duration assignment"},
        {match_basis::assumed_order, "Assumed list order (not a verified match)"},
        {static_cast<match_basis>(999), "No recorded automatic evidence for this pair"}
    };
    for (const auto& test : bases) assert(std::string_view(basis_label(test.basis)) == test.label);
    assert(for_status(0,0,2) == action::preserve);
    assert(for_status(2,0,2) == action::assume);
    assert(for_status(1,0,2) == action::disable);
    assert(for_status(-1,0,2) == action::disable);
    // Exhaustive display-group truth table, independent from admission policy.
    using discogger_match_policy::review_group;
    using discogger_match_policy::alternative_group;
    const review_group groups[] = {
        review_group::none, review_group::identity, review_group::identity, review_group::identity,
        review_group::duration, review_group::identity, review_group::identity, review_group::identity,
        review_group::version, review_group::identity, review_group::identity, review_group::identity,
        review_group::version, review_group::identity, review_group::identity, review_group::identity
    };
    for (unsigned flags = 0; flags < 16; ++flags) {
        assert(alternative_group((flags & 1u) != 0, (flags & 2u) != 0,
            (flags & 4u) != 0, (flags & 8u) != 0) == groups[flags]);
    }
    joint_assignment_cases();
    per_track_duration_cases();
    numbering_parser_cases();
    using discogger_number_matching::matches_position;
    assert(matches_position(0, 1, 2, 2, 1, 2));
    assert(matches_position(0, 2, 2, 3, 2, 3));
    assert(matches_position(0, 3, 2, 9, 2, 3));
    assert(matches_position(2, 2, 2, 3, 2, 3));
    assert(matches_position(2, 3, 2, 3, 2, 3));
    assert(!matches_position(0, 1, 2, 3, 2, 3));
    assert(!matches_position(1, 2, 2, 3, 2, 3));
    assert(!matches_position(2, 3, 2, 9, 2, 3));
    assert(!matches_position(-1, 1, 2, 2, 1, 2));
    assert(!matches_position(0, 0, 2, 2, 1, 2));
    using discogger_match_policy::review_reason;
    using discogger_match_policy::review_suffix;
    assert(std::string_view(review_suffix(review_reason::none)).empty());
    assert(std::string_view(review_suffix(review_reason::numbering)) == ", CHECK NUMBERS");
    assert(std::string_view(review_suffix(review_reason::version)) == ", MIX CONFLICT");
    assert(std::string_view(review_suffix(review_reason::release_id)) == ", CHECK RELEASE ID");
    assert(std::string_view(review_suffix(review_reason::edition)) == ", CHECK EDITION");
    assert(std::string_view(review_suffix(review_reason::duration)) == ", CHECK LENGTHS");
    assert(std::string_view(review_suffix(review_reason::insufficient)) == ", NO EVIDENCE");
    using namespace discogger_matching;
    const int max = (std::numeric_limits<int>::max)();
    const int min = (std::numeric_limits<int>::min)();
    const std::size_t size_max = (std::numeric_limits<std::size_t>::max)();
    int seconds = 99;
    struct text_case { const char* text; int seconds; };
    const text_case valid_text[] = {{nullptr, 0}, {"", 0}, {" \t\r\n", 0},
        {"0:00", 0}, {"2:03", 123}, {"1:2", 62}, {"2.03", 123},
        {"1:02:03", 3723}, {"1.02:03", 3723}, {" 2 : 03 ", 123},
        {"0002:03", 123}, {"35791394:07", max}, {"596523:14:07", max}};
    for (const auto& test : valid_text) {
        seconds = -99;
        assert(parsed_duration_seconds(test.text, seconds) && seconds == test.seconds);
    }
    const char* invalid_text[] = {"120", "2:", ":03", "2::03", "2:03:",
        "1:02:03:04", "2:60", "1:60:00", "-2:03", "+2:03", "2:-03",
        "2:03junk", "2x:03", "2:0 3", "2:03\xC2\xA0", "NaN:00", "Inf:00",
        "2147483648:00", "999999999999999999999999:00", "35791394:08", "596523:14:08"};
    for (const auto text : invalid_text) {
        seconds = 99;
        assert(!parsed_duration_seconds(text, seconds) && seconds == 99);
    }
    int aggregate = 120;
    assert(accumulate_duration(aggregate, 30) && aggregate == 150);
    assert(accumulate_duration(aggregate, 0) && aggregate == 150);
    assert(!accumulate_duration(aggregate, -1) && aggregate == -1);
    assert(!accumulate_duration(aggregate, 1) && aggregate == -1);
    aggregate = max;
    assert(!accumulate_duration(aggregate, 1) && aggregate == -1);
    assert(!accumulate_duration(aggregate, 0) && aggregate == -1);
    assert(rounded_duration(0, seconds) && seconds == 0);
    assert(rounded_duration(120.49, seconds) && seconds == 120);
    assert(rounded_duration(120.5, seconds) && seconds == 121);
    assert(rounded_duration(max, seconds) && seconds == max);
    const double invalid_lengths[] = {-1, -0.1, static_cast<double>(max) + 0.5,
        (std::numeric_limits<double>::max)(), std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()};
    for (const double value : invalid_lengths) {
        seconds = 99;
        assert(!rounded_duration(value, seconds) && seconds == 99);
    }
    assert(combined_duration(120, 30, seconds) && seconds == 150);
    assert(combined_duration(max, 0, seconds) && seconds == max);
    assert(combined_duration(0, 0, seconds) && seconds == 0);
    seconds = 99;
    assert(!combined_duration(max, 1, seconds) && seconds == 99);
    assert(!combined_duration(-1, 1, seconds) && seconds == 99);
    assert(!combined_duration(1, -1, seconds) && seconds == 99);
    assert(!combined_duration(min, max, seconds) && seconds == 99);
    assert(duration_difference(0, max, seconds) && seconds == max);
    assert(duration_difference(max, 0, seconds) && seconds == max);
    assert(duration_difference(120, 125, seconds) && seconds == 5);
    seconds = 99;
    assert(!duration_difference(min, 0, seconds) && seconds == 99);
    assert(!duration_difference(0, min, seconds) && seconds == 99);
    std::size_t budget = 99, total = 0;
    assert(duration_budget(2, budget) && budget == 10);
    assert(add_duration_difference(5, budget, total) && total == 5);
    assert(add_duration_difference(5, budget, total) && total == 10);
    assert(!add_duration_difference(1, budget, total) && total == 10);
    assert(duration_budget(size_max / 5, budget) && budget == (size_max / 5) * 5);
    budget = 99;
    assert(!duration_budget(size_max / 5 + 1, budget) && budget == 99);
    total = 0;
    assert(add_duration_difference(size_max, size_max, total) && total == size_max);
    assert(!add_duration_difference(1, size_max, total) && total == size_max);
    assert(!add_duration_difference(0, size_max - 1, total) && total == size_max);
    using discogger_matching::unique_nearest_unclaimed;
    const std::size_t none = static_cast<std::size_t>(-1);
    assert(unique_nearest_unclaimed({}, {}) == none);
    assert(unique_nearest_unclaimed({2, 1}, {false}) == none);
    assert(unique_nearest_unclaimed({2, -1}, {false, false}) == none);
    assert(unique_nearest_unclaimed({2, 2}, {false, false}) == none);
    assert(unique_nearest_unclaimed({0, 1}, {false, false}) == 0);
    assert(unique_nearest_unclaimed({1, 0, 2}, {false, false, false}) == 1);
    assert(unique_nearest_unclaimed({0, 1}, {true, false}) == none);
    assert(unique_nearest_unclaimed({1, 1}, {true, false}) == none);
    assert(unique_nearest_unclaimed({5, 0, 1}, {true, false, false}) == 1);
    assert(unique_nearest_unclaimed({0, 1}, {true, true}) == none);
    assert(unique_nearest_unclaimed({0}, {false}) == 0);
    assert(unique_nearest_unclaimed({max}, {false}) == 0);
    assert(unique_nearest_unclaimed({max, max}, {false, false}) == none);
    using discogger_matching::numbered_nearest;
    assert(numbered_nearest({0, 0}, {false, false}, 1) == 1);
    assert(numbered_nearest({2, 2}, {false, true}, 0) == 0);
    assert(numbered_nearest({5, 5}, {true, false}, 1) == 1);
    assert(numbered_nearest({0, 1}, {true, false}, 1) == none);
    assert(numbered_nearest({0, 1}, {false, false}, 1) == none);
    assert(numbered_nearest({2, 2}, {false, true}, 1) == none);
    assert(numbered_nearest({0, -1}, {false, false}, 0) == none);
    assert(numbered_nearest({-1, 0}, {false, false}, 0) == none);
    assert(numbered_nearest({0}, {}, 0) == none);
    assert(numbered_nearest({}, {}, 0) == none);
    assert(numbered_nearest({0}, {false}, none) == none);
    assert(numbered_nearest({max, max}, {false, false}, 1) == 1);
    return 0;
}
