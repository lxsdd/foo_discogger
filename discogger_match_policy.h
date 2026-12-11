#pragma once
// A failed or unavailable track matcher must not silently approve a positional
// mapping. Only an explicitly enabled assume-sorted route may do so.
namespace discogger_match_policy {
enum class action { preserve, assume, disable };
// Observational provenance, never an additional approval criterion.
enum class match_basis { none, number, number_duration, duration, duration_title,
    joint_title_duration, joint_title_artist, assumed_order };
constexpr const char* basis_label(match_basis basis) noexcept {
    switch (basis) {
    case match_basis::number: return "Track/disc numbering";
    case match_basis::number_duration: return "Numbering and duration";
    case match_basis::duration: return "Unique duration assignment";
    case match_basis::duration_title: return "Duration tie resolved by exact title";
    case match_basis::joint_title_duration: return "Joint exact title and duration assignment";
    case match_basis::joint_title_artist: return "Joint title, explicit artist and duration assignment";
    case match_basis::assumed_order: return "Assumed list order (not a verified match)";
    default: return "No recorded automatic evidence for this pair";
    }
}
// Review display groups, not match scores or approval criteria.
// Identity-related rows cannot be hidden behind unrelated equal lengths.
enum class review_group { none, duration, version, identity };
constexpr review_group alternative_group(bool exact_title, bool position,
    bool near_duration, bool explicit_version_conflict) noexcept {
    return exact_title || position ? review_group::identity :
        explicit_version_conflict ? review_group::version :
        near_duration ? review_group::duration : review_group::none;
}
// A final candidate veto carries one bounded, privacy-safe reason. Never
// retain it across a fresh matching attempt or treat it as an approval.
enum class review_reason { none, numbering, version, release_id, duration, insufficient, edition, title };
constexpr const char* review_suffix(review_reason reason) noexcept {
    switch (reason) {
    case review_reason::numbering: return ", CHECK NUMBERS";
    case review_reason::version: return ", MIX CONFLICT";
    case review_reason::release_id: return ", CHECK RELEASE ID";
    case review_reason::edition: return ", CHECK EDITION";
    case review_reason::title: return ", CHECK TITLES";
    case review_reason::duration: return ", CHECK LENGTHS";
    case review_reason::insufficient: return ", NO EVIDENCE";
    default: return "";
    }
}
constexpr action for_status(int status, int success, int assume) noexcept {
    return status == success ? action::preserve :
        status == assume ? action::assume : action::disable;
}
} // namespace discogger_match_policy
