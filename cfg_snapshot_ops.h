#pragma once
// Detached snapshots for modern foobar2000 cfg_objList.
// Preserve historical GUIDs, ordering, and untouched IDs; persist only changed data.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <utility>
namespace discogger_cfg {
// Reject negative/no-selection and out-of-range tab indices before array access.
constexpr bool valid_tab(std::int64_t index, std::size_t count) noexcept {
    return index >= 0 && static_cast<std::uint64_t>(index) < count;
}
// A recognized recent layout is a set of stable IDs, not a row count or order.
template<class Entries> bool contains_id(const Entries& entries, int id) {
    return std::any_of(entries.begin(), entries.end(), [id](const auto& entry) { return entry.id == id; });
}
template<class Entries> bool unique_ids(const Entries& entries) {
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        if (std::any_of(std::next(it), entries.end(), [&](const auto& other) { return other.id == it->id; })) return false;
    }
    return true;
}
// Validate the full shape before inserting any defaults. Preserve existing order
// and values; only explicitly permitted missing IDs may be appended.
template<class Entries>
bool complete_layout(Entries& entries, const Entries& defaults, std::initializer_list<int> optional) {
    if (!unique_ids(entries) || !unique_ids(defaults)) return false;
    for (const auto& entry : entries) {
        if (!contains_id(defaults, entry.id)) return false;
    }
    for (const auto& entry : defaults) {
        if (!contains_id(entries, entry.id) && std::find(optional.begin(), optional.end(), entry.id) == optional.end()) return false;
    }
    if (entries.size() == defaults.size()) return true;
    auto completed = entries;
    for (const auto& entry : defaults) {
        if (!contains_id(entries, entry.id)) completed.push_back(entry);
    }
    entries = std::move(completed);
    return true;
}
template<class List> void truncate(List& list, std::size_t count) {
    auto entries = list.get();
    if (entries.size() <= count) return;
    entries.resize(count);
    list.set(std::move(entries));
}
template<class List> bool remove_by_id(List& list, int id) {
    auto entries = list.get();
    const auto it = std::find_if(entries.begin(), entries.end(), [id](const auto& v) { return v.id == id; });
    if (it == entries.end()) return false;
    entries.erase(it);
    list.set(std::move(entries));
    return true;
}
template<class List, class Value> bool take_by_id(List& list, int id, Value& out) {
    auto entries = list.get();
    const auto it = std::find_if(entries.begin(), entries.end(), [id](const auto& v) { return v.id == id; });
    if (it == entries.end()) return false;
    out = *it;
    entries.erase(it);
    list.set(std::move(entries));
    return true;
}
template<class List, class Value> bool replace_by_id(List& list, int id, const Value& value) {
    auto entries = list.get();
    const auto it = std::find_if(entries.begin(), entries.end(), [id](const auto& v) { return v.id == id; });
    if (it == entries.end()) return false;
    *it = value;
    list.set(std::move(entries));
    return true;
}
}
