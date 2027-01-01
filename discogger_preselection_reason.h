#pragma once
#include <cstdint>

// A read-only trace of the real preselection predicate. Keep each require()
// around the original condition so C++ short-circuit order, candidate identity
// and actual selection behavior remain unchanged. The reason is not consent,
// a new matching rule or permission to write.
namespace discogger_search {
enum class preselection_reason {
    none, nonfresh, incomplete_or_ambiguous, nonindividual_query,
    exact_artist_not_unique, alternative_artist_results, multiple_editions,
    edited_query, edited_release, edited_filter, filter_active,
    manual_release, tree_not_ready, manual_row, complex_query,
    invalid_release, nonunique_credit, missing_query_fields,
    invalid_release_id, credit_differs, title_differs, visible_tree_differs,
    selection_unconfirmed
};
class preselection_trace {
    preselection_reason reason_ = preselection_reason::none;
public:
    bool require(bool condition, preselection_reason failure) noexcept {
        if (!condition && reason_ == preselection_reason::none) reason_ = failure;
        return condition;
    }
    preselection_reason reason() const noexcept { return reason_; }
};

inline const char* preselection_message(preselection_reason reason) noexcept {
    switch (reason) {
    case preselection_reason::none: return "";
    case preselection_reason::nonfresh: return ""; // appendix/refresh keeps original status
    case preselection_reason::incomplete_or_ambiguous: return "Review editions: response does not prove one complete original release.";
    case preselection_reason::nonindividual_query: return ""; // nonindividual mode keeps original status
    case preselection_reason::exact_artist_not_unique: return "Review editions: no unique exact artist result.";
    case preselection_reason::alternative_artist_results: return "Review editions: alternative artist results exist.";
    case preselection_reason::multiple_editions: return "Review editions: expand a master or compare available releases.";
    case preselection_reason::edited_query: return "Review results: search text changed. Search again if needed.";
    case preselection_reason::edited_release: return "Review results: release entry changed during search.";
    case preselection_reason::edited_filter: return "Review results: filter changed during search.";
    case preselection_reason::filter_active: return "Review editions: an active filter limits the view.";
    case preselection_reason::manual_release: return "Review the manually entered release ID.";
    case preselection_reason::tree_not_ready: return "Review editions: release list is not ready.";
    case preselection_reason::manual_row: return "Review the selected edition; existing selection retained.";
    case preselection_reason::complex_query: return "Review editions: additional query criteria require manual choice.";
    case preselection_reason::invalid_release: return "Review editions: release details are unavailable.";
    case preselection_reason::nonunique_credit: return "Review editions: artist credit is not singular.";
    case preselection_reason::missing_query_fields: return "Review editions: artist or title information is incomplete.";
    case preselection_reason::invalid_release_id: return "Review editions: release identity is invalid.";
    case preselection_reason::credit_differs: return "Review editions: artist credit differs from the search.";
    case preselection_reason::title_differs: return "Review editions: title or version differs from the search.";
    case preselection_reason::visible_tree_differs: return "Review editions: displayed row does not verify the original release.";
    case preselection_reason::selection_unconfirmed: return "Review editions: automatic selection was not confirmed.";
    }
    return "";
}
// Independent read-only decision record for a real R152 details pane. It
// cannot override a newer network/catalog/status warning on the legacy view.
struct preselection_observation {
    preselection_reason failure = preselection_reason::none;
    bool confirmed_selected = false;
    std::uint64_t request = 0, input_edit = 0, release_edit = 0, filter = 0;

    const char* message_if_current(std::uint64_t current_request,
                                  std::uint64_t current_input_edit,
                                  std::uint64_t current_release_edit,
                                  std::uint64_t current_filter) const noexcept {
        if (!request || request != current_request || input_edit != current_input_edit ||
            release_edit != current_release_edit || filter != current_filter) return "";
        return confirmed_selected ? "One exact match found. Check the edition before clicking Next."
                                  : preselection_message(failure);
    }
};
} // namespace discogger_search
