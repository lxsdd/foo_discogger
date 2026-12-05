// Included ONLY by the existing DISCOGGER_RUNNER_MEDIA_QA command source.
// This exercises the real SDK config lists and original CConf::load in a
// disposable profile, not a second implementation of configuration migration.
#include "conf.h"
#include "tags.h"
#include "tag_mappings_dialog.h"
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
    // The production import staging path uses real native mapping objects.
    // All fixture bytes live inside this disposable runner directory.
    {
        const auto json_path = folder / "qa-tag-mapping-import.tm";
        const auto binary_path = folder / "qa-tag-mapping-legacy.tm";
        const auto guid = std::string(pfc::print_guid(custom.guid_tag).c_str());
        const auto make_json = [&](const std::string& name, const std::string& id) {
            return std::string("{\"guid\":\"") + id + "\",\"name\":\"" + name +
                "\",\"script\":\"%RELEASE_YEAR% / %RELEASE_COUNTRY%\",\"write\":\"1\",\"update\":\"0\"," +
                "\"freeze write\":\"0\",\"freeze update\":\"0\",\"freeze name\":\"0\",\"multivalue\":\"0\"}";
        };
        const auto row = make_json("QA_CUSTOM_FIELD", guid);
        tag_mapping_list_type existing;
        existing.add_item(custom);
        auto output = std::make_unique<tag_mapping_list_type>();
        output->add_item(custom);
        auto* original_output = output.get();
        const auto write_json = [&](const std::string& data) {
            std::ofstream out(json_path, std::ios::binary | std::ios::trunc);
            out.write(data.data(), data.size());
            profile_qa_require(static_cast<bool>(out), "mapping fixture write failed");
        };
        for (const auto& bad : {std::string("[]"), std::string("{}"), "[" + row + ",null]",
                "[" + row + "," + row + "]", "[" + row,
                "[" + make_json("QA_CUSTOM_FIELD", "00000000-0000-0000-0000-000000000000") + "]",
                "[" + make_json("", guid) + "]", "[{\"guid\":\"" + guid + "\",\"name\":\"QA_CUSTOM_FIELD\"}]",
                "[" + row.substr(0, row.size()-1) + ",\"write\":\"0\"}]"}) {
            write_json(bad);
            profile_qa_require(!CTagMappingDialog::StageMappingImport(json_path, existing, false, output) &&
                output.get() == original_output && output->get_count() == 1 &&
                output->get_item(0).equals(custom) && existing.get_item(0).equals(custom),
                "rejected native mapping import changed prior output");
        }
        write_json("[" + make_json("CONFLICT", guid) + "]");
        profile_qa_require(!CTagMappingDialog::StageMappingImport(json_path, existing, true, output) &&
            output.get() == original_output, "conflicting append replaced existing mapping");
        write_json("[" + row + "]");
        profile_qa_require(CTagMappingDialog::StageMappingImport(json_path, existing, true, output) &&
            output->get_count() == 1 && output->get_item(0).equals(custom), "identical native append was not a no-op");
        const auto another = std::string(pfc::print_guid(pfc::createGUID()).c_str());
        write_json("[" + make_json("QA_SECOND", another) + "]");
        profile_qa_require(CTagMappingDialog::StageMappingImport(json_path, existing, true, output) &&
            output->get_count() == 2 && output->get_item(0).equals(custom) &&
            output->get_item(1).tag_name.equals("QA_SECOND"), "native append did not preserve existing mapping");
        profile_qa_require(CTagMappingDialog::StageMappingImport(json_path, existing, false, output) &&
            output->get_count() == 1 && output->get_item(0).tag_name.equals("QA_SECOND"),
            "native replacement did not publish complete mapping");
        // Verify the legacy framing against bytes emitted by the actual SDK
        // serializer and original tag_mapping_entry stream overload.
        {
            service_ptr_t<file> stream;
            abort_callback_impl abort;
            // SDK paths use char UTF-8 bytes, not C++20 char8_t pointers.
            const auto units = binary_path.u8string();
            const std::string utf8path(units.begin(), units.end());
            const std::string path = "file://" + utf8path;
            foobar2000_io::filesystem::g_open(stream, path.c_str(), foobar2000_io::filesystem::open_mode_write_new, abort);
            stream_writer_formatter<false> writer(*stream.get_ptr(), abort);
            writer << custom;
        }
        profile_qa_require(CTagMappingDialog::StageMappingImport(binary_path, existing, false, output) &&
            output->get_count() == 1 && output->get_item(0).equals(custom),
            "original SDK legacy mapping import mismatch");
        auto* legacy_output = output.get();
        const auto size = fs::file_size(binary_path);
        fs::resize_file(binary_path, size - 1);
        profile_qa_require(!CTagMappingDialog::StageMappingImport(binary_path, existing, false, output) &&
            output.get() == legacy_output && output->get_item(0).equals(custom),
            "truncated original SDK mapping altered output");
        fs::remove(json_path);
        fs::remove(binary_path);
        log_msg("DISCOGGER_NATIVE_TAG_MAPPING_IMPORT_QA=PASS");
        // Exercise the real export boundary with synthetic, disposable files.
        using export_result = CTagMappingDialog::mapping_export_result;
        const auto exported = folder / "qa-tag-mapping-export.tm";
        const auto read_bytes = [](const fs::path& path) {
            std::ifstream in(path, std::ios::binary);
            if (!in) throw std::runtime_error("native mapping export readback open failed");
            return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        };
        const auto allow = [] { return true; };
        profile_qa_require(!fs::exists(exported), "stale mapping export fixture");
        size_t asked = 0;
        profile_qa_require(CTagMappingDialog::ExportMappingFile(exported, existing, [&] {
            ++asked; return false;
        }) == export_result::saved && asked == 0, "native new mapping export failed");
        const auto before = read_bytes(exported);
        profile_qa_require(CTagMappingDialog::StageMappingImport(exported, existing, false, output) &&
            output->get_count() == 1 && output->get_item(0).equals(custom), "native export roundtrip mismatch");
        tag_mapping_list_type empty, duplicates, changed;
        duplicates.add_item(custom); duplicates.add_item(custom);
        auto second = custom;
        second.guid_tag = pfc::createGUID();
        second.tag_name = "QA_MIX_\xC3\xA9";
        second.formatting_script = "%TRACK_TITLE%";
        second.enable_update = true;
        changed.add_item(second);
        changed.add_item(custom);
        profile_qa_require(CTagMappingDialog::ExportMappingFile(exported, changed, [] {return false;}) ==
            export_result::cancelled && read_bytes(exported) == before, "native cancelled export changed target");
        for (auto* invalid : {&empty, &duplicates})
            profile_qa_require(CTagMappingDialog::ExportMappingFile(exported, *invalid, allow) ==
                export_result::failed && read_bytes(exported) == before, "native invalid export changed target");
        profile_qa_require(CTagMappingDialog::ExportMappingFile(exported, changed, [&] {
            std::ofstream out(exported, std::ios::binary | std::ios::trunc);
            out << "external replacement during confirmation";
            out.close();
            return out.good();
        }) == export_result::failed && read_bytes(exported) == "external replacement during confirmation",
            "native export overwrote changed target");
        profile_qa_require(CTagMappingDialog::ExportMappingFile(exported, changed, allow) ==
            export_result::saved, "native authorized replacement failed");
        profile_qa_require(CTagMappingDialog::StageMappingImport(exported, existing, false, output) &&
            output->get_count() == 2 && output->get_item(0).equals(second) && output->get_item(1).equals(custom),
            "native replaced mapping export roundtrip mismatch");
        const auto saved = read_bytes(exported);
        // Existing file opened without delete sharing: publication must fail
        // and must leave the previous export byte-identical.
        HANDLE held = CreateFileW(exported.c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        profile_qa_require(held != INVALID_HANDLE_VALUE, "cannot hold export fixture");
        const auto blocked = CTagMappingDialog::ExportMappingFile(exported, existing, allow);
        CloseHandle(held);
        profile_qa_require(blocked == export_result::failed && read_bytes(exported) == saved,
            "native failed export damaged prior file");
        profile_qa_require(CTagMappingDialog::ExportMappingFile(folder, existing, allow) ==
            export_result::failed, "native mapping export accepted directory target");
        for (const auto& entry : fs::directory_iterator(folder))
            profile_qa_require(entry.path().filename().native().rfind(L".discogger-mapping-", 0) != 0,
                "native export left a staging file");
        fs::remove(exported);
        log_msg("DISCOGGER_NATIVE_TAG_MAPPING_EXPORT_QA=PASS");
    }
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
