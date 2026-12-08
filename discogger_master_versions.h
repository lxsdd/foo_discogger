#pragma once
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// The provider's page position is not an index into an existing partial
// advanced-search version list. Match the actual release identity instead.
namespace discogger_master {
template <typename Predicate>
inline std::size_t find_partial_version_index(std::size_t count, Predicate&& matches) {
    for (std::size_t index = 0; index < count; ++index) {
        if (matches(index)) return index;
    }
    return (std::numeric_limits<std::size_t>::max)();
}

// A full, validated page set is authoritative for membership and order.
// A private parser snapshot can still contain unmatched old preview rows.
// Keep the exact parsed objects, not arbitrary old positions or new copies.
template <typename Child, typename Range, typename Key, typename Check>
std::optional<std::vector<Child>> select_full_versions(
    const Range& staged, const std::vector<std::string>& order,
    Key key, Check check) {
    std::unordered_map<std::string, Child> by_id;
    for (const auto& child : staged) {
        check();
        if (!child) return std::nullopt;
        const std::string id = key(child);
        if (id.empty() || !by_id.emplace(id, child).second) return std::nullopt;
    }
    std::vector<Child> result;
    result.reserve(order.size());
    for (const auto& id : order) {
        check();
        const auto found = by_id.find(id);
        if (found == by_id.end()) return std::nullopt;
        result.push_back(found->second);
        by_id.erase(found); // repeated provider identities are not admissible
    }
    check();
    return result;
}
}
