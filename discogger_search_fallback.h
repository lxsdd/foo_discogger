#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Search planning is independent of foobar/Discogs and intentionally bounded.
// Candidates are suggestions only. Never rewrite the user's source metadata.
namespace discogger_search {

inline std::string trim_copy(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return std::string(value.substr(first, last - first + 1));
}
inline std::string ascii_lower(std::string_view value) {
    std::string out(value);
    for (char& ch : out)
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    return out;
}
// Edition tags are negative evidence, not a discovery or approval route.
// Preserve punctuation, non-ASCII bytes and catalog-number structure.
// Explicit placeholders do not identify a country, year or catalog number.
inline std::string edition_text_key(std::string_view value) {
    auto key = ascii_lower(trim_copy(value));
    if (key == "none" || key == "unknown" || key == "n/a") key.clear();
    return key;
}
inline bool valid_edition_year(std::string_view value) noexcept {
    if (value.size() != 4 || value == "0000") return false;
    for (const char digit : value)
        if (digit < '0' || digit > '9') return false;
    return true;
}
inline bool compatible_edition_scalar(std::string_view selected, std::size_t count,
                                      const char* first, bool year = false) {
    if (!count) return true;
    if (count != 1 || !first) return false;
    const auto local = edition_text_key(first);
    if (local.empty() || (year && (local == "0" || local == "0000"))) return true;
    if (year && !valid_edition_year(local)) return false;
    const auto remote = edition_text_key(selected);
    // Missing provider evidence is inconclusive, never positive evidence.
    if (remote.empty() || (year && !valid_edition_year(remote))) return true;
    return local == remote;
}
class edition_catalogs {
public:
    void observe(std::string_view catalog) {
        auto key = edition_text_key(catalog);
        if (!key.empty() && std::find(keys_.begin(), keys_.end(), key) == keys_.end())
            keys_.push_back(std::move(key));
    }
    bool compatible(const char* local) const {
        if (!local) return false;
        const auto key = edition_text_key(local);
        // A release can carry multiple labels and catalog numbers. Every
        // known local number must occur in the known provider set; missing
        // catalog evidence on either side cannot prove a different edition.
        return key.empty() || keys_.empty() ||
            std::find(keys_.begin(), keys_.end(), key) != keys_.end();
    }
private:
    std::vector<std::string> keys_;
};
// Suggestions from ampersand-separated artist credits remain review-only:
// an ampersand can also be part of a permanent duo/group name.
inline std::string trailing_collaborator(std::string_view artist) {
    const auto lowered = ascii_lower(artist);
    // A later vocalist credit must not replace an explicit x/vs partner.
    // Preserve ampersand-only group names as review-only hints.
    constexpr std::string_view collaborations[] = {
        " x ", " × ", " vs. ", " vs ", " versus "
    };
    constexpr std::string_view guests[] = {
        " feat. ", " feat ", " featuring ", " ft. ", " ft "
    };
    std::size_t position = std::string_view::npos, offset = 0;
    for (const auto join : collaborations) {
        const auto p = lowered.rfind(join);
        if (p != std::string_view::npos &&
            (position == std::string_view::npos || p > position)) {
            position = p; offset = join.size();
        }
    }
    if (position != std::string_view::npos) {
        const std::string_view tail = artist.substr(position + offset);
        const std::string tail_lower = ascii_lower(tail);
        std::size_t guest_at = std::string_view::npos;
        for (const auto guest : guests) {
            const auto p = tail_lower.find(guest);
            if (p != std::string_view::npos &&
                (guest_at == std::string_view::npos || p < guest_at))
                guest_at = p;
        }
        return trim_copy(tail.substr(0, guest_at));
    }
    // Without an explicit collaboration, a featured vocalist remains the
    // next bounded discovery hint; a plain ampersand is weaker still.
    for (const auto guest : guests) {
        const auto p = lowered.rfind(guest);
        if (p != std::string_view::npos &&
            (position == std::string_view::npos || p > position)) {
            position = p; offset = guest.size();
        }
    }
    if (position == std::string_view::npos) {
        position = lowered.rfind(" & ");
        offset = 3;
    }
    if (position == std::string_view::npos) return {};
    return trim_copy(artist.substr(position + offset));
}
// A featuring credit may add a guest to a release's display artist while
// Discogs indexes the release under the primary artist. Only explicit
// "feat/ft/featuring" joins qualify; an ampersand within a band's name or
// an "x" collaboration alone is NOT evidence of a canonical main artist.
// Preserve the user's complete artist credit for tags and track matching.
inline std::string primary_artist_before_featuring(std::string_view artist) {
    const std::string lowered = ascii_lower(artist);
    constexpr std::string_view joins[] = {
        " feat. ", " feat ", " featuring ", " ft. ", " ft "
    };
    std::size_t first = std::string_view::npos;
    for (const auto join : joins) {
        const auto pos = lowered.find(join);
        if (pos != std::string::npos &&
            (first == std::string_view::npos || pos < first))
            first = pos;
    }
    return first == std::string_view::npos
        ? std::string() : trim_copy(artist.substr(0, first));
}
// Explicit collaboration credits can use the first participant as a
// review-only release-title index hint. Never split an ampersand-only duo.
inline std::string primary_artist_before_explicit_collaboration(std::string_view artist) {
    const std::string lowered = ascii_lower(artist);
    constexpr std::string_view joins[] = {" x ", " × ", " vs. ", " vs ", " versus "};
    std::size_t first = std::string_view::npos, offset = 0;
    for (const auto join : joins) {
        const auto pos = lowered.find(join);
        if (pos != std::string_view::npos &&
            (first == std::string_view::npos || pos < first)) {
            first = pos;
            offset = join.size();
        }
    }
    if (first == std::string_view::npos) return {};
    const std::string left = trim_copy(artist.substr(0, first));
    const std::string right = trim_copy(artist.substr(first + offset));
    return left.size() >= 2 && right.size() >= 2 ? left : std::string();
}
// Collection labels describe the edition, not a particular mix. Use the
// base only for guided discovery when the track independently agrees.
// Explicit queries and all comparison/tagging values retain their spelling.
inline std::string guided_collection_title(std::string_view album, std::string_view track) {
    const auto full = trim_copy(album);
    const auto lower = ascii_lower(full);
    for (std::string_view suffix : {" (the mixes)", " (mixes)", " (the remixes)", " (remixes)"}) {
        if (lower.size() <= suffix.size() ||
            lower.compare(lower.size()-suffix.size(),suffix.size(),suffix)!=0) continue;
        const auto base = trim_copy(full.substr(0,full.size()-suffix.size()));
        const auto song = ascii_lower(trim_copy(track));
        const auto key = ascii_lower(base);
        if (key.size() >= 3 && (song == key ||
            (song.find(key + " (")==0 && song.back()==')'))) return base;
    }
    return full;
}
inline std::string release_discovery_artist(std::string_view artist) {
    const std::string featured = primary_artist_before_featuring(artist);
    const std::string collaborating = primary_artist_before_explicit_collaboration(artist);
    if (!featured.empty() && !collaborating.empty())
        return featured.size() < collaborating.size() ? featured : collaborating;
    if (!featured.empty()) return featured;
    if (!collaborating.empty()) return collaborating;
    return trim_copy(artist);
}
// Only strip a *recognized, terminal* version descriptor. Preserve the
// user's exact title and version for all later track matching and tagging.
// Keep the same known descriptors across parentheses, brackets and spaced
// dashes. Named remixes/remasters are bounded; bare dash "Remix" and
// "Remaster" remain ambiguous titles rather than stripped descriptors.
inline bool recognized_terminal_version(std::string_view inner, bool bracketed) {
    constexpr std::string_view known[] = {
        "dj version", "extended mix", "extended version", "original mix",
        "radio edit", "club mix", "extended remix", "instrumental mix",
        "dub mix", "original version", "deluxe edition", "special edition",
        "radio mix", "radio version", "original edit", "extended edit",
        "album mix", "album version", "single edit", "single version",
        "vocal mix", "vocal edit", "instrumental version", "dub version",
        "club edit", "club version", "acapella", "a cappella", "remastered"
    };
    for (const auto version : known)
        if (inner == version) return true;
    if (inner.size() > 77) return false;
    const auto ends = [](std::string_view value, std::string_view suffix) {
        return value.size() > suffix.size() &&
            value.substr(value.size() - suffix.size()) == suffix;
    };
    // The pinned electronic-music corpus includes named Mix and Edit
    // descriptors, not just Remix: e.g. Howie B Main Mix and Monster Mix.
    // Keep a bare Mix/Edit/Version ambiguous; only a qualified suffix or
    // a known complete descriptor supplies version evidence.
    return (bracketed && (inner == "remix" || inner == "remaster")) ||
        ends(inner, " remix") || ends(inner, " remaster") ||
        ends(inner, " mix") || ends(inner, " edit") ||
        (inner.size() > 11 && inner.substr(0, 11) == "remastered ");
}
struct release_dash_position {
    std::size_t at = std::string_view::npos;
    std::size_t size = 0;
};
// A delimiter inside a bracketed artist disambiguation or remix credit
// is not a display-credit or terminal-version boundary. Malformed bracket
// structure is not safe evidence for stripping or splitting a title.
inline release_dash_position release_dash_boundary(std::string_view value, bool rightmost) {
    std::string closing;
    release_dash_position found;
    constexpr std::string_view separators[] = {" - ", " – ", " — "};
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char ch = value[i];
        if (ch == '(' || ch == '[') {
            closing.push_back(ch == '(' ? ')' : ']');
        } else if (ch == ')' || ch == ']') {
            if (closing.empty() || closing.back() != ch) return {};
            closing.pop_back();
        } else if (closing.empty() && (rightmost || found.at == std::string_view::npos)) {
            for (const auto sep : separators) {
                if (value.substr(i, sep.size()) == sep) {
                    found = {i, sep.size()};
                    break;
                }
            }
        }
    }
    return closing.empty() ? found : release_dash_position{};
}
// Locate the opening bracket of the complete terminal group, not a nested
// disambiguation inside a remixer's name. Limit the backward scan to the
// existing maximum descriptor size plus its delimiters.
inline std::size_t terminal_version_group(std::string_view value) {
    if (value.empty() || (value.back() != ')' && value.back() != ']'))
        return std::string_view::npos;
    std::string opening;
    for (std::size_t i = value.size(), scanned = 0; i > 0 && scanned < 79; ++scanned) {
        const char ch = value[--i];
        if (ch == ')' || ch == ']') {
            opening.push_back(ch == ')' ? '(' : '[');
        } else if (ch == '(' || ch == '[') {
            if (opening.empty() || opening.back() != ch) return std::string_view::npos;
            opening.pop_back();
            if (opening.empty())
                return i > 1 && value[i - 1] == ' ' ? i - 1 : std::string_view::npos;
        }
    }
    return std::string_view::npos;
}
inline std::string without_terminal_mix_suffix_once(std::string_view title) {
    const std::string clean = trim_copy(title);
    const std::string lower = ascii_lower(clean);
    if (lower.size() > 5 && (lower.back() == ')' || lower.back() == ']')) {
        const auto open = terminal_version_group(lower);
        if (open != std::string::npos && open > 0) {
            const std::string_view inner(lower.data() + open + 2,
                                         lower.size() - open - 3);
            if (recognized_terminal_version(inner, true))
                return trim_copy(std::string_view(clean).substr(0, open));
        }
    }
    // Preserve unrecognized subtitles (e.g. " - Live"). Only a recognized
    // terminal label may change the review-only discovery base.
    const auto boundary = release_dash_boundary(lower, true);
    if (boundary.at != std::string::npos && boundary.at > 0) {
        const auto tail = std::string_view(lower).substr(boundary.at + boundary.size);
        if (recognized_terminal_version(tail, false))
            return trim_copy(std::string_view(clean).substr(0, boundary.at));
    }
    return clean;
}

 // Treat a structured search hit as plausible only if its *release* title
 // contains the requested release title as whole words. Discogs may prefix
 // the result with artist credits or append a mix/version. This is a
 // conservative discovery gate, NOT an identity match or tag approval.
// A review-only discovery fold: normalize common Latin diacritics,
// decomposed accents and Unicode punctuation without changing stored tags,
// query bytes or release identities. Other scripts remain byte-exact.
// A release may carry stacked *recognized terminal* version labels, e.g.
// "(Extended Mix) [Remastered]". Remove at most three for discovery only;
// an unrecognized final label keeps the entire original title unchanged.
// The exact user edition remains untouched for review and matching.
inline std::string without_terminal_mix_suffix(std::string_view title) {
    std::string current = trim_copy(title);
    for (unsigned pass = 0; pass < 3; ++pass) {
        std::string next = without_terminal_mix_suffix_once(current);
        if (next == current || next.empty()) break;
        current.swap(next);
    }
    return current;
}
inline std::string fold_title_words(std::string_view text) {
    std::string out;
    auto add_word = [&](std::string_view value) {
        out.append(value.data(), value.size());
    };
    auto add_boundary = [&]() {
        if (!out.empty() && out.back() != ' ') out.push_back(' ');
    };
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        if (ch < 0x80) {
            if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                (ch >= '0' && ch <= '9')) {
                out.push_back(ch >= 'A' && ch <= 'Z'
                    ? static_cast<char>(ch - 'A' + 'a')
                    : static_cast<char>(ch));
            } else {
                add_boundary();
            }
            ++i;
            continue;
        }
        if (i + 1 < text.size()) {
            const unsigned char next = static_cast<unsigned char>(text[i + 1]);
            if (ch == 0xC2 && next == 0xA0) {
                add_boundary(); i += 2; continue; // nonbreaking space
            }
            if (ch == 0xC3) {
                std::string_view mapped;
                if ((next >= 0x80 && next <= 0x85) ||
                    (next >= 0xA0 && next <= 0xA5)) mapped = "a";
                else if (next == 0x86 || next == 0xA6) mapped = "ae";
                else if (next == 0x87 || next == 0xA7) mapped = "c";
                else if ((next >= 0x88 && next <= 0x8B) ||
                         (next >= 0xA8 && next <= 0xAB)) mapped = "e";
                else if ((next >= 0x8C && next <= 0x8F) ||
                         (next >= 0xAC && next <= 0xAF)) mapped = "i";
                else if (next == 0x90 || next == 0xB0) mapped = "d";
                else if (next == 0x91 || next == 0xB1) mapped = "n";
                else if ((next >= 0x92 && next <= 0x96) ||
                         (next >= 0xB2 && next <= 0xB6) ||
                         next == 0x98 || next == 0xB8) mapped = "o";
                else if ((next >= 0x99 && next <= 0x9C) ||
                         (next >= 0xB9 && next <= 0xBC)) mapped = "u";
                else if (next == 0x9D || next == 0xBD ||
                         next == 0xBF) mapped = "y";
                else if (next == 0x9E || next == 0xBE) mapped = "th";
                else if (next == 0x9F) mapped = "ss";
                if (!mapped.empty()) {
                    add_word(mapped); i += 2; continue;
                }
                if (next == 0x97 || next == 0xB7) {
                    add_boundary(); i += 2; continue; // multiplication/division
                }
            }
            if (ch == 0xC5 && (next == 0x92 || next == 0x93 ||
                               next == 0xB8)) {
                add_word(next == 0xB8 ? "y" : "oe");
                i += 2; continue;
            }
            // U+0300..U+036F: combining accents, not word separators.
            if ((ch == 0xCC && next >= 0x80 && next <= 0xBF) ||
                (ch == 0xCD && next >= 0x80 && next <= 0xAF)) {
                i += 2; continue;
            }
        }
        if (i + 2 < text.size() && ch == 0xE2) {
            const unsigned char second = static_cast<unsigned char>(text[i + 1]);
            const unsigned char third = static_cast<unsigned char>(text[i + 2]);
            if ((second == 0x80 && third >= 0x90 && third <= 0xAF) ||
                (second == 0x88 && third == 0x92)) {
                add_boundary(); i += 3; continue; // curly quotes/dashes/minus
            }
        }
        // Do not invent transliterations for non-Latin scripts.
        out.push_back(static_cast<char>(ch));
        ++i;
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
// Positive identity is intentionally stricter than search discovery.
// Case/outer whitespace differences in ASCII are harmless; do not strip
// punctuation, diacritics, subtitles or mix descriptors to approve a track.
// Unknown titles and lossy discovery-fold collisions (including a possibly
// unqualified base title) only veto an otherwise exact match.
class track_title_identity_index {
    struct entry {
        std::string exact;
        std::string folded;
    };
    std::vector<entry> entries_;
    bool complete_ = true;

    static bool prefix(std::string_view a, std::string_view b) {
        return a.size() < b.size() && b.compare(0, a.size(), a) == 0 && b[a.size()] == ' ';
    }

    std::size_t unique_normalized(std::string_view exact) const {
        if (!complete_ || exact.empty()) return std::string_view::npos;
        const auto folded = fold_title_words(exact);
        if (folded.empty()) return std::string_view::npos;
        std::size_t selected = std::string_view::npos;
        bool seen_fold = false;
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            const auto& candidate = entries_[i];
            if (candidate.folded != folded && !prefix(candidate.folded, folded) &&
                !prefix(folded, candidate.folded)) continue;
            if (seen_fold) return std::string_view::npos;
            seen_fold = true;
            if (candidate.exact == exact) selected = i;
        }
        return selected;
    }

public:
    explicit track_title_identity_index(const std::vector<std::string>& titles) {
        entries_.reserve(titles.size());
        for (const auto& title : titles) {
            auto exact = ascii_lower(trim_copy(title));
            auto folded = fold_title_words(exact);
            if (folded.empty()) complete_ = false;
            entries_.push_back({std::move(exact), std::move(folded)});
        }
    }

    std::size_t unique_exact(std::string_view local) const {
        return unique_normalized(ascii_lower(trim_copy(local)));
    }

    // Negative evidence only: a full local title uniquely identifies a
    // DIFFERENT release row. Exact assigned titles, absent titles, unknown
    // release titles, duplicate/prefix/fold collisions and unrelated text
    // cannot supply a veto. They cannot approve a mapping either.
    bool conflicts(std::string_view local, std::size_t assigned) const {
        if (!complete_ || assigned >= entries_.size()) return false;
        const auto exact = ascii_lower(trim_copy(local));
        if (exact.empty() || exact == entries_[assigned].exact) return false;
        const auto other = unique_normalized(exact);
        return other != std::string_view::npos && other != assigned;
    }
};

inline std::size_t unique_exact_track_title(std::string_view local,
        const std::vector<std::string>& titles) {
    return track_title_identity_index(titles).unique_exact(local);
}
// Compare complete release title fields independently of a display credit.
// The same version rule must be applied to the very title that matched,
// not to the full provider display string (which may contain artist text).
inline std::string explicit_release_version(std::string_view title) {
    const auto clean = trim_copy(title);
    const auto base = without_terminal_mix_suffix(clean);
    return fold_title_words(std::string_view(clean).substr(base.size()));
}
// Track identity has its own explicit-label grammar. Discovery must NOT
// strip these additional recording descriptors or change its search budget.
inline bool track_year_remaster(std::string_view label) {
    if (label.size() < 5 || label[4] != ' ') return false;
    for (std::size_t i = 0; i < 4; ++i)
        if (label[i] < '0' || label[i] > '9') return false;
    return label.substr(5) == "remaster" || label.substr(5) == "remastered";
}
inline bool recognized_track_version(std::string_view label, bool bracketed) {
    return recognized_terminal_version(label, bracketed) ||
        track_year_remaster(label) ||
        (bracketed && (label == "instrumental" || label == "dub" || label == "live"));
}
struct track_version_identity {
    std::string base, version;
};
inline track_version_identity explicit_track_version(std::string_view title) {
    track_version_identity result{trim_copy(title), {}};
    for (unsigned pass = 0; pass < 3; ++pass) {
        const auto lower = ascii_lower(result.base);
        std::size_t at = std::string_view::npos;
        std::string_view label;
        const auto open = terminal_version_group(lower);
        if (open != std::string_view::npos && open > 0) {
            const auto inner = std::string_view(lower).substr(open + 2, lower.size() - open - 3);
            if (recognized_track_version(inner, true)) { at = open; label = inner; }
        }
        if (at == std::string_view::npos) {
            const auto dash = release_dash_boundary(lower, true);
            if (dash.at != std::string_view::npos && dash.at > 0) {
                const auto tail = std::string_view(lower).substr(dash.at + dash.size);
                if (recognized_track_version(tail, false)) { at = dash.at; label = tail; }
            }
        }
        if (at == std::string_view::npos) break;
        auto base = trim_copy(std::string_view(result.base).substr(0, at));
        if (base.empty()) break;
        auto canonical = fold_title_words(label);
        if (canonical == "instrumental" || canonical == "dub") canonical += " mix";
        if (track_year_remaster(label)) canonical = std::string(label.substr(0,4)) + " remaster";
        result.version = canonical + (result.version.empty() ? "" : " " + result.version);
        result.base.swap(base);
    }
    return result;
}
// Negative track evidence only. Both titles must explicitly name different
// recognized versions of the same normalized base. Missing or unrelated
// titles remain outside this veto; equal versions never approve a mapping.
inline bool explicit_track_version_conflict(std::string_view file_title,
        std::string_view release_title) {
    const auto file = explicit_track_version(file_title);
    const auto release = explicit_track_version(release_title);
    if (file.version.empty() || release.version.empty() || file.version == release.version)
        return false;
    const auto& file_base = file.base;
    const auto& release_base = release.base;
    const auto folded = fold_title_words(file_base);
    if (folded.empty() || folded != fold_title_words(release_base)) return false;
    // The discovery minimum is not a track-identity requirement. For a
    // short title require exact ASCII-case-insensitive base spelling;
    // punctuation/diacritic folding alone must not supply a short-title veto.
    const auto significant = std::count_if(folded.begin(), folded.end(),
        [](char ch) { return ch != ' '; });
    return significant >= 3 || ascii_lower(file_base) == ascii_lower(release_base);
}
inline bool release_title_fields_match(std::string_view requested,
        std::string_view result, bool require_version) {
    const auto needle = fold_title_words(without_terminal_mix_suffix(requested));
    if (needle.size() < 3) return false;
    const auto candidate = fold_title_words(without_terminal_mix_suffix(result));
    if (candidate != needle) return false;
    const auto requested_version = explicit_release_version(requested);
    const auto result_version = explicit_release_version(result);
    if (!requested_version.empty() && !result_version.empty() &&
        requested_version != result_version) return false;
    return !require_version || requested_version.empty() ||
        requested_version == result_version;
}
struct release_display_credit {
    std::string_view artist;
    std::string_view title;
};
inline release_display_credit split_release_display_credit(std::string_view result) {
    // Split the ORIGINAL display string before stripping version labels.
    // Only the first delimiter is a candidate credit boundary; never match
    // an arbitrary later substring in an unrelated release title.
    const auto boundary = release_dash_boundary(result, false);
    if (boundary.at == std::string_view::npos || !boundary.at)
        return {{}, {}};
    return {result.substr(0, boundary.at), result.substr(boundary.at + boundary.size)};
}
inline bool plausible_release_title(std::string_view requested, std::string_view result) {
    if (release_title_fields_match(requested, result, false)) return true;
    const auto display = split_release_display_credit(result);
    return !display.artist.empty() && release_title_fields_match(requested, display.title, false);
}
// A title-only match under a different explicit credit is insufficient.
// Preserve a genuine complete title containing a dash; otherwise consider
// a matching title tail before interpreting the whole string as a suffix.
// All interpretations are discovery-only, never release identity evidence.
inline bool original_release_title_match(std::string_view artist,
        std::string_view title, std::string_view result, bool require_version) {
    const auto display = split_release_display_credit(result);
    if (display.artist.empty() || fold_title_words(title) == fold_title_words(result))
        return release_title_fields_match(title, result, require_version);
    const auto credited = fold_title_words(display.artist);
    const auto requested = fold_title_words(artist);
    const auto indexed_primary = release_discovery_artist(artist);
    const bool matching_credit = !credited.empty() && !requested.empty() &&
        (credited == requested ||
         (!indexed_primary.empty() && indexed_primary != trim_copy(artist) &&
          credited == fold_title_words(indexed_primary)));
    // A plausible tail owns the interpretation, even when it lacks the
    // requested explicit version. Do not retry a different parse to bypass
    // either a conflicting artist or missing version evidence.
    if (release_title_fields_match(title, display.title, false))
        return (matching_credit || credited.empty() || requested.empty()) &&
            release_title_fields_match(title, display.title, require_version);
    // If the prefix is the requested artist, do not strip the entire real
    // title (e.g. "Artist - Song Remix") into that artist's name.
    if (matching_credit) return false;
    return release_title_fields_match(title, result, require_version);
}
inline bool plausible_original_release_title(
    std::string_view artist, std::string_view title, std::string_view result) {
    return original_release_title_match(artist, title, result, false);
}

template <typename Children, typename ChildTitle>
inline bool plausible_original_release_group_title(
    std::string_view artist, std::string_view title,
    std::string_view master_title, const Children& children,
    ChildTitle title_of) {
    if (plausible_original_release_title(artist, title, master_title))
        return true;
    for (const auto& child : children)
        if (plausible_original_release_title(artist, title, title_of(child)))
            return true;
    return false;
}



 // A database-search release can be grouped under a differently titled
 // master. The requested title may match a child version even when the
 // master title is a compilation or unrelated parent title. Suppressing
 // fallback based on the master alone would miss a usable original hit.
 // This remains a discovery heuristic, never a release identity approval.
template <typename Children, typename ChildTitle>
inline bool plausible_release_group_title(
    std::string_view requested, std::string_view master_title,
    const Children& children, ChildTitle title_of) {
    if (plausible_release_title(requested, master_title)) return true;
    for (const auto& child : children)
        if (plausible_release_title(requested, title_of(child))) return true;
    return false;
}

// A plausible original result is useful for review, but cannot end the
// optional search for an explicitly named mix unless the concrete release
// itself carries that version. A master is not a particular edition.
// Retain legacy title plausibility for unqualified queries.
inline bool sufficient_original_release_title(std::string_view artist,
        std::string_view title, std::string_view result) {
    return original_release_title_match(artist, title, result, true);
}

// Presentation only. Never return an edition ID, mutate tags or resolve a tie
// based on API order. Unknown versions rank below explicit agreement.
inline int discovery_priority(std::string_view artist, std::string_view title,
                              std::string_view result) {
    const auto wanted = fold_title_words(title);
    if (wanted.empty() || result.empty()) return 0;
    const auto display = split_release_display_credit(result);
    const bool whole = wanted == fold_title_words(result);
    const auto expected_credit = fold_title_words(artist);
    auto prefix = whole ? std::string{} : fold_title_words(display.artist);
    std::string indexed_credit;
    if (!prefix.empty() && !expected_credit.empty() && prefix != expected_credit)
        indexed_credit = fold_title_words(release_discovery_artist(artist));
    // The same first-dash ambiguity handled by original_release_title_match
    // also matters to ordering. A real hyphenated title with a missing or
    // different terminal version must not be interpreted as a foreign
    // artist merely because the unstripped titles differ. A plausible
    // title tail, or a known requested/primary credit prefix, retains
    // the existing credit interpretation. The extra path is intentionally
    // limited to an actual delimiter inside the requested BASE title
    // (not a punctuation-folded title or the terminal version delimiter).
    // This is REVIEW ranking only.
    if (!whole && !display.artist.empty() && !prefix.empty() &&
        prefix != expected_credit && prefix != indexed_credit &&
        (title.find(" - ")!=std::string_view::npos ||
         title.find(" – ")!=std::string_view::npos ||
         title.find(" — ")!=std::string_view::npos)) {
        const auto unversioned = without_terminal_mix_suffix(title);
        if (release_dash_boundary(unversioned,false).at!=std::string_view::npos) {
            const auto base=fold_title_words(unversioned);
            if (base.size()>=3 &&
                base==fold_title_words(without_terminal_mix_suffix(result)) &&
                base!=fold_title_words(without_terminal_mix_suffix(display.title))) {
                // In this branch the full normalized title is not exact,
                // the base is exact and there is no credited-prefix bonus.
                // Reuse the already computed base rather than folding it
                // again through release_title_fields_match.
                if (explicit_track_version_conflict(title,result)) return -1;
                const auto requested=explicit_release_version(title);
                const auto observed=explicit_release_version(result);
                if (requested.empty() || observed.empty() || requested==observed)
                    return 8;
            }
        }
    }
    const auto candidate = whole || display.artist.empty() ? result : display.title;
    if (whole) prefix.clear();
    const auto& actual_credit = prefix;
    const bool same_credit = !expected_credit.empty() && actual_credit == expected_credit;
    if (!actual_credit.empty() && !expected_credit.empty() && !same_credit &&
        actual_credit != indexed_credit) return 0;
    if (explicit_track_version_conflict(title, candidate)) return -1;
    const int credit = same_credit ? 2 : 0;
    if (wanted == fold_title_words(candidate)) return 12 + credit;
    const auto base = fold_title_words(without_terminal_mix_suffix(title));
    if (!base.empty() && base == fold_title_words(without_terminal_mix_suffix(candidate)))
        return 8 + credit;
    return sufficient_original_release_title(artist,title,result) ? 4 + credit : 0;
}

// A separate mix tag is negative evidence only. A named remixer alone is
// not an explicit version. Do not silently substitute another named mix.
inline bool separate_version_conflict(std::string_view local_title,
        std::string_view label, std::string_view remote_title) {
    const auto local = explicit_track_version(local_title);
    const auto remote = explicit_track_version(remote_title);
    const auto hint = ascii_lower(trim_copy(label));
    if (hint.empty() || hint.size() > 160 || !recognized_track_version(hint,true)) return false;
    const auto base = fold_title_words(local.base);
    if (base.empty() || base != fold_title_words(remote.base)) return false;
    const auto hinted = explicit_track_version("Title (" + hint + ")").version;
    return !hinted.empty() && ((!local.version.empty() && local.version != hinted) ||
                               remote.version != hinted);
}

template <typename Children, typename ChildTitle>
inline bool sufficient_original_release_group_title(std::string_view artist,
        std::string_view title, std::string_view master_title,
        const Children& children, ChildTitle title_of) {
    if (explicit_release_version(title).empty() &&
        sufficient_original_release_title(artist, title, master_title)) return true;
    for (const auto& child : children)
        if (sufficient_original_release_title(artist, title, title_of(child))) return true;
    return false;
}

struct fallback_candidate {
    std::string label;
    std::string q;
    std::string title;
    // Optional, stricter Discogs release-only path. Never combine with q or
    // the broad title filter: values always come from separate UTF-8 fields.
    std::string artist_filter{};
    std::string release_title_filter{};
};

// Build URL parameters from *separate values*, never by parsing a string
// containing untrusted artist/title metadata as a query-field expression.
// UTF-8 bytes are percent encoded directly; only fixed field names form
// parameter delimiters. Preserve the previous exact quoted-q semantics.
inline std::string percent_encode_search_value(std::string_view value) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(value.size() * 3);
    for (unsigned char ch : value) {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
            ch == '.' || ch == '~') {
            encoded.push_back(static_cast<char>(ch));
        } else {
            encoded.push_back('%');
            encoded.push_back(hex[ch >> 4]);
            encoded.push_back(hex[ch & 15]);
        }
    }
    return encoded;
}
inline std::string encode_fallback_query(const fallback_candidate& candidate) {
    if (!candidate.artist_filter.empty()) {
        if (!candidate.q.empty() || !candidate.title.empty() ||
            candidate.release_title_filter.empty()) return {};
        return "artist=" + percent_encode_search_value(candidate.artist_filter) +
            "&release_title=" +
            percent_encode_search_value(candidate.release_title_filter) +
            "&type=release";
    }
    if (candidate.q.empty() || !candidate.release_title_filter.empty()) return {};
    std::string quoted_q;
    quoted_q.reserve(candidate.q.size() + 2);
    quoted_q.push_back('"');
    quoted_q.append(candidate.q);
    quoted_q.push_back('"');
    std::string params = "q=" + percent_encode_search_value(quoted_q);
    if (!candidate.title.empty()) {
        params += "&title=";
        params += percent_encode_search_value(candidate.title);
    }
    return params;
}
// At most three bounded fallback *queries*, after an empty original
// search or one with no plausible release-title match: a dedicated artist +
// release_title lookup, an optional partner/title hint, and broad discovery.
// Count UTF-8 start bytes, so a single multibyte symbol cannot trigger
// three extra searches. The user's original query is never filtered.
inline bool substantive_hint(std::string_view text) noexcept {
    unsigned count = 0;
    unsigned multibyte = 0;
    for (unsigned char ch : text) {
        if ((ch & 0xc0) == 0x80) continue;
        if (ch >= 0xc2) ++multibyte;
        if (++count == 3) return true;
    }
    // Preserve compact two-character titles such as Japanese place names.
    return multibyte == 2;
}
// Flattened multi-value ARTIST credits may be joined with semicolons or
// commas by tag readers. They are only discovery hints, NEVER normalized tags,
// matching identity or automatic edition consent.
inline std::string lead_list_credit(std::string_view artist) {
    const auto value = trim_copy(artist);
    auto marker = value.find(';');
    char sep = ';';
    if (marker == std::string::npos) {
        marker = value.find(", ");
        sep = ',';
        if (marker == std::string::npos ||
            (value.find(", ", marker + 2) == std::string::npos &&
             value.find(" & ", marker + 2) == std::string::npos)) return {};
    }
    if (marker == std::string::npos) return {};
    const auto first = trim_copy(std::string_view(value).substr(0, marker));
    if (first.size() < 2) return {};
    // Empty/list-control fragments cannot justify a partial query.
    std::size_t count = 0, pos = 0;
    for (;;) {
        const auto next = value.find(sep, pos);
        const auto part = trim_copy(std::string_view(value).substr(pos, next == std::string::npos ? next : next-pos));
        if (part.size() < 2 || ++count > 16) return {};
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return count >= 2 ? first : std::string{};
}
// A sample/compilation search may have no release artist: the actual
// performer is carried in credit=. Use it ONLY for optional discovery.
// The original query/edition identity and preselection must stay unchanged.
inline std::string fallback_discovery_credit(std::string_view artist,std::string_view credit) {
    auto value=trim_copy(artist);
    return value.empty()?trim_copy(credit):value;
}
inline bool valid_metadata_credit(std::string_view credit) {
    const auto value=trim_copy(credit);
    return value.size()>=2 && value.size()<=512 &&
        std::none_of(value.begin(),value.end(),[](unsigned char ch){return ch<0x20||ch==0x7f;});
}
// Explicit tag cardinality, rather than punctuation, distinguishes a real
// two-value ARTIST from an indivisible name such as "Earth, Wind & Fire".
// Bind the hint to the exact original formatted query; edited queries or
// invalid/duplicate raw values cannot borrow stale metadata evidence.
inline std::string verified_multivalue_lead(std::string_view query_credit,
        std::string_view formatted_artist,const std::vector<std::string>& values) {
    const auto expected=trim_copy(query_credit);
    if(expected.empty()||expected!=trim_copy(formatted_artist)||values.size()<2||values.size()>16)
        return {};
    std::vector<std::string> seen;
    for(const auto& raw:values) {
        const auto value=trim_copy(raw);
        if(!valid_metadata_credit(value))return {};
        const auto folded=ascii_lower(value);
        if(std::find(seen.begin(),seen.end(),folded)!=seen.end())return {};
        seen.push_back(folded);
    }
    const auto lead=trim_copy(values.front());
    // Ensure the first actual value is visible in the exact formatted
    // credit prefix, not merely in another tag or substituted titleformat.
    if(expected.size()<=lead.size()||expected.compare(0,lead.size(),lead)!=0)
        return {};
    const auto rest=std::string_view(expected).substr(lead.size());
    if(rest.substr(0,2)!=", "&&rest.substr(0,2)!="; "&&rest.substr(0,3)!=" & ")
        return {};
    return lead;
}
inline bool verified_single_artist_name(std::string_view query_credit,
        std::string_view formatted_artist,const std::vector<std::string>& values) {
    return values.size()==1&&valid_metadata_credit(values.front())&&
        trim_copy(query_credit)==trim_copy(formatted_artist)&&
        trim_copy(query_credit)==trim_copy(values.front());
}
inline bool single_comma_ampersand_name(std::string_view value) {
    const auto comma=value.find(", ");
    return comma!=std::string_view::npos&&value.find(", ",comma+2)==std::string_view::npos&&
        value.find(" & ",comma+2)!=std::string_view::npos&&value.find(';')==std::string_view::npos;
}
// All remain review-only.
// No unqualified short/empty title or broad artist-only search.
inline std::vector<fallback_candidate> build_fallback_plan(
    std::string_view artist, std::string_view title, std::string_view track,
    std::string_view verified_lead = {}, bool verified_single = false) {
    std::vector<fallback_candidate> plan;
    const std::string initial_artist = trim_copy(artist);
    const std::string requested_title = trim_copy(title);
    const std::string requested_track = trim_copy(track);
    if (initial_artist.empty() || (requested_title.empty() && requested_track.empty()))
        return plan;
    // A short release title (e.g. "EP") cannot anchor a useful fallback.
    // Prefer a substantive track title in that case, but NEVER feed it into
    // Discogs' release-title filter: track and release titles are not the same.
    const bool using_track_title = !substantive_hint(requested_title);
    const std::string key = using_track_title ? requested_track : requested_title;
    if (!substantive_hint(key)) return plan;
    const std::string partner = trailing_collaborator(initial_artist);
    if (!using_track_title) {
        // The dedicated release_title index is distinct from the original
        // title query and broad q index. Try it for single-artist misses as
        // well as featuring/x/×/vs credits; keep full source metadata.
        // A track title must never masquerade as a release_title.
        const std::string indexed_artist = release_discovery_artist(initial_artist);
        // The exact full-credit search has already been attempted. For
        // a flattened list, use its first unambiguous listed credit as
        // the scoped review-only hint, leaving budget for title discovery.
        const auto lead = valid_metadata_credit(verified_lead)
            ? trim_copy(verified_lead)
            : (verified_single&&single_comma_ampersand_name(indexed_artist)
                ? std::string{} : lead_list_credit(indexed_artist));
        if (!lead.empty())
            plan.push_back({"lead credit and release title (review required)", "", "", lead, key});
        else if (indexed_artist.size() >= 2)
            plan.push_back({"artist and release title (review required)",
                "", "", indexed_artist, key});
    }
    // When the requested edition/remix is indexed only under the base
    // release title, a second *artist-scoped release-only* query is much
    // more precise than the broad q index. Preserve the exact version as
    // the first request and retain broad discovery as the final request.
    // A collaboration already uses its three distinct phases, so do not
    // displace its partner/title query or exceed the provider budget.
    const std::string broad = without_terminal_mix_suffix(key);
    if (!using_track_title && partner.empty() && substantive_hint(broad) &&
        broad != key && !plan.empty()) {
        plan.push_back({"artist and base release title (review required)",
            "", "", plan.front().artist_filter, broad});
    }
    if (!using_track_title && !partner.empty() && partner != initial_artist)
        plan.push_back({"collaboration partner and title", partner, key});
    // Deliberately broaden to a review-only Discogs 'q', keeping the exact
    // structured query untouched. A track title must not masquerade as the
    // release title; only the broad text index is queried in that case.
    // Even when the partner text equals the title, these are two *different*
    // Discogs queries: q=partner&title=title versus q=title. Omitting the
    // broad request hides relevant releases after an empty partner search.
    if (substantive_hint(broad)) {
        plan.push_back({using_track_title ? "track-title discovery (review required)"
                                          : "title-only discovery (review required)", broad, ""});
        // A Unicode-normalized spelling is a distinct, review-only search
        // hint, not a replacement for the exact UTF-8 query. Never exceed
        // the three-request provider budget or transliterate other scripts.
        const bool non_ascii = std::any_of(broad.begin(), broad.end(),
            [](unsigned char ch) { return ch >= 0x80; });
        if (non_ascii && plan.size() < 3) {
            const std::string folded = fold_title_words(broad);
            if (substantive_hint(folded) && folded != ascii_lower(broad))
                plan.push_back({"unicode-folded title discovery (review required)",
                                folded, ""});
        }
    }
    return plan;
}

// Every planned review-only phase gets a chance to contribute results. A
// nonempty guest/title response may contain only unrelated releases, so it
// must not suppress the subsequent broad-title phase. The budget is capped
// independently of the planner; a provider limit/error still stops requests.
class fallback_query_budget {
public:
    explicit fallback_query_budget(std::size_t planned) noexcept
        : remaining_(planned < std::size_t{3} ? planned : std::size_t{3}) {}
    bool begin() noexcept {
        if (stopped_ || remaining_ == 0) return false;
        --remaining_;
        return true;
    }
    void observe(bool has_parsed_candidates) noexcept {
        saw_candidates_ = saw_candidates_ || has_parsed_candidates;
    }
    void stop() noexcept { stopped_ = true; }
    bool has_candidates() const noexcept { return saw_candidates_; }
    bool can_continue() const noexcept { return !stopped_ && remaining_ != 0; }
private:
    std::size_t remaining_;
    bool saw_candidates_ = false;
    bool stopped_ = false;
};

// Ported from master 16c71bb: an unavailable search is not an empty success.
// Existing exact/review provenance is deliberately not changed by this gate.
struct optional_fallback_outcome {
    bool failed = false;
    void record_failure() noexcept { failed = true; }
    bool requires_error(std::size_t completed_candidate_count) const noexcept {
        return failed && completed_candidate_count == 0;
    }
};

// Identity is type + numerical Discogs ID, not title, role or search source.
// Release and master with the same numerical ID are different objects.
inline bool already_seen_release_id(
    std::vector<std::string>& seen_ids, std::string_view id) {
    if (id.empty()) return true;
    const std::string candidate(id);
    if (std::find(seen_ids.begin(), seen_ids.end(), candidate) != seen_ids.end())
        return true;
    seen_ids.push_back(candidate);
    return false;
}
} // namespace discogger_search
