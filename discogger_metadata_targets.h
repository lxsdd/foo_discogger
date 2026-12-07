#pragma once
#include <cstddef>
#include <set>
#include <string>

namespace discogger_write_safety {
enum class metadata_target_identity_decision { ready, unverified, duplicate };

// Supplemental read-only admission for the edited physical targets. Lexical
// path equality cannot identify hard links or junction aliases. The native
// provider must supply existing-file IDs, never prospective destinations.
// This does not lock the later asynchronous SDK commit or prove rollback.
template <typename SelectedAt, typename PathAt, typename Identify>
metadata_target_identity_decision inspect_metadata_target_identities(
    std::size_t count, SelectedAt selected, PathAt path_at, Identify identify) {
    std::set<std::string> seen;
    for (std::size_t i = 0; i < count; ++i) {
        if (!selected(i)) continue;
        const char* path = path_at(i);
        if (!path || !*path) return metadata_target_identity_decision::unverified;
        const std::string identity = identify(path);
        if (identity.empty()) return metadata_target_identity_decision::unverified;
        if (!seen.insert(identity).second) return metadata_target_identity_decision::duplicate;
    }
    return metadata_target_identity_decision::ready;
}
}
