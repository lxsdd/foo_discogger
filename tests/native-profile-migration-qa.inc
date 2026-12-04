// Included ONLY by the existing DISCOGGER_RUNNER_MEDIA_QA command source.
// This exercises the real SDK config lists and original CConf::load in a
// disposable profile, not a second implementation of configuration migration.
#include "conf.h"
#include "tags.h"
#include "utils_path.h"
#include <algorithm>
#include <stdexcept>
#include <cstring>
#include <utility>

extern cfg_objList<conf_bool_entry> cfg_bool_entries;
extern cfg_objList<conf_int_entry> cfg_int_entries;
extern cfg_objList<conf_string_entry> cfg_string_entries;

namespace {
void profile_qa_require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class T> bool profile_qa_value_equal(const T& a, const T& b) { return a == b; }
inline bool profile_qa_value_equal(const pfc::string8& a, const pfc::string8& b) {
    return std::strcmp(a.get_ptr(), b.get_ptr()) == 0;
}
template<class List, class Entries>
void profile_qa_store(List& list, Entries entries) { list.set(std::move(entries)); }

template<class Entries>
bool profile_qa_equal(const Entries& a, const Entries& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) {
        return x.id == y.id && profile_qa_value_equal(x.value, y.value);
    });
}

template<class Entries, class Value>
void profile_qa_set(Entries& entries, int id, const Value& value) {
    auto found = std::find_if(entries.begin(), entries.end(), [id](const auto& row) { return row.id == id; });
    profile_qa_require(found != entries.end(), "missing required profile fixture ID");
    found->value = value;
}

template<class Entries>
void profile_qa_remove(Entries& entries, int id) {
    auto found = std::find_if(entries.begin(), entries.end(), [id](const auto& row) { return row.id == id; });
    profile_qa_require(found != entries.end(), "missing optional profile fixture ID");
    entries.erase(found);
}

void run_native_profile_migration_qa() {
    namespace fs = std::filesystem;
    const char* github = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* directory = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    profile_qa_require(github && std::string(github) == "true" && runner && directory,
        "profile migration QA requires ephemeral GitHub runner");
    for (const char* name : {"DISCOGS_OAUTH_CONSUMER_KEY", "DISCOGS_OAUTH_CONSUMER_SECRET",
        "DISCOGS_OAUTH_ACCESS_TOKEN", "DISCOGS_OAUTH_TOKEN_SECRET"}) {
        const char* value = std::getenv(name);
        profile_qa_require(!value || !*value, "profile migration QA must not inherit live credentials");
    }
    const auto root = fs::canonical(fs::u8path(runner));
    const auto folder = fs::canonical(fs::u8path(directory));
    const auto profile = fs::canonical(fs::u8path(profile_path("configuration").c_str()));
    const auto prefix = folder.native() + fs::path::preferred_separator;
    profile_qa_require(_wcsicmp(folder.parent_path().c_str(), root.c_str()) == 0 &&
        folder.filename().native().rfind(L"discogger-gui-", 0) == 0 &&
        profile.native().size() > prefix.size() &&
        _wcsnicmp(profile.c_str(), prefix.c_str(), prefix.size()) == 0,
        "profile migration QA refused non-disposable configuration");
    const auto marker = folder / "qa-native-profile-migration.txt";
    profile_qa_require(!fs::exists(marker), "stale profile migration evidence");

    const auto saved_bool = cfg_bool_entries.get();
    const auto saved_int = cfg_int_entries.get();
    const auto saved_string = cfg_string_entries.get();
    const auto saved_mappings = cfg_tag_mappings.get();
    profile_qa_require(saved_bool.size() == 27 && saved_int.size() == 56 && saved_string.size() == 20 &&
        !saved_mappings.empty(), "unexpected initialized profile fixture");
    auto restore = [&]() {
        profile_qa_store(cfg_bool_entries, saved_bool);
        profile_qa_store(cfg_int_entries, saved_int);
        profile_qa_store(cfg_string_entries, saved_string);
        profile_qa_store(cfg_tag_mappings, saved_mappings);
    };
    auto b = saved_bool;
    auto i = saved_int;
    auto s = saved_string;
    const pfc::string8 format("%RELEASE_YEAR% / %RELEASE_COUNTRY%");
    const pfc::string8 fields("ARTIST;GENRE;QA_CUSTOM_FIELD");
    profile_qa_set(b, CFG_ENABLE_AUTOSEARCH, false);
    profile_qa_set(i, CFG_DISK_CACHE_EXP, 17);
    profile_qa_set(i, CFG_ARTIST_RELEASE_CACHE_HOURS, 72);
    profile_qa_set(i, CFG_HISTORY_MAX_ITEMS, 65543);
    profile_qa_set(s, CFG_STATUS_BAR_FORMATTING, format);
    profile_qa_set(s, CFG_MULTIVALUE_FIELDS, fields);
    std::reverse(b.begin(), b.end());
    std::reverse(i.begin(), i.end());
    std::reverse(s.begin(), s.end());
    auto stage = [&](const auto& ints) {
        profile_qa_store(cfg_bool_entries, b);
        profile_qa_store(cfg_int_entries, ints);
        profile_qa_store(cfg_string_entries, s);
    };
    auto mappings = saved_mappings;
    tag_mapping_entry custom(pfc::createGUID(), "QA_CUSTOM_FIELD", true, false,
        false, false, false, "%RELEASE_YEAR% / %RELEASE_COUNTRY%");
    mappings.push_back(custom);
    auto verify_mappings = [&]() {
        auto actual = cfg_tag_mappings.get();
        profile_qa_require(actual.size() == mappings.size(), "tag mapping count changed");
        for (std::size_t n = 0; n < actual.size(); ++n)
            profile_qa_require(actual[n].equals(mappings[n]), "tag mapping content or identity changed");
    };
    try {
        profile_qa_store(cfg_tag_mappings, mappings);
        // Four combinations reproduce the real current, historical short/full,
        // and interrupted optional-field layouts, without a second DLL.
        for (unsigned missing = 0; missing < 4; ++missing) {
            auto input = i;
            if (missing & 1u) profile_qa_remove(input, CFG_DISK_CACHE_EXP);
            if (missing & 2u) profile_qa_remove(input, CFG_ARTIST_RELEASE_CACHE_HOURS);
            auto expected = input;
            CConf defaults;
            if (missing & 1u) expected.push_back(make_conf_entry(CFG_DISK_CACHE_EXP, defaults.disk_cache_exp));
            if (missing & 2u) expected.push_back(make_conf_entry(CFG_ARTIST_RELEASE_CACHE_HOURS, defaults.artist_release_cache_hours));
            stage(input);
            CConf probe;
            profile_qa_require(probe.load(), "recognized recent native configuration rejected");
            profile_qa_require(!probe.enable_autosearch && probe.history_enabled_max == 65543 &&
                probe.disk_cache_exp == ((missing & 1u) ? defaults.disk_cache_exp : 17) &&
                probe.artist_release_cache_hours == ((missing & 2u) ? defaults.artist_release_cache_hours : 72) &&
                profile_qa_value_equal(probe.multivalue_fields, fields) &&
                profile_qa_value_equal(pfc::string8(static_cast<const char*>(probe.release_status_bar_info_format_string)), format),
                "native CConf fields not preserved");
            profile_qa_require(profile_qa_equal(cfg_bool_entries.get(), b) &&
                profile_qa_equal(cfg_int_entries.get(), expected) &&
                profile_qa_equal(cfg_string_entries.get(), s), "native persisted configuration changed unexpectedly");
            profile_qa_require(probe.load() && profile_qa_equal(cfg_int_entries.get(), expected),
                "native repeated migration not idempotent");
            verify_mappings();
        }
        auto reject = [&](const auto& input) {
            stage(input);
            CConf probe;
            profile_qa_require(!probe.load(), "ambiguous native configuration accepted");
            profile_qa_require(profile_qa_equal(cfg_bool_entries.get(), b) &&
                profile_qa_equal(cfg_int_entries.get(), input) && profile_qa_equal(cfg_string_entries.get(), s),
                "rejected native profile was modified");
            verify_mappings();
        };
        auto invalid = i;
        profile_qa_remove(invalid, CFG_DISK_CACHE_EXP);
        invalid.push_back(invalid.front());
        reject(invalid);
        invalid = i;
        profile_qa_remove(invalid, CFG_ARTIST_RELEASE_CACHE_HOURS);
        invalid.push_back(make_conf_entry(99999, 123));
        reject(invalid);
        invalid = i;
        profile_qa_remove(invalid, CFG_QUERY_MAX);
        reject(invalid);
        invalid = i;
        invalid.push_back(make_conf_entry(99999, 123));
        reject(invalid);
        restore();
    } catch (...) {
        restore();
        throw;
    }
    profile_qa_require(profile_qa_equal(cfg_bool_entries.get(), saved_bool) &&
        profile_qa_equal(cfg_int_entries.get(), saved_int) && profile_qa_equal(cfg_string_entries.get(), saved_string),
        "original synthetic profile not restored");
    auto restored_mappings = cfg_tag_mappings.get();
    profile_qa_require(restored_mappings.size() == saved_mappings.size(), "original mapping count not restored");
    for (std::size_t n = 0; n < restored_mappings.size(); ++n)
        profile_qa_require(restored_mappings[n].equals(saved_mappings[n]), "original mapping not restored");
    std::ofstream out(marker);
    profile_qa_require(static_cast<bool>(out), "cannot write profile migration evidence");
    out << "DISCOGGER_NATIVE_PROFILE_MIGRATION_QA=PASS\nNATIVE_CONFIG_LAYOUTS=4\nNATIVE_REJECTIONS=4\nTAG_MAPPINGS_UNCHANGED=PASS\nSYNTHETIC_PROFILE_RESTORED=PASS\n";
    out.flush();
    profile_qa_require(static_cast<bool>(out), "cannot flush profile migration evidence");
}
} // namespace
