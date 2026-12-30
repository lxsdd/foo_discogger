#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
namespace discogger_ui {
using std::size_t;
inline std::string review_display_text(const char* value) {
    if (!value || !*value) return "(not available)";
    // Formatting only: compare/write paths continue to use original bytes.
    // Preserve visible prefix AND version suffix for longer bounded titles.
    // Never emit literal control/bidi bytes, invalid UTF-8 or partial UTF-8 code points.
    constexpr size_t scan_limit = 4096, display_limit = 240, edge_limit = 110;
    size_t length = 0;
    while (length < scan_limit && value[length]) ++length;
    // At scan_limit the C-string contract guarantees a readable next byte.
    const bool incomplete = length == scan_limit && value[length] != '\0';
    constexpr char hex[] = "0123456789ABCDEF";
    const auto escape = [&](std::uint32_t cp, bool byte) {
        const unsigned width = byte ? 2 : cp <= 0xffffu ? 4 : 8;
        std::string out = byte ? "\\x" : width == 4 ? "\\u" : "\\U";
        for (unsigned i = width; i > 0; --i) out += hex[(cp >> ((i-1)*4)) & 0xFu];
        return out;
    };
    const auto invisible = [](std::uint32_t cp) {
        return cp < 32u || (cp >= 0x7Fu && cp <= 0x9Fu) || cp == 0xADu ||
            cp == 0x61Cu || cp == 0x180Eu ||
            (cp >= 0x200Bu && cp <= 0x200Fu) ||
            (cp >= 0x2028u && cp <= 0x202Eu) ||
            (cp >= 0x2060u && cp <= 0x206Fu) || cp == 0xFEFFu ||
            (cp >= 0xFFF9u && cp <= 0xFFFBu) ||
            (cp >= 0xE0000u && cp <= 0xE007Fu);
    };
    std::vector<std::string> tokens;
    size_t rendered = 0;
    for (size_t pos = 0; pos < length;) {
        const auto first = static_cast<unsigned char>(value[pos]);
        std::uint32_t cp = first, minimum = 0;
        size_t width = 1;
        if (first < 0x80u) {}
        else if (first >= 0xC2u && first <= 0xDFu) { width=2; cp=first & 0x1Fu; minimum=0x80u; }
        else if (first >= 0xE0u && first <= 0xEFu) { width=3; cp=first & 0x0Fu; minimum=0x800u; }
        else if (first >= 0xF0u && first <= 0xF4u) { width=4; cp=first & 0x07u; minimum=0x10000u; }
        else width=0;
        bool valid = width != 0 && width <= length - pos;
        for (size_t i=1; valid && i<width; ++i) {
            const auto next=static_cast<unsigned char>(value[pos+i]);
            if ((next & 0xC0u) != 0x80u) valid=false;
            else cp=(cp<<6)|(next&0x3Fu);
        }
        valid=valid && cp>=minimum && cp<=0x10FFFFu && !(cp>=0xD800u&&cp<=0xDFFFu);
        // A valid multibyte character cut by the bounded scan is omitted
        // rather than emitted as a misleading malformed last byte.
        if (incomplete && width && width > length-pos) break;
        std::string token;
        if (!valid) { token=escape(first,true);width=1; }
        else if (cp=='\\') token="\\\\";
        else if (cp=='\n') token="\\n";
        else if (cp=='\r') token="\\r";
        else if (cp=='\t') token="\\t";
        else if (invisible(cp)) token=escape(cp,cp<0x80u);
        else token.assign(value+pos,width);
        rendered+=token.size();
        tokens.push_back(std::move(token));
        pos+=width;
    }
    std::string result;
    if (!incomplete && rendered<=display_limit) {
        for (const auto& token:tokens) result+=token;
        return result;
    }
    size_t head=0;
    while (head<tokens.size() && result.size()+tokens[head].size()<=edge_limit)
        result+=tokens[head++];
    if (incomplete) return result+" [remaining value omitted; not fully inspected]";
    size_t tail=tokens.size(), tail_size=0;
    while (tail>head && tail_size+tokens[tail-1].size()<=edge_limit)
        tail_size+=tokens[--tail].size();
    result+=" [middle omitted] ";
    for (size_t i=tail;i<tokens.size();++i) result+=tokens[i];
    return result;
}
}
