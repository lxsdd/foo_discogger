#pragma once
#include <cstddef>
#include <set>
#include <vector>

namespace discogger_tree {
// Enumerate only the canonical child array. Old cache tails and unrelated
// rows cannot become native children; missing/mismatched rows fail closed.
// Output changes only after the entire identity/filter plan is validated.
template<class Coordinates, class Cache, class IdAt, class IsVisible>
bool plan_authoritative_children(const Cache& cache, std::size_t master_index,
        std::size_t count, IdAt id_at, IsVisible is_visible, std::vector<int>& out) {
    const Coordinates root(master_index,~std::size_t(0),true,false);
    if (!root.is_master()) return false;
    if (count && !Coordinates(master_index,count-1,true,true).is_release()) return false;
    // The packed-coordinate sentinel cannot be crossed in a contiguous list.
    for (std::size_t i=0;i<count;++i)
        if (!Coordinates(master_index,i,true,true).is_release()) return false;
    std::vector<int> keys;
    keys.reserve(count);
    std::set<int> ids;
    for (std::size_t i=0;i<count;++i) {
        const int key=static_cast<int>(Coordinates(master_index,i,true,true).lparam());
        const int id=id_at(i);
        const auto row=cache.find(key);
        if (id<=0 || !ids.insert(id).second || row==cache.end() ||
            row->second.first.id!=id || row->second.first.col_data_list.empty()) return false;
        if (is_visible(key,row->second)) keys.push_back(key);
    }
    out.swap(keys);
    return true;
}

enum class insert_status { rejected, interrupted, complete };
struct insert_result { insert_status status; std::size_t confirmed; };
// Incomplete native insertion is not rolled back by pretending that a failed
// Win32 call is side-effect-free. A retry admits only an exact existing prefix
// of the same prepared, authoritative child keys. No cache/graph writes here.
template<class Coordinates, class Native, class Current, class Insert>
insert_result ensure_version_children(Native& native,
        typename Native::handle_type owner, std::size_t master_index,
        const std::vector<int>& expected, Current current, Insert insert) {
    using Handle=typename Native::handle_type;
    const auto rejected=insert_result{insert_status::rejected,0};
    const Coordinates parent(master_index,~std::size_t(0),true,false);
    if (!owner || !parent.is_master() || !current()) return rejected;
    const int root_key=static_cast<int>(parent.lparam());
    std::set<int> unique;
    std::size_t last=0;
    bool first=true;
    for (int key:expected) {
        const Coordinates c(key);
        if (!c.is_release() || c.master_ndx!=master_index ||
            !unique.insert(key).second || (!first && c.release_ndx<=last)) return rejected;
        last=c.release_ndx;first=false;
    }
    const auto owner_live=[&] {
        int key=-1;
        return current() && native.key(owner,key) && current() && key==root_key &&
            !native.parent(owner) && current();
    };
    // Verify every existing child, not merely its count. The loop bound
    // rejects cycles, wrong order, extra items and foreign descendants.
    Handle tail{};
    const auto read_prefix=[&](std::size_t& prefix) {
        prefix=0;
        tail=Handle{};
        if (!owner_live()) return false;
        auto h=native.child(owner);
        if (!current()) return false;
        while(h) {
            int key=-1;
            if (prefix>=expected.size() || !native.key(h,key) || !current() ||
                key!=expected[prefix] || native.parent(h)!=owner || !current() ||
                native.child(h) || !current()) return false;
            ++prefix;
            tail=h;
            h=native.sibling(h);
            if (!current()) return false;
        }
        return owner_live();
    };
    std::size_t prefix=0;
    if (!read_prefix(prefix)) return rejected;
    const auto admitted=prefix;
    auto total=native.count();
    if (!current()) return rejected;
    for (std::size_t i=admitted;i<expected.size();++i) {
        if (!owner_live() || native.count()!=total || !current())
            return {insert_status::interrupted,prefix};
        if (tail) {
            int tail_key=-1;
            if (!native.key(tail,tail_key) || !current() || tail_key!=expected[i-1] ||
                native.parent(tail)!=owner || !current() || native.sibling(tail) || !current())
                return {insert_status::interrupted,prefix};
        } else if (native.child(owner) || !current()) return {insert_status::interrupted,prefix};
        const Handle h=insert(owner,expected[i]);
        if (!h || !current()) return {insert_status::interrupted,prefix};
        int key=-1;
        if (!native.key(h,key) || !current() || key!=expected[i] ||
            native.parent(h)!=owner || !current() || native.child(h) || !current())
            return {insert_status::interrupted,prefix};
        // If a callback appended another item, the next operation must not
        // insert a duplicate or append after an unexpected sibling.
        if (native.sibling(h) || !current() ||
            (tail?native.sibling(tail):native.child(owner))!=h || !current() ||
            native.count()!=total+1 || !current()) return {insert_status::interrupted,prefix};
        tail=h;
        ++total;
        ++prefix;
    }
    std::size_t final_count=0;
    if (!read_prefix(final_count) || final_count!=expected.size())
        return {insert_status::interrupted,prefix};
    return {insert_status::complete,final_count};
}
} // namespace discogger_tree
