#include "../discogger_result_alignment.h"
#include "../discogger_number_match.h"
#include "../discogger_match_policy.h"
#include <cassert>
int main() {
    using discogger_number_matching::parse_number;
    const char* valid_numbers[] = {"1", "01", " 1 ", "1/12", " 1 / 12 ", "\t1/1\r\n"};
    for (const char* text : valid_numbers) {
        int number = 99;
        assert(parse_number(text, number) && number == 1);
    }
    int largest = 0;
    assert(parse_number("2147483647/2147483647", largest) && largest == 2147483647);
    const char* invalid_numbers[] = {nullptr, "", " ", "0", "-1", "+1", "1remix", "1.0",
                            "1/", "1/0", "2/1", "1/2x", "1/2/3", "1 2", "0x1",
                            "2147483648", "1/2147483648"};
    for (const char* text : invalid_numbers) {
        int number = 99;
        assert(!parse_number(text, number) && number == 99);
    }
    using discogger_result_alignment::valid_result_shape;
    using discogger_result_alignment::valid_track_location;
    assert(valid_track_location(0, 0, 1, 1));
    assert(valid_track_location(1, 2, 3, 4));
    assert(!valid_track_location(-1, 0, 2, 2));
    assert(!valid_track_location(0, -1, 2, 2));
    assert(!valid_track_location(2, 0, 2, 2));
    assert(!valid_track_location(0, 2, 2, 2));
    assert(!valid_track_location(0, 0, 0, 1));
    assert(!valid_track_location(0, 0, 1, 0));
    assert(!valid_track_location(2147483647, 0, 1, 1));
    assert(valid_result_shape(1, 1, 1, 1));
    assert(valid_result_shape(3, 3, 1, 1));
    assert(valid_result_shape(3, 3, 3, 3));
    assert(valid_result_shape(3, 3, 1, 3));
    assert(valid_result_shape(3, 3, 3, 1));
    assert(!valid_result_shape(3, 2, 1, 1));
    assert(!valid_result_shape(3, 4, 3, 3));
    assert(!valid_result_shape(3, 3, 2, 1));
    assert(!valid_result_shape(3, 3, 3, 2));
    assert(!valid_result_shape(3, 3, 0, 1));
    assert(!valid_result_shape(0, 0, 1, 1));
    // P1: track numbers without DISCNUMBER must never silently pick a
    // first match from two discs, or from conflicting global/local numbering.
    using discogger_number_matching::unique_number_match;
    unique_number_match single;
    single.consider(1, 2, 1, 1, 1, 1, 0, 0);
    single.consider(1, 2, 1, 2, 2, 2, 0, 1);
    assert(single.unique() && !single.ambiguous());
    assert(single.disc_index() == 0 && single.track_index() == 1);

    unique_number_match two_discs;
    two_discs.consider(0, 1, 1, 1, 1, 1, 0, 0);
    two_discs.consider(0, 1, 2, 1, 1, 3, 1, 0);
    assert(!two_discs.unique() && two_discs.ambiguous());

    unique_number_match explicit_disc;
    explicit_disc.consider(2, 1, 1, 1, 1, 1, 0, 0);
    explicit_disc.consider(2, 1, 2, 1, 1, 3, 1, 0);
    assert(explicit_disc.unique() && explicit_disc.disc_index() == 1);

    unique_number_match ordinal_collision;
    ordinal_collision.consider(0, 2, 1, 2, 2, 2, 0, 1);
    ordinal_collision.consider(0, 2, 2, 2, 2, 4, 1, 1);
    assert(ordinal_collision.ambiguous());

    unique_number_match same_track;
    same_track.consider(0, 2, 1, 2, 2, 2, 0, 1);
    assert(same_track.unique()); // Two conventions, one physical track.

    unique_number_match missing;
    missing.consider(1, 5, 1, 1, 1, 1, 0, 0);
    missing.consider(-1, 1, 1, 1, 1, 1, 0, 0);
    missing.consider(1, 0, 1, 0, 0, 1, 0, 0);
    assert(!missing.unique() && !missing.ambiguous());
    // P0: an ambiguous/failed match must never silently re-enable every
    // file in positional order, including when a previous matcher approved
    // some rows before detecting a conflict.
    using discogger_match_policy::action;
    using discogger_match_policy::for_status;
    static_assert(for_status(0, 0, 2) == action::preserve);
    static_assert(for_status(2, 0, 2) == action::assume);
    static_assert(for_status(1, 0, 2) == action::disable);
    static_assert(for_status(-1, 0, 2) == action::disable);
    assert(for_status(99, 0, 2) == action::disable);
    return 0;
}
