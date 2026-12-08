#pragma once
#include <climits>
#include <cstddef>
#include <string>
#include <string_view>

// Discogs releases are handed to older signed-int parsing and cache-key
// paths. Reject partial numbers and overflow rather than relying on atoi.
namespace discogger_search {
inline bool valid_release_id(std::string_view id) {
    if (id.empty()) return false;
    unsigned long value = 0;
    for (const char ch : id) {
        if (ch < '0' || ch > '9') return false;
        const unsigned long digit = static_cast<unsigned long>(ch - '0');
        if (value > (static_cast<unsigned long>(INT_MAX) - digit) / 10UL)
            return false;
        value = value * 10UL + digit;
    }
    return value != 0;
}

// Discogs IDs are numerical identities, not distinct padded spellings.
// Canonicalize preview/cache keys without altering any user source metadata.
inline std::string canonical_release_id(std::string_view id) {
    if (!valid_release_id(id)) return {};
    return std::string(id.substr(id.find_first_not_of('0')));
}

// Strict positive integer conversion for master/release cache keys. The
// numeric result is assigned only on success: malformed provider identities
// cannot alias the synthetic artist 0 or an existing cached master.
inline bool parse_positive_discogs_id(std::string_view id,
                                      unsigned long& result) noexcept {
    if (!valid_release_id(id)) return false;
    unsigned long parsed = 0;
    for (const char digit : id)
        parsed = parsed * 10UL + static_cast<unsigned long>(digit - '0');
    result = parsed;
    return true;
}

// Strict preview identity: malformed IDs never compare equal through atoi.
inline bool same_positive_discogs_id(std::string_view a, std::string_view b) {
    const auto canonical = canonical_release_id(a);
    return !canonical.empty() && canonical == canonical_release_id(b);
}
// Existing file release IDs are negative evidence only. A missing field
// does not approve or deny a match. A present field must identify exactly
// one concrete selected release; malformed and multi-valued IDs require
// review. Do not silently interpret a URL or a master as a release ID.
inline bool compatible_local_release_id(std::string_view selected,
        std::size_t count, const char* first) {
    if (!count) return true;
    return count == 1 && first && same_positive_discogs_id(selected, first);
}
// Bounded read-only summary of the entire selection. Keep at most one
// canonical ID, not arbitrary local tag text or an unbounded list of IDs.
struct local_release_summary {
    std::size_t missing = 0, invalid = 0, unavailable = 0, valid = 0;
    std::string first_id;
    bool mixed = false;
    void observe(std::size_t count, const char* first) {
        if (!count) { ++missing; return; }
        const auto id = count == 1 && first ? canonical_release_id(first) : std::string();
        if (id.empty()) { ++invalid; return; }
        if (!valid) first_id = id;
        else if (first_id != id) mixed = true;
        ++valid;
    }
    void observe_unavailable() { ++unavailable; }
    // Auto-open is justified only by one ID present on every selected file.
    // Padded spellings of the same positive ID are equivalent.
    bool unanimous_id(unsigned long& result) const noexcept {
        return valid && !missing && !invalid && !unavailable && !mixed &&
            parse_positive_discogs_id(first_id, result);
    }
    std::string caption() const {
        std::string out = "Files Release Id: ";
        if (mixed) out += "mixed IDs";
        else if (valid) out += first_id;
        else if (invalid || unavailable) out += "unknown";
        else if (missing) out += "not tagged";
        else out += "no files";
        if (missing && (valid || invalid || unavailable)) out += "; missing IDs";
        if (invalid) out += "; invalid/multiple IDs";
        if (unavailable) out += "; unreadable metadata";
        return out;
    }
};
// Artist zero is reserved for explicit synthetic unknown-artist previews.
// On failure neither output may be changed.
inline bool parse_preview_cache_ids(std::string_view artist, std::string_view item,
                                    bool synthetic_unknown_artist,
                                    unsigned long& artist_out,
                                    unsigned long& item_out) noexcept {
    unsigned long a = 0, r = 0;
    if (!parse_positive_discogs_id(item, r) ||
        (!synthetic_unknown_artist && !parse_positive_discogs_id(artist, a)))
        return false;
    artist_out = a; item_out = r;
    return true;
}
// Invalid nonzero master links must never masquerade as standalone releases.
inline bool parse_master_link(std::string_view raw, bool& has_master) noexcept {
    if (raw.empty() || raw == "0") { has_master = false; return true; }
    unsigned long value = 0;
    if (!parse_positive_discogs_id(raw, value)) return false;
    has_master = true;
    return true;
}
// URL navigation is a lookup hint, never a tag or release-identity approval.
// Extract only the ID immediately following the expected Discogs path kind.
// In particular, do not choose the largest number from a release title/slug.
enum class discogs_reference_kind { artist, release };
// Only ASCII URL scheme, host, locale and resource-kind bytes are folded.
// The ID and untrusted slug remain byte-exact; never decode %2F into a path.
inline bool discogs_ascii_prefix(std::string_view value,
                                 std::string_view prefix) noexcept {
    if (value.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        char a = value[i], b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}
inline bool parse_discogs_reference(std::string_view input,
                                    discogs_reference_kind kind,
                                    std::string& id) {
    const auto start = input.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos) return false;
    input.remove_prefix(start);
    const auto last = input.find_last_not_of(" \t\r\n");
    input = input.substr(0, last + 1);

    const char marker = kind == discogs_reference_kind::release ? 'r' : 'a';
    if (input.size() >= 4 && input.front() == '[' && input.back() == ']' &&
        input[1] == marker) {
        auto number = input.substr(2, input.size() - 3);
        if (!number.empty() && number.front() == '=') number.remove_prefix(1);
        if (!valid_release_id(number)) return false;
        id = canonical_release_id(number);
        return true;
    }

    // Accept only exact Discogs authorities (including copied API links).
    // The trailing '/' is part of each boundary: credentials, ports and
    // lookalike hosts never become a trusted Discogs reference.
    struct recognized_prefix { std::string_view text; bool api; };
    constexpr recognized_prefix prefixes[] = {
        {"https://www.discogs.com/", false},
        {"https://discogs.com/", false},
        {"http://www.discogs.com/", false},
        {"http://discogs.com/", false},
        {"//www.discogs.com/", false},
        {"//discogs.com/", false},
        {"www.discogs.com/", false},
        {"discogs.com/", false},
        {"https://api.discogs.com/", true},
        {"api.discogs.com/", true}
    };
    bool api_path = false;
    bool recognized_website_url = false;
    for (const auto& prefix : prefixes) {
        if (discogs_ascii_prefix(input, prefix.text)) {
            input.remove_prefix(prefix.text.size());
            api_path = prefix.api;
            recognized_website_url = !prefix.api;
            break;
        }
    }
    if (!input.empty() && input.front() == '/') input.remove_prefix(1);

    // Discogs shares localized links such as /de/release/123-title.
    // Fold ASCII locale case just like the trusted host/resource prefix.
    constexpr std::string_view locales[] = {
        "de/", "en/", "fr/", "es/", "it/", "pt/", "ja/"
    };
    // A bare relative resource path is not a localized Discogs URL.
    // Do not let `de/release/...` or API /de/releases/... bypass the
    // exact trusted authority/resource-kind checks.
    if (recognized_website_url) {
        for (const auto locale : locales) {
            if (discogs_ascii_prefix(input, locale)) {
                input.remove_prefix(locale.size());
                break;
            }
        }
    }
    const std::string_view path = api_path
        ? (kind == discogs_reference_kind::release
            ? std::string_view("releases/") : std::string_view("artists/"))
        : (kind == discogs_reference_kind::release
            ? std::string_view("release/") : std::string_view("artist/"));
    if (!discogs_ascii_prefix(input, path)) return false;
    input.remove_prefix(path.size());

    std::size_t digits = 0;
    while (digits < input.size() && input[digits] >= '0' &&
           input[digits] <= '9') ++digits;
    const auto number = input.substr(0, digits);
    if (!valid_release_id(number)) return false;

    // A slug is optional; it may contain digits, but never supplies the ID.
    std::size_t pos = digits;
    if (pos < input.size() && input[pos] == '-') {
        if (api_path) return false; // API resource paths never have title slugs.
        ++pos;
        const std::size_t slug_start = pos;
        while (pos < input.size() && input[pos] != '?' &&
               input[pos] != '#' && input[pos] != '/') {
            const unsigned char ch = static_cast<unsigned char>(input[pos]);
            if (ch <= 32 || ch == 127) return false;
            ++pos;
        }
        if (pos == slug_start) return false;
    }
    if (pos < input.size() && input[pos] == '/') ++pos;
    if (pos < input.size() && input[pos] != '?' && input[pos] != '#')
        return false;
    id = canonical_release_id(number);
    return true;
}
} // namespace discogger_search
