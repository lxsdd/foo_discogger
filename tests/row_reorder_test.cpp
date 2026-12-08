#include "../discogger_row_reorder.h"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <numeric>
#include <stdexcept>

struct row {
    int id;
    static int remaining;
    explicit row(int i) : id(i) {}
    row(const row& other) : id(other.id) {
        if (remaining == 0) throw std::runtime_error("copy failed");
        if (remaining > 0) --remaining;
    }
};
int row::remaining = -1;
int main() {
    using discogger_matching::reorder_visible_rows;
    unsigned checks = 0;
    const auto check = [&](bool ok) { assert(ok); ++checks; };
    for (std::size_t n = 0; n <= 6; ++n) {
        std::vector<std::size_t> order(n), original(n);
        std::iota(order.begin(), order.end(), 0);
        original = order;
        do {
            auto values = original;
            check(reorder_visible_rows(values, order.data(), n) && values == order);
        } while (std::next_permutation(order.begin(), order.end()));
    }
    std::vector<int> values{10, 20, 30};
    const auto before = values;
    const std::size_t valid[]{2, 0, 1}, duplicate[]{0, 0, 2}, outside[]{0, 1, 3}, invalid[]{0, 1, std::size_t(-1)};
    check(!reorder_visible_rows(values, nullptr, 3) && values == before);
    check(!reorder_visible_rows(values, valid, 2) && values == before);
    check(!reorder_visible_rows(values, valid, 4) && values == before);
    check(!reorder_visible_rows(values, duplicate, 3) && values == before);
    check(!reorder_visible_rows(values, outside, 3) && values == before);
    check(!reorder_visible_rows(values, invalid, 3) && values == before);
    check(reorder_visible_rows(values, valid, 3) && values == std::vector<int>({30, 10, 20}));
    std::vector<int> empty;
    check(reorder_visible_rows(empty, nullptr, 0));
    check(!reorder_visible_rows(empty, valid, 3));
    std::vector<row> throwing;
    throwing.reserve(3);
    for (int i = 0; i < 3; ++i) throwing.emplace_back(i);
    row::remaining = 1;
    bool caught = false;
    try { reorder_visible_rows(throwing, valid, 3); } catch (const std::runtime_error&) { caught = true; }
    check(caught && throwing[0].id == 0 && throwing[1].id == 1 && throwing[2].id == 2);
    row::remaining = 0;
    const std::size_t identity[]{0, 1, 2};
    check(reorder_visible_rows(throwing, identity, 3));
    std::cout << "ROW_REORDER_PASS checks=" << checks << '\n';
}
