#pragma once
#include <cstddef>
#include <cstdint>

namespace discogger_tree {
// Source and destination are separate buffers. Never invoke a CRT invalid
// parameter handler for a short display buffer; preserve UTF-16 boundaries.
template<class Char>
std::size_t copy_display_text(Char* dest, std::size_t capacity,
        const Char* source, std::size_t source_capacity) noexcept {
    if (!dest || !capacity) return 0;
    std::size_t n = 0;
    if (source) {
        while (n < capacity - 1 && n < source_capacity && source[n] != Char{}) {
            dest[n] = source[n];
            ++n;
        }
        if (n) {
            const auto last = static_cast<std::uint32_t>(dest[n - 1]);
            if (last >= 0xd800 && last <= 0xdbff) --n;
        }
    }
    dest[n] = Char{};
    return n;
}
} // namespace discogger_tree
