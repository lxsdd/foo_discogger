#include "../discogger_tree_text.h"
#include <iostream>
#include <stdexcept>

int main() {
    using discogger_tree::copy_display_text;
    unsigned checks = 0;
    const auto check = [&](bool ok) {
        if (!ok) throw std::runtime_error("tree text check failed");
        ++checks;
    };
    char16_t out[8];
    const auto reset = [&] { for (auto& ch : out) ch = u'!'; };
    reset();
    check(copy_display_text(out, 8, u"Release", 8) == 7 && out[7] == 0);
    reset();
    check(copy_display_text(out, 3, u"Release", 8) == 2 && out[0] == u'R' && out[1] == u'e' && !out[2] && out[3] == u'!');
    reset();
    check(copy_display_text(out, 1, u"A", 2) == 0 && !out[0] && out[1] == u'!');
    reset();
    check(copy_display_text(out, 0, u"A", 2) == 0 && out[0] == u'!');
    check(copy_display_text(static_cast<char16_t*>(nullptr), 8, u"A", 2) == 0);
    reset();
    check(copy_display_text(out, 8, static_cast<const char16_t*>(nullptr), 0) == 0 && !out[0] && out[1] == u'!');
    reset();
    check(copy_display_text(out, 8, u"", 1) == 0 && !out[0]);
    reset();
    const char16_t span[] = {u'A', u'B'};
    check(copy_display_text(out, 8, span, 2) == 2 && out[1] == u'B' && !out[2] && out[3] == u'!');
    const char16_t pair[] = {u'A', 0xd83d, 0xde00, u'B', 0};
    reset();
    check(copy_display_text(out, 3, pair, 5) == 1 && out[0] == u'A' && !out[1] && out[3] == u'!');
    reset();
    check(copy_display_text(out, 4, pair, 5) == 3 && out[1] == 0xd83d && out[2] == 0xde00 && !out[3] && out[4] == u'!');
    reset();
    check(copy_display_text(out, 8, pair, 5) == 4 && out[3] == u'B' && !out[4]);
    std::cout << "TREE_DISPLAY_TEXT_PASS checks=" << checks << '\n';
}
