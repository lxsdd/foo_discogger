#pragma once
#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace discogger_write_safety {
enum class metadata_target_identity_decision { ready, unverified, duplicate, stale };

inline bool metadata_snapshot_identity_matches(const std::string& expected,
                                               const std::string& observed) noexcept {
    return !expected.empty() && !observed.empty() && expected == observed;
}

enum class metadata_readback_identity { unverified, retained, rebound };

// A host may legitimately replace a file while writing its tags. Do not
// equate a different ID with corruption, or matching tags with continuity.
// Both observations must address the same post-write object.
inline metadata_readback_identity classify_metadata_readback_identity(
    const std::string& submitted, const std::string& before, const std::string& after) noexcept {
    if (submitted.empty() || !metadata_snapshot_identity_matches(before, after))
        return metadata_readback_identity::unverified;
    return submitted == before ? metadata_readback_identity::retained
                               : metadata_readback_identity::rebound;
}

// A dependent artwork operation carries the complete previously reviewed
// physical selection, including targets whose tags were not submitted.
// This is an immutable identity witness, not a byte-integrity proof.
template <typename IdentityAt>
bool capture_reviewed_artwork_identities(std::size_t count, IdentityAt identity_at,
                                        std::vector<std::string>& result) {
    if (!count) return false;
    std::set<std::string> seen;
    // Construct the exact number of slots up front; no incremental vector growth.
    std::vector<std::string> staged(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto id = identity_at(i);
        if (id.empty() || !seen.insert(id).second) return false;
        staged[i] = id;
    }
    result.swap(staged);
    return true;
}
template <typename PathAt, typename Identify>
bool reviewed_artwork_identities_match(const std::vector<std::string>& reviewed,
        std::size_t count, PathAt path_at, Identify identify) {
    if (!count || reviewed.size() != count) return false;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < count; ++i) {
        const char* path = path_at(i);
        if (!path || !*path) return false;
        const auto id = identify(path);
        if (!metadata_snapshot_identity_matches(reviewed[i], id) ||
            !seen.insert(id).second) return false;
    }
    return true;
}

// Supplemental read-only admission for the edited physical targets. Lexical
// path equality cannot identify hard links or junction aliases. The native
// provider must supply existing-file IDs, never prospective destinations.
// This does not lock the later asynchronous SDK commit or prove rollback.
template <typename SelectedAt, typename PathAt, typename Identify, typename MatchesSnapshot>
metadata_target_identity_decision inspect_metadata_target_identities(
    std::size_t count, SelectedAt selected, PathAt path_at, Identify identify,
    MatchesSnapshot matches_snapshot) {
    std::set<std::string> seen;
    for (std::size_t i = 0; i < count; ++i) {
        if (!selected(i)) continue;
        const char* path = path_at(i);
        if (!path || !*path) return metadata_target_identity_decision::unverified;
        const std::string identity = identify(path);
        if (identity.empty()) return metadata_target_identity_decision::unverified;
        if (!matches_snapshot(i, identity)) return metadata_target_identity_decision::stale;
        if (!seen.insert(identity).second) return metadata_target_identity_decision::duplicate;
    }
    return metadata_target_identity_decision::ready;
}
template <typename SelectedAt, typename PathAt, typename Identify>
metadata_target_identity_decision inspect_metadata_target_identities(
    std::size_t count, SelectedAt selected, PathAt path_at, Identify identify) {
    return inspect_metadata_target_identities(count, selected, path_at, identify,
        [](std::size_t, const std::string&) { return true; });
}
}
