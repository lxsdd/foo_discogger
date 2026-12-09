#include "../discogger_preview_selection.h"
#include "../discogger_preview_ownership.h"
#include <vector>
#include <cassert>
#include <cstddef>
#include <limits>

int main() {
    // Lifetime is orthogonal to request versions and reused window/object addresses.
    discogger_ui::preview_owner_lifetime old_owner;
    discogger_ui::preview_completion_ticket normal(old_owner.ticket());
    assert(normal.owner_alive() && normal.take() && !normal.take());
    discogger_ui::preview_completion_ticket delayed_success(old_owner.ticket());
    discogger_ui::preview_completion_ticket delayed_error(old_owner.ticket());
    discogger_ui::preview_completion_ticket delayed_abort(old_owner.ticket());
    old_owner.close();
    discogger_ui::preview_owner_lifetime new_owner;
    discogger_ui::preview_completion_ticket new_request(new_owner.ticket());
    assert(!delayed_success.owner_alive() && !delayed_success.take());
    assert(!delayed_error.take() && !delayed_abort.take());
    assert(new_request.owner_alive() && new_request.take() && !new_request.take());
    new_owner.close();
    assert(!new_request.owner_alive());
    using discogger_ui::choose_preview_detail;
    using discogger_ui::preview_source_matches;
    discogger_ui::preview_request_versions versions;
    const auto first = versions.next(0, false);
    assert(versions.matches(0, false, first));
    const auto second = versions.next(0, false); // refresh same source
    assert(!versions.matches(0, false, first)); // stale completion
    assert(versions.matches(0, false, second));
    const auto artist = versions.next(0, true);
    const auto other_slot = versions.next(1, false);
    assert(versions.matches(0, true, artist));
    assert(versions.matches(1, false, other_slot));
    assert(versions.matches(0, false, second));
    assert(!versions.matches(0, false, 0));
    // The remote artwork path uses an independent generation namespace.
    // A repeated same-release refresh must reject the old response before
    // it can update either artwork or MusicBrainz metadata.
    discogger_ui::preview_request_versions remote;
    const auto remote_first = remote.next(0, false);
    const auto remote_artist = remote.next(0, true);
    const auto remote_second = remote.next(0, false);
    assert(!remote.matches(0, false, remote_first));
    assert(remote.matches(0, false, remote_second));
    assert(remote.matches(0, true, remote_artist));
    assert(!remote.matches(0, true, remote_second));
    const int release_a = 1, release_b = 2;
    const int* a = &release_a;
    const int* b = &release_b;
    std::vector<int> files_a{10, 20};
    std::vector<int> same_files{10, 20};
    std::vector<int> swapped_files{10, 30};
    std::vector<int> shorter_files{10};
    assert(preview_source_matches(a, a, &files_a, &same_files));
    assert(!preview_source_matches(a, b, &files_a, &same_files));
    assert(!preview_source_matches(a, a, &files_a, &swapped_files));
    assert(!preview_source_matches(a, a, &files_a, &shorter_files));
    assert(preview_source_matches(a, a, static_cast<const std::vector<int>*>(nullptr), static_cast<const std::vector<int>*>(nullptr)));
    assert(!preview_source_matches(a, a, &files_a, static_cast<const std::vector<int>*>(nullptr)));
    assert(!preview_source_matches(a, a, static_cast<const std::vector<int>*>(nullptr), &same_files));
    using discogger_ui::can_fetch_file_artwork_preview;
    assert(!can_fetch_file_artwork_preview(false, 0));
    assert(!can_fetch_file_artwork_preview(true, 0));
    assert(!can_fetch_file_artwork_preview(false, 1));
    assert(can_fetch_file_artwork_preview(true, 1));
    assert(can_fetch_file_artwork_preview(true, 3));
    auto empty = choose_preview_detail(0, 0, true);
    assert(!empty.valid && empty.index == 0);
    empty = choose_preview_detail((std::numeric_limits<std::size_t>::max)(), 0, false);
    assert(!empty.valid && empty.index == 0);
    auto current = choose_preview_detail(0, 1, true);
    assert(current.valid && current.index == 0);
    current = choose_preview_detail(0, 1, false);
    assert(current.valid && current.index == 0); // no size_t underflow
    current = choose_preview_detail(2, 3, true);
    assert(current.valid && current.index == 2);
    current = choose_preview_detail(2, 3, false);
    assert(current.valid && current.index == 1);
    current = choose_preview_detail(3, 3, false);
    assert(current.valid && current.index == 2);
    current = choose_preview_detail(3000, 2, true);
    assert(current.valid && current.index == 1);
    current = choose_preview_detail(
        (std::numeric_limits<std::size_t>::max)(), 1, false);
    assert(current.valid && current.index == 0);
}
