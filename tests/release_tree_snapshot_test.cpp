#include "../discogger_tree_snapshot.h"
#include <cassert>
#include <cstddef>
#include <limits>
#include <memory>
#include <map>
#include <string>
#include <vector>
struct fake_tracks { std::size_t count = 0; std::size_t size() const { return count; } };
struct fake_disc { fake_tracks tracks; };
struct fake_release {
    struct disc_list {
        std::vector<std::shared_ptr<fake_disc>> items;
        std::size_t get_count() const { return items.size(); }
        const std::shared_ptr<fake_disc>& operator[](std::size_t i) const { return items[i]; }
    } discs;
};
int main() {
    // A missing, null or half-populated cache row must not dereference
    // an empty column map or reuse a stale display/selection.
    struct cached_row {
        int id = -1;
        std::map<int, std::string> col_data_list;
    };
    using cache_map = std::map<int, std::pair<cached_row, int>>;
    cache_map cache;
    cache.emplace(10, std::make_pair(cached_row{}, 0));
    cache.emplace(11, std::make_pair(
        cached_row{73, {{0, "Release 73"}, {1, "Additional"}}}, 0));
    std::string display = "previous display";
    cached_row selected{91, {{0, "previous row"}}};
    using discogger_tree::copy_cached_display_row;
    assert(!copy_cached_display_row(static_cast<const cache_map*>(nullptr), 11, display, selected));
    assert(!copy_cached_display_row(&cache, 99, display, selected));
    assert(!copy_cached_display_row(&cache, 10, display, selected));
    assert(display == "previous display" && selected.id == 91);
    assert(selected.col_data_list.at(0) == "previous row");
    assert(copy_cached_display_row(&cache, 11, display, selected));
    assert(display == "Release 73" && selected.id == 73);
    assert(selected.col_data_list.size() == 2);
    // The filter plan uses packed row keys, not raw master indices.
    const int master_key = (1 << 16) | 9999;
    const int child_key = (1 << 16) | 2;
    const int unrelated_key = 1;
    cache.emplace(master_key, std::make_pair(cached_row{42, {{0, "Master"}}}, 7));
    cache.emplace(child_key, std::make_pair(cached_row{43, {{0, "Edition"}}}, 8));
    cache.emplace(unrelated_key, std::make_pair(cached_row{44, {{0, "Unrelated"}}}, 9));
    discogger_tree::filter_row_plan plan;
    assert(plan.append(cache, master_key));
    assert(plan.append(cache, child_key));
    assert(plan.append(cache, master_key));
    assert((plan.keys() == std::vector<int>{master_key, child_key}));
    assert(plan.contains(master_key) && !plan.contains(unrelated_key));
    assert(!plan.append(cache, 10)); // incomplete
    assert(!plan.append(cache, 99)); // missing
    assert((plan.keys() == std::vector<int>{master_key, child_key}));
    assert(cache.at(master_key).second == 7 && cache.at(child_key).second == 8);
    assert(cache.at(unrelated_key).second == 9);
    using discogger_tree::row_kind;
    using discogger_tree::valid_row_indices;
    assert(valid_row_indices(row_kind::master, 0, 9999, 1, 0, 0));
    assert(!valid_row_indices(row_kind::master, 1, 0, 1, 0, 0));
    assert(valid_row_indices(row_kind::subrelease, 0, 1, 1, 2, 0));
    assert(!valid_row_indices(row_kind::subrelease, 0, 2, 1, 2, 0));
    assert(!valid_row_indices(row_kind::subrelease, 1, 0, 1, 2, 0));
    assert(valid_row_indices(row_kind::standalone, 9999, 0, 0, 0, 1));
    assert(!valid_row_indices(row_kind::standalone, 0, 1, 0, 0, 1));
    assert(!valid_row_indices(row_kind::invalid, 0, 0, 1, 1, 1));
    assert(!valid_row_indices(row_kind::master,
        (std::numeric_limits<std::size_t>::max)(), 0, 1, 0, 0));
    std::shared_ptr<fake_release> missing;
    assert((discogger_tree::count_cached_tracks(missing) == std::pair<std::size_t, std::size_t>{0, 0}));
    auto release = std::make_shared<fake_release>();
    assert((discogger_tree::count_cached_tracks(release) == std::pair<std::size_t, std::size_t>{0, 0}));
    release->discs.items.push_back(std::make_shared<fake_disc>(fake_disc{{3}}));
    release->discs.items.push_back(nullptr);
    release->discs.items.push_back(std::make_shared<fake_disc>(fake_disc{{2}}));
    assert((discogger_tree::count_cached_tracks(release) == std::pair<std::size_t, std::size_t>{2, 5}));
    release->discs.items[0]->tracks.count = (std::numeric_limits<std::size_t>::max)();
    assert((discogger_tree::count_cached_tracks(release) == std::pair<std::size_t, std::size_t>{0, 0}));
}
