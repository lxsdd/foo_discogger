#include "../discogger_search_fallback.h"
#include <cassert>
#include <iostream>
#include <string_view>
int main() {
    using discogger_search::explicit_track_version_conflict;
    unsigned checks = 0;
    struct test_case { const char* local; const char* remote; bool conflict; };
    const test_case cases[] = {
        {"Go (Radio Edit)", "Go (Extended Mix)", true},
        {"X (Radio Edit)", "x [Extended Mix]", true},
        {"  Go (Radio Edit) ", "go - Extended Mix", true},
        {"EP (Radio Edit)", "EP (Extended Mix)", true},
        {"7 (Radio Edit)", "7 [Club Mix]", true},
        {"Go (Radio Edit) [Remastered]", "Go [Extended Mix] [Remastered]", true},
        {"Go (John (UK) Remix)", "go - Jane Remix", true},
        {"é (Radio Edit)", "é (Extended Mix)", true},
        {"Go (Radio Edit)", "Go [radio edit]", false},
        {"Go (Radio Edit)", "Go", false},
        {"Go", "Go (Extended Mix)", false},
        {"X (Radio Edit)", "Y (Extended Mix)", false},
        {"A! (Radio Edit)", "A (Extended Mix)", false},
        {"E.P (Radio Edit)", "E P (Extended Mix)", false},
        {"E.P (Radio Edit)", "e.p [Extended Mix]", true},
        {"A - B (Radio Edit)", "A B (Extended Mix)", false},
        {"A B (Radio Edit)", "a b [Extended Mix]", true},
        {"A.B.C (Radio Edit)", "A B C (Extended Mix)", true},
        {"é (Radio Edit)", "e (Extended Mix)", false},
        {"! (Radio Edit)", "! (Extended Mix)", false},
        {"Go (Live)", "Go (Extended Mix)", false},
        {"Go (John [UK) Remix)", "Go (Jane Remix)", false},
        {"Song (Radio Edit)", "Song (Extended Mix)", true},
        {"Café (Extended Mix)", "Cafe (Radio Edit)", true},
        {"Song (Radio Edit)", "Other (Extended Mix)", false},
        {"Song (Extended Mix)", "Song [extended mix]", false}
    };
    for (const auto& test : cases) {
        assert(explicit_track_version_conflict(test.local, test.remote) == test.conflict);
        assert(explicit_track_version_conflict(test.remote, test.local) == test.conflict);
        checks += 2;
    }
    using discogger_search::release_title_fields_match;
    assert(!release_title_fields_match("Go (Radio Edit)", "Go (Radio Edit)", true));
    assert(!release_title_fields_match("X", "X", false));
    assert(release_title_fields_match("Song (Radio Edit)", "Song [Radio Edit]", true));
    checks += 3;
    std::cout << "SHORT_MIX_PASS checks=" << checks << '\n';
}
