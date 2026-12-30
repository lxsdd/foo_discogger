#pragma once
#include <cstddef>

namespace discogger_ui {
// The native file preview worker dereferences items[0] when resolving the
// artwork directory. An empty selection must complete without that lookup.
constexpr bool can_fetch_file_artwork_preview(bool has_release, std::size_t item_count) noexcept {
    return has_release && item_count != 0;
}

struct preview_detail_choice {
    bool valid = false;
    std::size_t index = 0;
};

// A regenerated tag list can reorder, omit or duplicate identities. Never
// silently select an adjacent row: find the exact unique mapping identity.
template<class Matches>
preview_detail_choice choose_unique_preview_identity(std::size_t count, Matches matches) {
    preview_detail_choice choice;
    for (std::size_t i = 0; i < count; ++i) {
        if (!matches(i)) continue;
        if (choice.valid) return {};
        choice = {true, i};
    }
    return choice;
}
} // namespace discogger_ui
