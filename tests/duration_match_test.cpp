#include "../discogger_duration_match.h"
#include "../discogger_match_policy.h"
#include "../discogger_number_match.h"
#include <string_view>
#include <cassert>
#include <cstddef>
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

int main() {
    per_track_duration_cases();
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
