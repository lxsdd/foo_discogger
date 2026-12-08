#pragma once
#include <cstddef>
#include <vector>

namespace discogger_matching {
// order[new_position] is the old visible position. Validate the entire
// permutation before publishing anything; the backing row objects stay put.
template<class Row>
bool reorder_visible_rows(std::vector<Row>& rows, const std::size_t* order,
                          std::size_t count) {
    if (count != rows.size() || (count && !order)) return false;
    if (!count) return true;
    std::vector<bool> seen(count, false);
    bool changed = false;
    for (std::size_t i = 0; i < count; ++i) {
        const auto old = order[i];
        if (old >= count || seen[old]) return false;
        seen[old] = true;
        changed = changed || old != i;
    }
    if (!changed) return true;
    std::vector<Row> staged;
    staged.reserve(count);
    for (std::size_t i = 0; i < count; ++i) staged.push_back(rows[order[i]]);
    rows.swap(staged);
    return true;
}
} // namespace discogger_matching
