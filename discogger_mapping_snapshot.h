#pragma once
// Own mappings while tag results retain pointers to their entries.
// Taking a detached cfg_objList snapshot prevents pointers into ephemeral config data.
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>
#include <array>
#include <map>
#include <string>
#include <string_view>

namespace discogger_mapping {
inline constexpr std::size_t max_import_bytes = 8 * 1024 * 1024;
inline constexpr std::size_t max_import_rows = 4096;
inline constexpr std::size_t max_mapping_name = 1024;
inline constexpr std::size_t max_mapping_script = 256 * 1024;

inline bool valid_mapping_name(std::string_view name) {
    if (name.empty() || name.size() > max_mapping_name) return false;
    bool content = false;
    for (unsigned char ch : name) {
        if (ch < 32 || ch == 127) return false;
        if (ch != ' ') content = true;
    }
    return content;
}
inline bool mapping_guid_shape(std::string_view value) {
    if (value.size() != 36) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const auto c = value[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                     (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}
// Legacy .tm uses the original SDK formatter: LE uint32 byte-length
// strings, five byte booleans, then the script. Validate the entire framing
// before passing any field into the native mapping model.
struct legacy_mapping_row {
    std::string guid, name, script;
    std::array<bool, 5> flags{};
};
inline bool parse_legacy_mapping_rows(std::string_view bytes,
                                     std::vector<legacy_mapping_row>& output) {
    if (bytes.empty() || bytes.size() > max_import_bytes) return false;
    std::size_t pos = 0;
    auto read_string = [&](std::string& value, std::size_t limit) {
        if (bytes.size() - pos < 4) return false;
        std::size_t length = 0;
        for (unsigned i = 0; i < 4; ++i)
            length |= static_cast<std::size_t>(static_cast<unsigned char>(bytes[pos++])) << (8 * i);
        if (length > limit || length > bytes.size() - pos) return false;
        auto raw = bytes.substr(pos, length);
        if (raw.find('\0') != std::string_view::npos) return false;
        value.assign(raw);
        pos += length;
        return true;
    };
    std::vector<legacy_mapping_row> staged;
    while (pos < bytes.size()) {
        if (staged.size() == max_import_rows) return false;
        legacy_mapping_row row;
        std::string first;
        if (!read_string(first, max_mapping_name) || first.empty()) return false;
        if (mapping_guid_shape(first)) {
            row.guid = std::move(first);
            if (!read_string(row.name, max_mapping_name)) return false;
        } else {
            // Old pre-GUID rows have a tag name in the first string.
            // A GUID-like but malformed identity is never a legacy name.
            if (first.size() == 36 && first[8] == '-' && first[13] == '-' &&
                first[18] == '-' && first[23] == '-') return false;
            row.name = std::move(first);
        }
        if (!valid_mapping_name(row.name) || bytes.size() - pos < row.flags.size())
            return false;
        for (auto& flag : row.flags) {
            unsigned char b = bytes[pos++];
            if (b > 1) return false;
            flag = b != 0;
        }
        if (!read_string(row.script, max_mapping_script)) return false;
        staged.push_back(std::move(row));
    }
    if (staged.empty()) return false;
    output.swap(staged);
    return true;
}
// Explicit import format: modern text and historical framed binary are
// disjoint. Only an unmistakable bounded first string can select legacy.
inline bool has_legacy_mapping_prefix(std::string_view bytes) {
    if (bytes.size() < 5) return false;
    if (bytes[2] != 0 || bytes[3] != 0) return false;
    const auto length = static_cast<unsigned char>(bytes[0]) |
        (static_cast<unsigned>(static_cast<unsigned char>(bytes[1])) << 8);
    return length > 0 && length <= max_mapping_name && length <= bytes.size() - 4;
}
// Build complete replacement/append separately. Duplicate input IDs and
// conflicting existing IDs reject the whole operation; exact repeats during
// append are no-ops. The caller publishes only a completed list.
template<class Entry, class Key, class Equal>
bool stage_import(const std::vector<Entry>& existing, const std::vector<Entry>& incoming,
                  bool append, Key key, Equal equal, std::vector<Entry>& output) {
    if (incoming.empty() || incoming.size() > max_import_rows ||
        (append && existing.size() > max_import_rows)) return false;
    std::map<std::string, std::size_t> current, seen;
    std::vector<Entry> staged;
    if (append) {
        staged = existing;
        for (std::size_t i = 0; i < existing.size(); ++i) {
            auto id = key(existing[i]);
            if (id.empty() || !current.emplace(id, i).second) return false;
        }
    }
    for (std::size_t i = 0; i < incoming.size(); ++i) {
        auto id = key(incoming[i]);
        if (id.empty() || !seen.emplace(id, i).second) return false;
        const auto previous = current.find(id);
        if (previous != current.end()) {
            if (!equal(staged[previous->second], incoming[i])) return false;
            continue;
        }
        if (staged.size() == max_import_rows) return false;
        staged.push_back(incoming[i]);
    }
    output.swap(staged);
    return true;
}

template<class Entry>
class owned_snapshot {
    // Every generation is immutable. A result/draft may outlive TagWriter's
    // current snapshot, so provide an aliasing owner for the exact entry.
    std::shared_ptr<const std::vector<Entry>> entries_ =
        std::make_shared<const std::vector<Entry>>();
    void publish(std::vector<Entry> replacement) {
        auto next = std::make_shared<const std::vector<Entry>>(std::move(replacement));
        entries_.swap(next);
    }
public:
    template<class Config>
    void from_config(Config& config) {
        publish(config.get());
    }
    template<class List>
    void from_list(const List& mappings) {
        std::vector<Entry> replacement;
        replacement.reserve(mappings.get_count());
        for (std::size_t i = 0; i < mappings.get_count(); ++i) {
            replacement.push_back(mappings.get_item_ref(i));
        }
        publish(std::move(replacement));
    }
    std::size_t size() const noexcept { return entries_->size(); }
    const Entry& at(std::size_t index) const { return entries_->at(index); }
    std::shared_ptr<const Entry> share_at(std::size_t index) const {
        return std::shared_ptr<const Entry>(entries_, &entries_->at(index));
    }
};
} // namespace discogger_mapping
