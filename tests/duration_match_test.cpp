#include "../discogger_duration_match.h"
#include <cassert>
#include <cstddef>
int main() {
    using namespace discogger_matching;
    const int max = (std::numeric_limits<int>::max)();
    const int min = (std::numeric_limits<int>::min)();
    const std::size_t size_max = (std::numeric_limits<std::size_t>::max)();
    int seconds = 99;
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
    return 0;
}
