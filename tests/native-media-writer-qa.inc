// RUNNER-ONLY QA. Built ONLY when MSVC CL sets DISCOGGER_RUNNER_MEDIA_QA.
// Never present in any ordinary user build or distributed DLL.
#include "file_info_manager.h"
#include "preview_leading_tag_dialog.h"
#include "preview_ILO.h"
#include "discogger_artwork_identity.h"
#include "discogger_metadata_targets.h"
#include "native-artwork-identity-fixture.h"
#include "artwork_recovery_review_fixture.h"
#include "gzip_response_fixture.h"
#include "http_stream_fixture.h"
#include "discogger_artwork_restart_marker.h"
#include "discogger_async_write_lease.h"
#include "SDK/menu.h"
#include "SDK/input.h"
#include <fstream>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <iterator>
#include <cstring>
#include <array>
#include <shlwapi.h>
#include "live-discogs-search-corpus-qa.h"
#include "tests/runner-live-search-telemetry.h"
#include "native-profile-migration-qa.inc"

namespace {
static const GUID qa_mp3_command = {0x4a1d5a11,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_flac_command = {0x4a1d5a12,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_targets_command = {0x4a1d5a13,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_batch_command = {0x4a1d5a14,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_populated_gui_command = {0x4a1d5a15,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_stale_disk_command = {0x4a1d5a16,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_removal_command = {0x4a1d5a17,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_partial_audit_command = {0x4a1d5a18,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_sidecar_artwork_command = {0x4a1d5a19,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_embedded_artwork_command = {0x4a1d5a1a,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_live_search_probe_command = {0x4a1d5a1b,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
static const GUID qa_native_profile_migration_command = {0x4a1d5a1c,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};

void run_disposable_media_writer_qa(t_uint32 format) {
    const char* github = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* directory = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!github || std::string(github) != "true" || !runner || !directory)
        throw std::runtime_error("Not an authorized ephemeral GitHub runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(directory));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Media test directory lies outside runner temp.");
    const char* filename = format == 0 ? "synthetic-metadata.mp3" : "synthetic-embedded.flac";
    const auto media = folder / filename;
    if (!std::filesystem::is_regular_file(media) || std::filesystem::is_symlink(media))
        throw std::runtime_error("QA target is missing or a symlink.");
    // Convert the canonical, newly-created disposable target to foobar path.
    const auto utf8_units = media.u8string();
    // MSVC's C++20 char8_t does not implicitly convert to std::string.
    // Retain UTF-8 code units verbatim for foobar's playable-location path.
    const std::string utf8path(utf8_units.begin(), utf8_units.end());
    const std::string logical = "file://" + utf8path;
    metadb_handle_ptr handle = metadb::get()->handle_create(logical.c_str(), 0);
    if (!handle || handle->get_subsong_index() != 0)
        throw std::runtime_error("QA could not obtain physical track handle.");
    metadb_handle_list list;
    list.add_item(handle);
    auto manager = std::make_shared<file_info_manager>(list);
    if (!manager->read_infos())
        throw std::runtime_error("QA complete physical metadata read failed.");
    manager->invalidate_all();
    auto& info = manager->get_item(0);
    const size_t oldCount = info.meta_get_count_by_name("DISCOGGER_QA_RUNNER");
    const bool unchanged = discogger_write_safety::unchanged_single_value(
        oldCount, oldCount ? info.meta_get("DISCOGGER_QA_RUNNER", 0) : nullptr,
        "RUNNER-VERIFIED");
    // SDK-only, read-only diagnostic: an embedded CUE can project a different
    // logical track view from the physical FLAC tags. No raw tags are logged.
    if (format == 1) {
        unsigned rawCount = 0, firstCount = 0, songCount = 0;
        bool rawRead = false, firstRead = false;
        try {
            abort_callback_dummy abort;
            service_ptr_t<input_info_reader> reader;
            input_entry::g_open_for_info_read(reader, nullptr, logical.c_str(), abort);
            songCount = reader->get_subsong_count();
            try {
                file_info_impl raw;
                reader->get_info(0, raw, abort);
                rawCount = static_cast<unsigned>(raw.meta_get_count_by_name("DISCOGGER_QA_RUNNER"));
                rawRead = true;
            } catch (const std::exception&) {}
            if (songCount > 0) {
                try {
                    file_info_impl first;
                    reader->get_info(reader->get_subsong(0), first, abort);
                    firstCount = static_cast<unsigned>(first.meta_get_count_by_name("DISCOGGER_QA_RUNNER"));
                    firstRead = true;
                } catch (const std::exception&) {}
            }
        } catch (const std::exception&) {}
        std::ofstream probe(folder / "qa-flac-input-reader-evidence.txt", std::ios::app);
        if (!probe) throw std::runtime_error("Missing SDK FLAC reader diagnostic stream.");
        probe << "projectedCount=" << oldCount << " subsongs=" << songCount
              << " raw0Read=" << (rawRead ? 1 : 0) << " raw0Count=" << rawCount
              << " firstRead=" << (firstRead ? 1 : 0)
              << " firstCount=" << firstCount << '\n';
        probe.flush();
        if (!probe) throw std::runtime_error("Could not flush SDK FLAC reader diagnostic.");
    }
    // Isolated diagnostics only: no values, no personal paths, no host token.
    if (format == 1) {
        std::ofstream diagnostic(folder / "qa-flac-stage-evidence.txt", std::ios::app);
        if (!diagnostic) throw std::runtime_error("Missing FLAC diagnostic stream.");
        diagnostic << "count=" << oldCount << " unchanged=" << (unchanged ? 1 : 0) << '\n';
    }
    if (!unchanged) {
        info.meta_set("DISCOGGER_QA_RUNNER", "RUNNER-VERIFIED");
        manager->validate_item(0);
    }
    auto lease = discogger_write_safety::acquire_physical_write_lease();
    if (!lease) throw std::runtime_error("QA physical writer lease unavailable.");
    // A write is not accepted merely because foobar's command launcher
    // returned. Require completion callback evidence, once per invocation.
    const auto completion = folder /
        (format == 0 ? "qa-mp3-completed.txt" : "qa-flac-completed.txt");
    int previous = 0;
    if (std::filesystem::exists(completion)) {
        std::ifstream prior(completion);
        if (!(prior >> previous) || previous != 1)
            throw std::runtime_error("QA completion marker is stale or invalid.");
    }
    const int sequence = previous + 1;
    manager->write_infos([completion, sequence]() {
        std::ofstream output(completion, std::ios::trunc);
        if (!output) throw std::runtime_error("QA completion marker cannot be written.");
        output << sequence << '\n';
        output.flush();
        if (!output) throw std::runtime_error("QA completion marker could not be flushed.");
    }, std::move(lease), false);
}

void run_disposable_target_rejection_qa() {
    const char* github = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!github || std::string(github) != "true" || !runner || !location)
        throw std::runtime_error("Unsafe runner environment for target guard QA.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Target-guard QA folder lies outside ephemeral runner.");
    const auto mp3 = folder / "synthetic-metadata.mp3";
    const auto flac = folder / "synthetic-embedded.flac";
    if (!std::filesystem::is_regular_file(mp3) || std::filesystem::is_symlink(mp3) ||
        !std::filesystem::is_regular_file(flac) || std::filesystem::is_symlink(flac))
        throw std::runtime_error("Synthetic guard fixtures missing or symbolic links.");

    const auto cueUnits = flac.u8string();
    const std::string cueUtf8(cueUnits.begin(), cueUnits.end());
    const std::string cueUrl = std::string("file://") + cueUtf8;
    metadb_handle_ptr virtualTrack = metadb::get()->handle_create(cueUrl.c_str(), 1);
    if (!virtualTrack || virtualTrack->get_subsong_index() != 1)
        throw std::runtime_error("Could not construct real virtual CUE host handle.");
    metadb_handle_list oneVirtual;
    oneVirtual.add_item(virtualTrack);
    bool deniedVirtual = false;
    try {
        auto target = std::make_shared<file_info_manager>(oneVirtual);
        auto lease = discogger_write_safety::acquire_physical_write_lease();
        if (!lease) throw std::runtime_error("Runner QA write lease unavailable.");
        target->write_infos({}, std::move(lease), false);
    } catch (const foo_discogs_exception&) { deniedVirtual = true; }
    if (!deniedVirtual) throw std::runtime_error("Virtual CUE selection reached physical writer.");

    const auto mp3Units = mp3.u8string();
    const std::string mp3Utf8(mp3Units.begin(), mp3Units.end());
    const std::string mp3Url = std::string("file://") + mp3Utf8;
    metadb_handle_ptr physicalTrack = metadb::get()->handle_create(mp3Url.c_str(), 0);
    if (!physicalTrack || physicalTrack->get_subsong_index() != 0)
        throw std::runtime_error("Could not construct real physical MP3 handle.");
    metadb_handle_list duplicates;
    duplicates.add_item(physicalTrack);
    duplicates.add_item(physicalTrack);
    bool deniedDuplicate = false;
    try {
        auto target = std::make_shared<file_info_manager>(duplicates);
        auto lease = discogger_write_safety::acquire_physical_write_lease();
        if (!lease) throw std::runtime_error("Runner QA write lease unavailable.");
        target->write_infos({}, std::move(lease), false);
    } catch (const foo_discogs_exception&) { deniedDuplicate = true; }
    if (!deniedDuplicate) throw std::runtime_error("Duplicate physical path reached metadata writer.");

    const auto marker = folder / "qa-unsafe-targets-rejected.txt";
    if (std::filesystem::exists(marker))
        throw std::runtime_error("Unsafe target rejection evidence already exists.");
    std::ofstream output(marker);
    if (!output) throw std::runtime_error("Could not open native guard evidence.");
    output << "VIRTUAL=REJECTED\nDUPLICATE=REJECTED\n";
    output.flush();
    if (!output) throw std::runtime_error("Could not flush native guard evidence.");
}


void run_disposable_incomplete_batch_qa() {
    const char* github = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!github || std::string(github) != "true" || !runner || !location)
        throw std::runtime_error("Incomplete-batch QA requires the ephemeral Actions runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Batch QA target lies outside ephemeral runner.");
    metadb_handle_list selection;
    for (const char* name : {"synthetic-metadata.mp3", "synthetic-embedded.flac"}) {
        const auto media = folder / name;
        if (!std::filesystem::is_regular_file(media) || std::filesystem::is_symlink(media))
            throw std::runtime_error("Unsafe synthetic batch media target.");
        const auto nativeUnits = media.u8string();
        const std::string path(nativeUnits.begin(), nativeUnits.end());
        metadb_handle_ptr handle = metadb::get()->handle_create(("file://" + path).c_str(), 0);
        if (!handle || handle->get_subsong_index() != 0)
            throw std::runtime_error("Invalid synthetic physical batch handle.");
        selection.add_item(handle);
    }
    auto manager = std::make_shared<file_info_manager>(selection);
    if (!manager->read_infos()) throw std::runtime_error("Incomplete-batch QA could not read original tags.");
    manager->invalidate_all();
    manager->get_item(0).meta_set("DISCOGGER_QA_BATCH", "MUST-NOT-WRITE");
    manager->validate_item(0);
    manager->get_item(1).meta_set("DISCOGGER_QA_BATCH", "MUST-NOT-WRITE");
    manager->validate_item(1);
    // Test-only injected stale snapshot on the second file. The real writer
    // must reject the *entire batch* before writing the first file.
    manager->info_wrappers[1]->original_captured = false;
    bool rejected = false;
    try {
        auto lease = discogger_write_safety::acquire_physical_write_lease();
        if (!lease) throw std::runtime_error("Incomplete-batch QA lease unavailable.");
        manager->write_infos({}, std::move(lease), false);
    } catch (const foo_discogs_exception&) { rejected = true; }
    if (!rejected)
        throw std::runtime_error("Incomplete physical batch accepted despite missing original snapshot.");
    const auto marker = folder / "qa-incomplete-batch-rejected.txt";
    if (std::filesystem::exists(marker))
        throw std::runtime_error("Incomplete-batch QA marker unexpectedly exists.");
    std::ofstream output(marker);
    if (!output) throw std::runtime_error("Cannot record incomplete-batch preflight evidence.");
    output << "BATCH=REJECTED_BEFORE_IO\n";
    output.flush();
    if (!output) throw std::runtime_error("Cannot flush incomplete-batch preflight evidence.");
}


std::size_t run_persistent_store_qa() {
    std::size_t checks = 0;
    const auto check = [&checks](bool ok) {
        if (!ok) throw std::runtime_error("Original persistent store regression failed");
        ++checks;
    };
    persistent_store s;
    s.put("key", "first"); check(std::strcmp(s.get("key"), "first") == 0);
    s.put("key", "second"); check(std::strcmp(s.get("key"), "second") == 0);
    s.put("Key", "case");
    check(std::strcmp(s.get("Key"), "case") == 0 && std::strcmp(s.get("key"), "second") == 0);
    s.put("", ""); check(std::strcmp(s.get(""), "") == 0);
    s.put("utf8", "\xc3\xa9\xe2\x99\xab");
    check(std::strcmp(s.get("utf8"), "\xc3\xa9\xe2\x99\xab") == 0);
    bool missing = false;
    try { s.get("absent"); } catch (const foo_discogs_exception&) { missing = true; }
    check(missing);
    {
        persistent_store copy = s;
        copy.put("key", "copy");
        check(std::strcmp(s.get("key"), "second") == 0);
        check(std::strcmp(copy.get("key"), "copy") == 0);
    }
    check(std::strcmp(s.get("key"), "second") == 0);
    persistent_store moved = std::move(s);
    check(std::strcmp(moved.get("key"), "second") == 0);
    for (int i = 0; i < 1000; ++i) moved.put("key", "updated");
    check(std::strcmp(moved.get("key"), "updated") == 0);
    return checks;
}

// Evaluate the actual built-in preset copies through the real foobar2000
// titleformat engine and Discogger hook/getters, without media or API I/O.
void run_metadata_preset_qa() {
    const auto saved = cfg_tag_mappings.get();
    tag_mapping_list_type defaults, id3;
    copy_default_tag_mappings(&defaults);
    copy_id3_default_tag_mappings(&id3, false, false);
    const auto lookup = [](const tag_mapping_list_type& rows, const char* name) -> tag_mapping_entry {
        for (size_t i = 0; i < rows.get_count(); ++i)
            if (rows.get_item(i).tag_name.equals(name)) return rows.get_item(i);
        throw std::runtime_error(std::string("Native metadata preset missing: ") + name);
    };
    const auto total = lookup(defaults, "TOTALTRACKS");
    const auto trackno = lookup(defaults, "TRACKNUMBER");
    const auto have = lookup(defaults, "DISCOGS_MEMBERS_HAVE");
    const auto want = lookup(defaults, "DISCOGS_MEMBERS_WANT");
    const auto id3_track = lookup(id3, "Tracknumber");
    const auto original_date = lookup(id3, "Original release date");
    const auto edition_date = lookup(id3, "Date");
    if (have.enable_write || have.enable_update || want.enable_write || want.enable_update ||
        original_date.enable_update || !original_date.enable_write)
        throw std::runtime_error("Metadata preset unexpectedly changed write/update policy.");

    auto release = std::make_shared<Release>("410801");
    release->loaded = release->loaded_preview = true;
    release->release_year = "2020";
    release->members_have = "17";
    release->members_want = "29";
    auto master = std::make_shared<MasterRelease>("410800");
    master->loaded = master->loaded_preview = true;
    master->release_year = "1994";
    release->master_id = master->id;
    for (int d = 0, absolute = 0; d < 2; ++d) {
        auto disc = std::make_shared<ReleaseDisc>();
        disc->disc_number = d + 1;
        disc->format = d ? "Vinyl" : "CD";
        for (int i = 0; i < (d ? 2 : 3); ++i) {
            auto track = std::make_shared<ReleaseTrack>();
            track->track_number = ++absolute;
            track->disc_track_number = i + 1;
            if (d) track->discogs_track_number = i ? "B1" : "A1";
            disc->tracks.append_single(track);
        }
        release->discs.append_single(disc);
    }
    file_info_impl local;
    local.meta_set("Original release date", "1988");
    playable_location_impl location("file://discogger-metadata-preset-qa", 0);
    titleformat_hook_impl_multiformat hook(&release);
    hook.set_master(&master);
    const auto expect = [&](const tag_mapping_entry& entry, const char* expected) {
        pfc::string8 output;
        entry.formatting_script->run_hook(location, &local, &hook, output, nullptr);
        if (!output.equals(expected))
            throw std::runtime_error(std::string("Native metadata preset value mismatch: ") +
                entry.tag_name.c_str() + " expected=" + expected + " actual=" + output.c_str());
    };
    for (size_t d = 0; d < 2; ++d) {
        const auto disc = release->discs[d];
        hook.set_disc(&disc);
        for (size_t i = 0; i < disc->tracks.get_count(); ++i) {
            const auto track = disc->tracks[i];
            hook.set_track(&track);
            const auto number = std::to_string(i + 1);
            const auto count = std::to_string(disc->tracks.get_count());
            expect(trackno, ("0" + number).c_str());
            expect(total, count.c_str());
            expect(id3_track, (number + "/" + count).c_str());
        }
        hook.set_track(nullptr);
        hook.set_disc(nullptr);
    }
    // A selected subset is not the numbering domain; the same disc still
    // has all of its tracks even if only one file is being formatted.
    const auto second_disc = release->discs[1];
    const auto last_track = second_disc->tracks[1];
    hook.set_disc(&second_disc);
    hook.set_track(&last_track);
    expect(total, "2");
    expect(id3_track, "2/2");
    expect(have, "17"); expect(want, "29");
    release->members_have = "0"; release->members_want = "0";
    expect(have, "0"); expect(want, "0");
    release->members_have = ""; release->members_want = "";
    expect(have, ""); expect(want, "");
    release->members_have = release->members_want = "17";
    expect(have, "17"); expect(want, "17");
    expect(edition_date, "2020");
    expect(original_date, "1994");
    master->release_year = "2020"; expect(original_date, "2020");
    master->release_year = ""; expect(original_date, "");
    master->release_year = "0"; expect(original_date, "");
    master = std::make_shared<MasterRelease>("0");
    master->loaded = master->loaded_preview = true;
    master->release_year = "1994"; expect(original_date, "");
    master.reset(); expect(original_date, "");
    if (local.meta_get_count_by_name("Original release date") != 1 ||
        std::strcmp(local.meta_get("Original release date", 0), "1988"))
        throw std::runtime_error("Native metadata preset preview changed existing source metadata.");

    // Loading the corrected default presets must not silently migrate a
    // persisted user mapping, even if it happens to contain an old script.
    const auto current = cfg_tag_mappings.get();
    if (current.size() != saved.size())
        throw std::runtime_error("Native metadata preset changed saved mappings.");
    for (size_t i = 0; i < current.size(); ++i) {
        auto old_entry = saved[i];
        if (!old_entry.equals(current[i]) ||
            old_entry.is_multival_meta != current[i].is_multival_meta)
            throw std::runtime_error("Native metadata preset changed saved mapping content.");
    }
    log_msg("DISCOGGER_NATIVE_REVIEW_II_METADATA_PRESETS=PASS");
}

std::size_t run_formatter_bounds_qa() {
    std::size_t checks=0;
    const auto check=[&](bool ok) {
        if (!ok) throw std::runtime_error("Native titleformat boundary regression failed");
        ++checks;
    };
    Release_ptr release=std::make_shared<Release>("410099");
    titleformat_hook_impl_multiformat hook(&release);
    hook.set_custom("CUSTOM",string_encoded_array(pfc::string8("value")));
    pfc::string8 value;
    titleformat_text_out_impl_string out(value);
    bool found=false;
    // Exercise the exact TagWriter overload in non-zero storage. No
    // standalone artist is supplied by the release/track formatter.
    {
        using formatter = titleformat_hook_impl_multiformat;
        alignas(formatter) unsigned char storage[sizeof(formatter)];
        std::memset(storage, 0xA5, sizeof(storage));
        fake_threaded_process_status progress;
        file_info_impl info;
        auto* writer = ::new (static_cast<void*>(storage)) formatter(
            progress, nullptr, &release, nullptr, nullptr, &info, nullptr, nullptr, nullptr);
        found = true;
        const bool handled = writer->process_field(&out, "ARTIST_NAME", 11, found);
        writer->~formatter();
        if (handled || found || value.get_length())
            throw std::runtime_error("Unexpected artist in release tag formatter");
    }
    const char raw_id[]={'R','E','L','E','A','S','E','_','I','D'};
    check(hook.process_field(&out,raw_id,sizeof(raw_id),found) && found && value.equals("410099"));
    value.reset(); found=false;
    check(hook.process_field(&out,"CUSTOM",6,found) && found && value.equals("value"));
    value.reset(); found=false;
    check(hook.process_field(&out,"<<CUSTOM>>",10,found) && found && value.equals("\x01\x01value\x03\x03"));
    const std::string deep_field=std::string(64,'<')+"CUSTOM"+std::string(64,'>');
    const std::string deep_expected=std::string(64,static_cast<char>(LIST_START))+"value"+std::string(64,static_cast<char>(LIST_END));
    value.reset(); found=false;
    check(hook.process_field(&out,deep_field.data(),deep_field.size(),found) && found && value.equals(deep_expected.c_str()));
    const auto reject=[&](const char* name,size_t length) {
        value.reset(); found=true;
        check(!hook.process_field(&out,name,length,found) && !found && !value.get_length());
    };
    for (const std::string name:{"","<","<>","<<>>","<RELEASE_ID","RELEASE_ID>","RELEASE_","RELEASE","R"})
        reject(name.data(),name.size());
    reject(nullptr,0);
    const std::string excessive_field=std::string(65,'<')+"RELEASE_ID"+std::string(65,'>');
    reject(excessive_field.data(),excessive_field.size());
    const std::string embedded("CUSTOM\0TAIL",11);
    reject(embedded.data(),embedded.size());
    release.reset();
    reject(raw_id,sizeof(raw_id));
    class arguments : public titleformat_hook_function_params {
    public:
        std::vector<std::string> values;
        t_size get_param_count() override { return values.size(); }
        void get_param(t_size i,const char*& s,t_size& n) override {
            const auto& item=values.at(i); s=item.data(); n=item.size();
        }
    } args;
    for (const std::string name:{"join","joinnames","split"}) {
        value.reset(); found=true; bool failed=false;
        try { hook.process_function(&out,name.data(),name.size(),&args,found); }
        catch (const foo_discogs_exception& ex) {
            failed=std::string(ex.what()).find("invalid number of arguments")!=std::string::npos;
        }
        check(failed && !found && !value.get_length());
    }
    args.values={"scalar"};
    for (const std::string name:{"first","last"}) {
        value.reset(); found=false;
        check(hook.process_function(&out,name.data(),name.size(),&args,found) && found && value.equals("scalar"));
    }
    value.reset(); found=true; args.values.clear();
    check(!hook.process_function(&out,"unknown",7,&args,found) && !found && !value.get_length());
    return checks;
}

std::size_t run_formatter_arithmetic_qa() {
    std::size_t checks=0;
    const auto check=[&](bool ok) {
        if (!ok) throw std::runtime_error("Native titleformat arithmetic regression failed");
        ++checks;
    };
    Release_ptr release;
    titleformat_hook_impl_multiformat hook(&release);
    pfc::string8 value;
    titleformat_text_out_impl_string out(value);
    bool found=false;
    class arguments : public titleformat_hook_function_params {
    public:
        std::vector<std::string> values;
        t_size get_param_count() override { return values.size(); }
        void get_param(t_size i,const char*& s,t_size& n) override {
            const auto& item=values.at(i); s=item.data(); n=item.size();
        }
    } args;
    const auto encoded=[](const char* a,const char* b) {
        return std::string(1,static_cast<char>(LIST_START))+a+
            static_cast<char>(LIST_SEP)+b+static_cast<char>(LIST_END);
    };
    const auto run=[&](const std::string& name,std::vector<std::string> items,const std::string& expected) {
        args.values=std::move(items);value.reset();found=false;
        check(hook.process_function(&out,name.data(),name.size(),&args,found) &&
            found && value.equals(expected.c_str()));
    };
    const auto reject=[&](const std::string& name,std::vector<std::string> items,const char* diagnostic) {
        args.values=std::move(items);value.reset();found=true;
        bool failed=false;
        try { hook.process_function(&out,name.data(),name.size(),&args,found); }
        catch (const foo_discogs_exception& ex) {
            failed=std::string(ex.what()).find(diagnostic)!=std::string::npos;
        }
        check(failed && !found && !value.get_length());
    };
    run("multi_div",{"7","2"},"3");
    run("multi_mod",{"7","2"},"1");
    run("multi_mod",{"-7","2"},"-1");
    run("multi_round",{"-1.2","0"},"-1");
    run("multi_round",{"-1.5","0"},"-2");
    run("multi_round",{"1","20"},"1");
    run("multi_divd",{"7","0"},"7");
    run("sum",{encoded("1","2.5")},"3.5");
    run("multi_add",{encoded("1","2"),"3"},encoded("4","5"));
    reject("multi_div",{"7","0"},"Invalid integer division");
    reject("multi_div",{"7","2147483648"},"Invalid integer parameter");
    reject("multi_mod",{"7","0"},"Invalid modulo divisor");
    reject("multi_round",{"1","309"},"Invalid rounding precision");
    reject("multi_round",{"1e308","1"},"Rounding scale overflow");
    reject("multi_mul",{"1e308","2"},"Non-finite arithmetic result");
    reject("sum",{encoded("1e308","1e308")},"Non-finite arithmetic result");
    reject("multi_add",{"1","nan"},"Invalid numeric parameter");
    reject("multi_add",{"1","1e999"},"Invalid numeric parameter");
    reject("multi_div",{encoded("8","6"),encoded("2","0")},"Invalid integer division");
    string_encoded_array scalar("7");
    bool division_rejected=false;
    try { scalar.multi_div(string_encoded_array("0")); }
    catch (const string_encoding_exception&) { division_rejected=true; }
    check(division_rejected && scalar.get_cvalue().equals("7"));
    const auto old_sum=encoded("1e308","1e308");
    string_encoded_array sum_value{pfc::string8(old_sum.c_str())};
    bool sum_rejected=false;
    try { sum_value.sum(); }
    catch (const string_encoding_exception&) { sum_rejected=true; }
    check(sum_rejected && sum_value.has_array() && sum_value.get_width()==2 &&
        sum_value.get_cvalue().equals(old_sum.c_str()));
    return checks;
}

std::size_t run_encoded_array_qa() {
    std::size_t checks=0;
    const auto check=[&](bool ok) {
        if (!ok) throw std::runtime_error("Native encoded array regression failed");
        ++checks;
    };
    const auto pair=[](const std::string& a,const std::string& b) {
        return std::string(1,static_cast<char>(LIST_START))+a+
            static_cast<char>(LIST_SEP)+b+static_cast<char>(LIST_END);
    };
    const auto nested=[](size_t depth) {
        return std::string(depth,static_cast<char>(LIST_START))+"x"+
            std::string(depth,static_cast<char>(LIST_END));
    };
    const auto inner=pair("b","c");
    const auto sample=std::string(1,static_cast<char>(LIST_START))+"a"+
        static_cast<char>(LIST_SEP)+inner+static_cast<char>(LIST_SEP)+"d"+
        static_cast<char>(LIST_END);
    string_encoded_array value{pfc::string8(sample.c_str())};
    check(value.get_depth()==2 && value.get_width()==3 && value.get_cvalue().equals(sample.c_str()));
    check(value.get_citem(1).get_depth()==1 && value.get_citem(1).get_width()==2);
    value.set_value('z');
    check(!value.has_array() && value.get_depth()==0 && value.get_width()==0 && value.get_cvalue().equals("z"));
    value.set_value(sample.c_str());
    const auto reject=[&](const char* input) {
        bool denied=false;
        try { value.set_value(input); }
        catch (const string_encoding_exception&) { denied=true; }
        check(denied && value.get_depth()==2 && value.get_width()==3 &&
            value.get_cvalue().equals(sample.c_str()));
    };
    reject("\x01");
    reject("\x03");
    reject("\x02");
    reject(nested(65).c_str());
    reject(nullptr);
    value.set_value(nested(64).c_str());
    check(value.get_depth()==64 && value.get_cvalue().equals(nested(64).c_str()));
    value.set_value(sample.c_str());
    value.set_value(value.get_cvalue());
    check(value.get_width()==3 && value.get_cvalue().equals(sample.c_str()));
    value.set_value(value.get_citem(1).get_pure_cvalue());
    check(value.get_width()==2 && value.get_depth()==1 && value.get_cvalue().equals(inner.c_str()));
    value.set_value("prefix-suffix");
    value.set_value(value.get_cvalue().get_ptr()+7);
    check(value.get_cvalue().equals("suffix") && !value.get_width());
    pfc::array_t<pfc::string8> values;
    values.append_single(pfc::string8("a"));
    values.append_single(pfc::string8(inner.c_str()));
    value.set_value(values);
    const auto expected=pair("a",inner);
    check(value.get_depth()==2 && value.get_width()==2 && value.get_cvalue().equals(expected.c_str()));
    values.append_single(pfc::string8("\x01"));
    bool denied=false;
    try { value.set_value(values); }
    catch (const string_encoding_exception&) { denied=true; }
    check(denied && value.get_width()==2 && value.get_depth()==2 && value.get_cvalue().equals(expected.c_str()));
    value.set_value("\x01\x03");
    check(value.get_depth()==1 && value.get_width()==1 && value.get_citem(0).get_pure_cvalue().is_empty());
    value.set_value(sample.c_str());
    value.flatten();
    const auto flat=std::string(1,static_cast<char>(LIST_START))+"a"+
        static_cast<char>(LIST_SEP)+"b"+static_cast<char>(LIST_SEP)+"c"+
        static_cast<char>(LIST_SEP)+"d"+static_cast<char>(LIST_END);
    check(value.get_depth()==1 && value.get_width()==4 && value.get_cvalue().equals(flat.c_str()));
    value.flatten();
    check(value.get_depth()==1 && value.get_cvalue().equals(flat.c_str()));
    value.set_value(pair("a","b").c_str());
    value.increase_width(2);
    check(value.get_depth()==1 && value.get_cvalue().equals(pair("a","a").c_str()));
    value.increase_width(1);
    check(value.get_width()==1 && value.get_cvalue().equals((std::string(1,static_cast<char>(LIST_START))+"a"+static_cast<char>(LIST_END)).c_str()));
    value.increase_width(0);
    check(value.get_depth()==1 && value.get_width()==0 && value.get_cvalue().equals("\x01\x03"));
    denied=false;
    try { value.increase_width(1); } catch(const string_encoding_exception&) { denied=true; }
    check(denied && value.get_width()==0 && value.get_cvalue().equals("\x01\x03"));
    value.set_value(pair(inner,"d").c_str());
    value.increase_width(2);
    check(value.get_depth()==2 && value.get_cvalue().equals(pair(inner,inner).c_str()));
    denied=false;
    try { value.increase_width(65537); } catch(const string_encoding_exception&) { denied=true; }
    check(denied && value.get_cvalue().equals(pair(inner,inner).c_str()));
    const auto wide=pair(std::string(32,'x'),"b");
    value.set_value(wide.c_str());
    denied=false;
    try { value.increase_width(65536); } catch(const string_encoding_exception&) { denied=true; }
    check(denied && value.get_cvalue().equals(wide.c_str()));
    value.set_value("x");
    value.pad(string_encoded_array("4"),string_encoded_array("."));
    check(value.get_cvalue().equals("x..."));
    value.set_value("x");
    value.pad_right(string_encoded_array("4"),string_encoded_array("."));
    check(value.get_cvalue().equals("...x"));
    value.pad(string_encoded_array("4"),string_encoded_array(""));
    check(value.get_cvalue().equals("...x"));
    for(bool left:{false,true}){
        value.set_value("x");
        denied=false;
        try {
            if(left) value.pad_right(string_encoded_array("4"),string_encoded_array(""));
            else value.pad(string_encoded_array("4"),string_encoded_array(""));
        } catch(const string_encoding_exception&) { denied=true; }
        check(denied && value.get_cvalue().equals("x"));
        denied=false;
        try {
            if(left) value.pad_right(string_encoded_array("1048577"),string_encoded_array("."));
            else value.pad(string_encoded_array("1048577"),string_encoded_array("."));
        } catch(const string_encoding_exception&) { denied=true; }
        check(denied && value.get_cvalue().equals("x"));
    }
    {
        const auto split_encoded=[](std::initializer_list<const char*> items) {
            std::string out(1,static_cast<char>(LIST_START));
            bool first=true;
            for(const auto item:items) {
                if(!first) out+=static_cast<char>(LIST_SEP);
                first=false;out+=item;
            }
            return out+static_cast<char>(LIST_END);
        };
        const auto split_case=[&](const char* input,const char* delimiter,std::initializer_list<const char*> expected_items) {
            value.set_value(input);value.split(pfc::string8(delimiter));
            check(value.get_depth()==1 && value.get_width()==expected_items.size() &&
                value.get_cvalue().equals(split_encoded(expected_items).c_str()));
        };
        split_case("Single",";",{"Single"});
        split_case("a;b",";",{"a","b"});
        split_case("",";",{});
        split_case(";a;;b;",";",{"","a","","b"});
        split_case(";",";",{""});
        split_case("a::b::","::",{"a","b"});
        split_case("a\xC2\xB7" "b","\xC2\xB7",{"a","b"});
        value.set_value("single");bool split_denied=false;
        try { value.split(pfc::string8("")); } catch(const string_encoding_exception&) { split_denied=true; }
        check(split_denied && value.get_depth()==0 && value.get_cvalue().equals("single"));
        value.set_value("");split_denied=false;
        try { value.split(pfc::string8("")); } catch(const string_encoding_exception&) { split_denied=true; }
        check(split_denied && value.get_depth()==0 && value.get_cvalue().is_empty());
        value.set_value(split_encoded({"a","b"}).c_str());split_denied=false;
        try { value.split(pfc::string8(";")); } catch(const string_encoding_exception&) { split_denied=true; }
        check(split_denied && value.get_width()==2 && value.get_cvalue().equals(split_encoded({"a","b"}).c_str()));
        value.set_value(static_cast<char>(LIST_START));split_denied=false;
        try { value.split(pfc::string8(";")); } catch(const string_encoding_exception&) { split_denied=true; }
        check(split_denied && value.get_depth()==0 && value.get_cvalue().equals("\x01"));
    }

    {
        const auto wrap_depth=[](const char* text,size_t levels) {
            return std::string(levels,static_cast<char>(LIST_START))+text+std::string(levels,static_cast<char>(LIST_END));
        };
        value.set_value("Title");
        check(value.expand_depth(1) && value.get_depth()==1 && value.get_width()==1 && value.get_cvalue().equals(wrap_depth("Title",1).c_str()));
        check(!value.expand_depth(1));
        check(value.expand_depth(2) && value.get_depth()==2 && value.get_cvalue().equals(wrap_depth("Title",2).c_str()));
        value.set_value("");
        check(value.expand_depth(2) && value.get_cvalue().equals(wrap_depth("",2).c_str()));
        value.set_value(pair("a","b").c_str());
        check(value.expand_depth(2) && value.get_cvalue().equals(pair(wrap_depth("a",1),wrap_depth("b",1)).c_str()));
        value.set_value(pair("left",wrap_depth("right",1)).c_str());
        check(value.expand_depth(2) && value.get_cvalue().equals(pair(wrap_depth("left",1),wrap_depth("right",1)).c_str()));
        value.set_value("kept");bool depth_denied=false;
        try { value.expand_depth(65); } catch(const string_encoding_exception&) { depth_denied=true; }
        check(depth_denied && value.get_depth()==0 && value.get_cvalue().equals("kept"));
        check(value.expand_depth(64) && value.get_depth()==64 && value.get_cvalue().equals(wrap_depth("kept",64).c_str()));
        const pfc::string8 deep_before=value.get_cvalue();depth_denied=false;
        try { value.expand_depth(1); } catch(const string_encoding_exception&) { depth_denied=true; }
        check(depth_denied && value.get_depth()==64 && value.get_cvalue().equals(deep_before.c_str()));
        check(!value.expand_depth(0) && value.get_cvalue().equals(deep_before.c_str()));
        pfc::array_t<pfc::string8> no_children;value.set_value(no_children);
        check(value.expand_depth(2) && value.get_cvalue().equals(wrap_depth("",2).c_str()));
    }

    {
        const auto append_wrap=[](const char* text,size_t levels){
            return std::string(levels,static_cast<char>(LIST_START))+text+std::string(levels,static_cast<char>(LIST_END));
        };
        const string_encoded_array append_nested{pfc::string8(append_wrap("n",1).c_str())},append_new("new");
        for(bool byval:{false,true}){
            value.set_value("keep");bool append_denied=false;
            try { if(byval)value.append_item_val(append_nested);else value.append_item(append_nested); }
            catch(const string_encoding_exception&) { append_denied=true; }
            check(append_denied && value.get_depth()==0 && value.get_width()==0 && value.get_cvalue().equals("keep"));
            if(byval)value.append_item_val(append_new);else value.append_item(append_new);
            check(value.get_depth()==1 && value.get_width()==2 && value.get_cvalue().equals(pair("keep","new").c_str()));
        }
        value.force_reset();value.force_array();bool append_denied=false;
        try { value.append_item(append_nested); } catch(const string_encoding_exception&) { append_denied=true; }
        check(append_denied && value.get_depth()==1 && value.get_width()==0);
        value.append_item_val(append_nested);check(value.get_depth()==2 && value.get_width()==1 && value.get_cvalue().equals(append_wrap("n",2).c_str()));
        value.force_reset();value.append_item(append_nested);check(value.get_depth()==2 && value.get_width()==1 && value.get_cvalue().equals(append_wrap("n",2).c_str()));
        value.force_reset();value.append_item_val(append_new);check(value.get_depth()==1 && value.get_width()==1 && value.get_cvalue().equals(append_wrap("new",1).c_str()));
        value.append_item(value.get_citem(0));check(value.get_width()==2 && value.get_cvalue().equals(pair("new","new").c_str()));
        value.set_value("self");value.append_item(value);check(value.get_width()==2 && value.get_cvalue().equals(pair("self","self").c_str()));
        const string_encoded_array too_deep_append{pfc::string8(append_wrap("x",64).c_str())},unset_append;
        for(const auto* invalid_append:{&too_deep_append,&unset_append}){
            value.force_reset();append_denied=false;
            try { value.append_item_val(*invalid_append); } catch(const string_encoding_exception&) { append_denied=true; }
            check(append_denied && value.get_depth()==pfc_infinite && value.get_width()==0 && value.get_cvalue().is_empty());
        }
        value.force_reset();value.append_item(string_encoded_array(pfc::string8(append_wrap("x",63).c_str())));
        check(value.get_depth()==64 && value.get_width()==1 && value.get_cvalue().equals(append_wrap("x",64).c_str()));
        value.force_reset();value.force_array(2);append_denied=false;
        try { value.append_item_val(append_new); } catch(const string_encoding_exception&) { append_denied=true; }
        check(append_denied && value.get_depth()==2 && value.get_width()==0);
    }

    {
        const auto force_wrap=[](const char* text,size_t depth){return std::string(depth,static_cast<char>(LIST_START))+text+std::string(depth,static_cast<char>(LIST_END));};
        const auto force_denied=[](auto f){try{f();}catch(const string_encoding_exception&){return true;}return false;};
        value.set_value("keep");value.force_array(2);check(value.get_depth()==2&&value.get_width()==1&&value.get_cvalue().equals(force_wrap("keep",2).c_str()));
        value.set_value("keep");value.force_array();check(value.get_depth()==1&&value.get_cvalue().equals(force_wrap("keep",1).c_str()));
        value.force_array(2);check(value.get_depth()==1&&value.get_cvalue().equals(force_wrap("keep",1).c_str()));
        value.set_value("");value.force_array(3);check(value.get_depth()==3&&value.get_cvalue().equals(force_wrap("",3).c_str()));
        for(size_t depth:{size_t(0),size_t(65)}){
            value.set_value("keep");check(force_denied([&]{value.force_array(depth);})&&value.get_depth()==0&&!value.get_width()&&value.get_cvalue().equals("keep"));
            value.force_reset();check(force_denied([&]{value.force_array(depth);})&&value.get_depth()==pfc_infinite&&!value.get_width()&&value.get_cvalue().is_empty());
        }
        value.force_reset();value.force_array(2);check(value.get_depth()==2&&!value.get_width()&&value.get_cvalue().equals(force_wrap("",1).c_str()));
        value.set_value("x");value.force_array(64);check(value.get_depth()==64&&value.get_cvalue().equals(force_wrap("x",64).c_str()));
        string_encoded_array force_replacement("new"),nested_item("n"),unset_item;nested_item.force_array();
        value.set_value("keep");check(force_denied([&]{value.set_item(0,force_replacement);})&&value.get_depth()==0&&value.get_cvalue().equals("keep"));
        value.force_reset();check(force_denied([&]{value.set_item(0,force_replacement);})&&value.get_depth()==pfc_infinite&&value.get_cvalue().is_empty());
        value.set_value("old");value.force_array();value.get_cvalue();
        check(force_denied([&]{value.set_item(1,force_replacement);})&&value.get_cvalue().equals(force_wrap("old",1).c_str()));
        check(force_denied([&]{value.set_item(0,nested_item);})&&value.get_cvalue().equals(force_wrap("old",1).c_str()));
        check(force_denied([&]{value.set_item(0,unset_item);})&&value.get_cvalue().equals(force_wrap("old",1).c_str()));
        value.set_item(0,force_replacement);check(value.get_cvalue().equals(force_wrap("new",1).c_str()));
        value.set_value("left");value.force_array();value.append_item(force_replacement);value.set_item(0,value.get_item_unsafe(1));check(value.get_width()==2&&value.get_cvalue().equals(pair("new","new").c_str()));
        value.set_value("x");value.force_array(64);value.get_cvalue();string_encoded_array deep_item("y");deep_item.force_array(64);
        check(force_denied([&]{value.set_item(0,deep_item);})&&value.get_cvalue().equals(force_wrap("x",64).c_str()));
    }

    {
        const auto rec_pack=[](std::initializer_list<std::string> items){
            std::string result(1,static_cast<char>(LIST_START));
            bool first=true;
            for(const auto& item:items){if(!first)result+=static_cast<char>(LIST_SEP);first=false;result+=item;}
            return result+static_cast<char>(LIST_END);
        };
        const auto rec_denied=[](auto f){try{f();}catch(const string_encoding_exception&){return true;}return false;};
        string_encoded_array rec_unset,rec_more("more"),rec_empty,rec_nested{pfc::string8(rec_pack({"n"}).c_str())};
        rec_empty.force_array();
        value.set_value("keep");
        check(rec_denied([&]{value.shallow_append(rec_unset);})&&value.get_depth()==0&&!value.get_width()&&value.get_cvalue().equals("keep"));
        value.shallow_extend(rec_more);check(value.get_depth()==0&&!value.get_width()&&value.get_cvalue().equals("keep"));
        value.force_array();value.shallow_append(rec_more);check(value.get_cvalue().equals(rec_pack({"keep","more"}).c_str()));
        check(rec_denied([&]{value.shallow_append(rec_nested);})&&value.get_cvalue().equals(rec_pack({"keep","more"}).c_str()));
        check(rec_denied([&]{value.shallow_extend(rec_more);})&&value.get_cvalue().equals(rec_pack({"keep","more"}).c_str()));
        value.shallow_extend(rec_empty);check(value.get_cvalue().equals(rec_pack({"keep","more"}).c_str()));
        value.shallow_extend(value);check(value.get_cvalue().equals(rec_pack({"keep","more","keep","more"}).c_str()));
        value.shallow_append(value.get_citem(0));check(value.get_cvalue().equals(rec_pack({"keep","more","keep","more","keep"}).c_str()));
        value.set_value(rec_pack({rec_pack({"x"}),"y"}).c_str());value.shallow_extend(value);
        check(value.get_depth()==2&&value.get_cvalue().equals(rec_pack({rec_pack({"x"}),"y",rec_pack({"x"}),"y"}).c_str()));
        value.set_value(rec_pack({rec_pack({"a","b"}),rec_pack({"c","d"})}).c_str());
        string_encoded_array rec_rows{pfc::string8(rec_pack({"x","y"}).c_str())};value.append(rec_rows);
        check(value.get_depth()==2&&value.get_cvalue().equals(rec_pack({rec_pack({"a","b","x"}),rec_pack({"c","d","y"})}).c_str()));
        string_encoded_array rec_extra{pfc::string8(rec_pack({rec_pack({"u"}),rec_pack({"v"})}).c_str())};value.extend(rec_extra);
        const auto rec_expected=rec_pack({rec_pack({"a","b","x","u"}),rec_pack({"c","d","y","v"})});
        check(value.get_depth()==2&&value.get_cvalue().equals(rec_expected.c_str()));
        string_encoded_array rec_wrong{pfc::string8(rec_pack({"x","y","z"}).c_str())};
        check(rec_denied([&]{value.append(rec_wrong);})&&value.get_cvalue().equals(rec_expected.c_str()));
        value.force_reset();value.force_array(64);
        string_encoded_array rec_deep("x");rec_deep.force_array(63);value.shallow_append(rec_deep);
        const auto rec_max=std::string(64,static_cast<char>(LIST_START))+"x"+std::string(64,static_cast<char>(LIST_END));
        check(value.get_depth()==64&&value.get_width()==1&&value.get_cvalue().equals(rec_max.c_str()));
    }


    return checks;
}

std::size_t run_join_delimiter_qa() {
    std::size_t checks=0;
    const auto check=[&](bool ok) {
        if (!ok) throw std::runtime_error("Native join delimiter regression failed");
        ++checks;
    };
    const auto make=[](std::initializer_list<const char*> items) {
        pfc::array_t<pfc::string8> values;
        for (const char* item:items) values.append_single(pfc::string8(item));
        return string_encoded_array(values);
    };
    const auto run=[&](string_encoded_array value,const string_encoded_array& delim,
                       bool names,const char* expected) {
        if (names) value.joinnames(delim); else value.join(delim);
        check(value.get_depth()==0 && value.get_width()==0 &&
            value.get_cvalue().equals(expected));
    };
    run(make({"A","B","C"}),string_encoded_array(", "),false,"A, B, C");
    run(make({"A","B","C"}),make({"/","+"}),false,"A/B+C");
    run(make({"A","B","C","D","E"}),make({"/","+"}),false,"A/B+C/D+E");
    run(make({"A","","C","D"}),make({"x","y","z"}),false,"AyCzD");
    run(make({"duck","frog","lion","elephant"}),make({"&",",","featuring"}),true,
        "duck & frog, lion featuring elephant");
    run(make({"A","B","C","D","E"}),make({"&"}),true,"A & B & C & D & E");
    run(make({"A","","C","D"}),make({"&",",","feat."}),true,"A, C feat. D");
    run(make({"A","B","C"}),string_encoded_array(""),false,"ABC");
    run(make({"","A",""}),make({}),false,"A");
    const auto deny=[&](const string_encoded_array& delim,bool names) {
        auto value=make({"A","B"});
        const pfc::string8 before=value.get_cvalue();
        bool caught=false;
        try { if (names) value.joinnames(delim); else value.join(delim); }
        catch (const string_encoding_exception&) { caught=true; }
        check(caught && value.get_depth()==1 && value.get_width()==2 &&
            value.get_cvalue().equals(before.get_ptr()));
    };
    deny(make({}),false);
    deny(make({}),true);
    const auto nested=make({"\x01" "x" "\x03"});
    deny(nested,true);
    auto alias=make({"A","B","C"});
    alias.join(alias);
    check(alias.get_depth()==0 && alias.get_width()==0 && alias.get_cvalue().equals("AABBC"));
    alias=make({"A","B","C"});
    alias.join(alias.get_citem(0));
    check(alias.get_depth()==0 && alias.get_width()==0 && alias.get_cvalue().equals("AABAC"));
    run(make({"Bj\xC3\xB6rk","R\xC3\xB6yksopp"}),string_encoded_array(" & "),false,
        "Bj\xC3\xB6rk & R\xC3\xB6yksopp");
    return checks;
}

std::size_t run_branch_state_qa() {
    std::size_t checks=0;
    const auto check=[&](bool ok) {
        if (!ok) throw std::runtime_error("Native branch state regression failed");
        ++checks;
    };
    const auto make=[](std::initializer_list<const char*> items) {
        pfc::array_t<pfc::string8> values;
        for (const char* item:items) values.append_single(pfc::string8(item));
        return string_encoded_array(values);
    };
    const auto encoded=[](std::initializer_list<std::string> items) {
        std::string result(1,static_cast<char>(LIST_START));
        bool first=true;
        for(const auto& item:items) {
            if(!first) result+=static_cast<char>(LIST_SEP);
            result+=item;
            first=false;
        }
        result+=static_cast<char>(LIST_END);
        return result;
    };
    auto value=make({"",""});
    value.count();
    check(value.get_width()==2 && value.get_cvalue().equals(encoded({"",""}).c_str()));
    value=make({"a","b"});
    value.filter(string_encoded_array("absent"));
    check(value.get_width()==2 && value.get_cvalue().equals(encoded({"a","b"}).c_str()));
    value=make({});
    check(value.get_width()==0 && value.get_cvalue().equals(encoded({}).c_str()));
    value.extend(make({"b"}));
    check(value.get_width()==1 && value.get_cvalue().equals(encoded({"b"}).c_str()));
    value.extend(make({}));
    check(value.get_width()==1 && value.get_cvalue().equals(encoded({"b"}).c_str()));
    value.extend(make({"c","d"}));
    check(value.get_width()==3 && value.get_cvalue().equals(encoded({"b","c","d"}).c_str()));
    value.extend(value);
    check(value.get_width()==6 && value.get_cvalue().equals(encoded({"b","c","d","b","c","d"}).c_str()));
    const auto inner=encoded({"a"});
    const auto expected=encoded({encoded({"a","b"})});
    for (int mode=0;mode<2;++mode) {
        value=make({inner.c_str()});
        const pfc::string8 prior=value.get_cvalue();
        check(prior.equals(encoded({inner}).c_str()));
        value.get_item_unsafe(0).append_item(string_encoded_array("b"));
        if (mode==0) value.filter(make({"absent"}));
        else value.replace(string_encoded_array("absent"),string_encoded_array("x"));
        check(value.get_depth()==2 && value.get_cvalue().equals(expected.c_str()));
    }
    value=make({"8","6"});
    const pfc::string8 before=value.get_cvalue();
    bool caught=false;
    try { value.multi_div(make({"2","0"})); }
    catch(const string_encoding_exception&) { caught=true; }
    // Partial mutation is still local and must serialize accurately; no rollback claim.
    check(caught && before.equals(encoded({"8","6"}).c_str()) &&
        value.get_cvalue().equals(encoded({"4","6"}).c_str()));
    const string_encoded_array invalid("["), pattern("a"), replacement("z");
    string_encoded_array replace_error("abc"), search_error("abc");
    replace_error.replace_exp(invalid,replacement);
    search_error.search_exp(invalid);
    const std::string re(replace_error.get_cvalue().c_str()), se(search_error.get_cvalue().c_str());
    check(!re.empty() && re!="abc" && !se.empty() && se!="abc");
    const auto nested=encoded({"abc","xyz"});
    const auto initial=encoded({nested,"a"});
    value=make({nested.c_str(),"a"});
    check(value.get_cvalue().equals(initial.c_str()));
    value.replace_exp(invalid,replacement);
    check(value.get_depth()==2 && value.get_cvalue().equals(encoded({encoded({re,re}),re}).c_str()));
    value=make({nested.c_str(),"a"});
    (void)value.get_cvalue();
    value.search_exp(invalid);
    check(value.get_depth()==2 && value.get_cvalue().equals(encoded({encoded({se,se}),se}).c_str()));
    value=make({nested.c_str(),"a"});
    value.replace_exp(pattern,replacement);
    check(value.get_cvalue().equals(encoded({encoded({"zbc","xyz"}),"z"}).c_str()));
    value=make({nested.c_str(),"a"});
    value.replace_exp(pattern,pattern);
    check(value.get_cvalue().equals(initial.c_str()));
    value=make({nested.c_str(),"a"});
    value.search_exp(pattern);
    check(value.get_cvalue().equals(encoded({encoded({"1",""}),"1"}).c_str()));
    value=make({"abc","xyz"});
    (void)value.get_cvalue();
    value.replace_exp(make({"[","x"}),replacement);
    check(value.get_cvalue().equals(encoded({re,"zyz"}).c_str()));

    // Binary: a failed inner division must not leave the outer encoding stale.
    const auto dividends=encoded({"8","6"}), divisors=encoded({"2","0"});
    value=make({dividends.c_str(),"12"});
    const pfc::string8 nested_before=value.get_cvalue();
    caught=false;
    try { value.multi_div(make({divisors.c_str(),"3"})); }
    catch(const string_encoding_exception&) { caught=true; }
    check(caught && nested_before.equals(encoded({dividends,"12"}).c_str()));
    check(value.get_depth()==2 && value.get_cvalue().equals(encoded({encoded({"4","6"}),"12"}).c_str()));

    // Unary: collapse a deeper subtree before a later shallow sum fails.
    const auto numbers=encoded({encoded({"2","3"})}), bad_numbers=encoded({"bad"});
    value=make({numbers.c_str(),bad_numbers.c_str()});
    const pfc::string8 sum_before=value.get_cvalue();
    caught=false;
    try { value.sum(); } catch(const string_encoding_exception&) { caught=true; }
    check(caught && sum_before.equals(encoded({numbers,bad_numbers}).c_str()));
    check(value.get_depth()==2 && value.get_cvalue().equals(encoded({encoded({"5"}),bad_numbers}).c_str()));

    // Ternary: the first scalar replacement succeeds before a later array
    // parameter is rejected at a nested scalar.
    const auto nested_find=encoded({"a",encoded({"x"})});
    value=make({nested.c_str(),"tail"});
    const pfc::string8 replace_before=value.get_cvalue();
    caught=false;
    try { value.replace(make({nested_find.c_str(),"t"}),replacement); }
    catch(const string_encoding_exception&) { caught=true; }
    check(caught && replace_before.equals(encoded({nested,"tail"}).c_str()));
    check(value.get_depth()==2 && value.get_cvalue().equals(encoded({encoded({"zbc","xyz"}),"tail"}).c_str()));
    return checks;
}

void run_populated_search_gui_qa() {
    const char* actions = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!actions || std::string(actions) != "true" || !runner || !location)
        throw std::runtime_error("Synthetic GUI model allowed only in ephemeral runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Synthetic GUI evidence must remain under runner temp.");
    if (!g_discogs || !g_discogs->find_release_dialog)
        throw std::runtime_error("Native Discogger Find Releases is not open.");
    // Failures inside the original foobar GUI command are caught by the
    // component's command dispatcher. Export only this runner-local diagnostic
    // so the host CI reports the actual failed native assertion instead of
    // timing out on a missing success marker.
    std::pair<size_t, size_t> counts;
    std::size_t cache_checks = 0;
    std::size_t hits[4]{};
    long long replay_us = -1;
    std::size_t eviction_checks = 0;
    std::size_t gzip_checks = 0;
    std::size_t stream_checks = 0;
    std::size_t store_checks = 0;
    std::size_t formatter_bounds_checks = 0;
    std::size_t formatter_arithmetic_checks = 0;
    std::size_t encoded_array_checks = 0;
    std::size_t join_delimiter_checks = 0;
    std::size_t branch_state_checks = 0;
    try {
        store_checks = run_persistent_store_qa();
        if (store_checks != 11) throw std::runtime_error("Missing original persistent store checks");
        run_metadata_preset_qa();
        ILOD_preview_leading::runner_qa_review_columns();
        ILOD_preview::runner_qa_stale_rows();
        CPreviewLeadingTagDialog::runner_qa_layout();
        formatter_bounds_checks = run_formatter_bounds_qa();
        if (formatter_bounds_checks != 23) throw std::runtime_error("Missing original titleformat boundary checks");
        formatter_arithmetic_checks = run_formatter_arithmetic_qa();
        if (formatter_arithmetic_checks != 21) throw std::runtime_error("Missing original titleformat arithmetic checks");
        encoded_array_checks = run_encoded_array_qa();
        if (encoded_array_checks != 98) throw std::runtime_error("Missing original encoded array checks");
        join_delimiter_checks = run_join_delimiter_qa();
        if (join_delimiter_checks != 15) throw std::runtime_error("Missing original join delimiter checks");
        branch_state_checks = run_branch_state_qa();
        if (branch_state_checks != 26) throw std::runtime_error("Missing original branch state checks");
        stream_checks = discogger_http_qa::run<MemoryBlock>(folder / "native-http-stream");
        if (stream_checks != 22) throw std::runtime_error("Missing original PFC HTTP stream/publication checks");
        gzip_checks = run_gzip_response_fixture(myUncompress);
        if (gzip_checks != 12) throw std::runtime_error("Missing original gzip response checks");
        DiscogsInterface isolated;
        isolated.runner_cache_profile(hits);
        if (hits[0] || hits[1] != 32 || hits[2] != 16 || hits[3]) throw std::runtime_error("Cache hit profile");
        runner_preview_geometry(folder);
        cache_checks = isolated.runner_test_cache_lookup();
        if (cache_checks != 11) throw std::runtime_error("Missing original cache lookup checks");
        replay_us = isolated.fetcher->runner_test_search_reuse();
        eviction_checks = isolated.runner_test_cache_eviction();
        if (eviction_checks != 28) throw std::runtime_error("Missing original cache eviction checks");
        counts = g_discogs->find_release_dialog->runner_qa_populated_search_rows();
    } catch (const std::exception& e) {
        const auto diagnostic = folder / "qa-populated-gui-error.txt";
        std::ofstream out(diagnostic, std::ios::binary | std::ios::trunc);
        if (out) { out << e.what() << '\n'; out.flush(); }
        throw;
    } catch (...) {
        const auto diagnostic = folder / "qa-populated-gui-error.txt";
        std::ofstream out(diagnostic, std::ios::binary | std::ios::trunc);
        if (out) { out << "unknown native GUI QA exception\n"; out.flush(); }
        throw;
    }
    if (counts.first != 1 || counts.second != 5)
        throw std::runtime_error("Native GUI did not populate one artist and five releases.");
    const auto evidence = folder / "qa-populated-gui.txt";
    if (std::filesystem::exists(evidence))
        throw std::runtime_error("Synthetic GUI evidence already existed.");
    std::ofstream out(evidence);
    if (!out) throw std::runtime_error("Could not write synthetic GUI evidence.");
    out << "ARTISTS=1\\nRELEASES=5\\nTRACK_SELECTION_RECOVERY=PASS\\n";
    discogger_timing::report(out);
    out << "R99_REPLAY_US=" << replay_us << "\n";
    out << "CACHE_HITS=" << hits[0] << "," << hits[1] << "," << hits[2] << "," << hits[3] << "\n";
    out << "PREVIEW_RENDER=PASS shapes=3\n";
    out << "MEMORY_CACHE_LOOKUP=PASS checks=" << cache_checks << " reads=3000\\n";
    out << "MEMORY_CACHE_EVICTION=PASS checks=" << eviction_checks << "\n";
    out << "ORIGINAL_GZIP_RESPONSE=PASS checks=" << gzip_checks << "\\n";
    out << "HTTP_STREAM=PASS checks=" << stream_checks << "\\n";
    out << "MATCHING_TOPOLOGY=PASS cases=4\\n";
    out << "AUTOFILL_IDENTITY=PASS cases=12\\n";
    out << "TRACKER_IDENTITY=PASS\n";
    out << "TREE_COORDINATE=PASS cases=10\\n";
    out << "PERSISTENT_STORE=PASS checks=" << store_checks << " writes=1000\\n";
    out << "FORMATTER_BOUNDS=PASS checks=" << formatter_bounds_checks << "\\n";
    out << "FORMATTER_ARITHMETIC=PASS checks=" << formatter_arithmetic_checks << "\\n";
    out << "ENCODED_ARRAY=PASS checks=" << encoded_array_checks << "\\n";
    out << "JOIN_DELIMITER=PASS checks=" << join_delimiter_checks << "\\n";
    out << "BRANCH_STATE=PASS checks=" << branch_state_checks << "\\n";
    out << "TREE_FORMATTER_IDENTITY=PASS\\n";
    out << "FULL_VERSION_MEMBERSHIP=PASS\n";
    out << "TREE_VERSION_INSERT=PASS\n";
    out << "TREE_VERSION_REPLACEMENT=PASS\n";
    out << "VERSION_EXPAND_ADMISSION=PASS\n";
    out << "MASTER_VERSION_SCOPE=PASS\n";
    out.flush();
    if (!out) throw std::runtime_error("Could not flush synthetic GUI evidence.");
}


void run_live_search_probe_qa() {
    const char* actions = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!actions || std::string(actions) != "true" || !runner || !location)
        throw std::runtime_error("Live GUI inspection allowed only in ephemeral runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Live GUI evidence must remain under runner temp.");
    if (!g_discogs || !g_discogs->find_release_dialog)
        throw std::runtime_error("Native Find Releases dialog is absent.");
    std::string expected_release_id = "38012673";
    const auto requested_id_file = folder / "qa-live-expected-id.txt";
    if (std::filesystem::exists(requested_id_file)) {
        if (!std::filesystem::is_regular_file(requested_id_file) ||
            std::filesystem::is_symlink(requested_id_file))
            throw std::runtime_error("Unsafe public release QA selector.");
        std::ifstream input(requested_id_file);
        if (!input || !std::getline(input, expected_release_id))
            throw std::runtime_error("Unreadable public release QA selector.");
        std::string extra;
        if (std::getline(input, extra))
            throw std::runtime_error("Multi-line public release QA selector.");
        // The 14 independent API-cohort cases do not include the initial
        // Estiva baseline or the fifth mandatory Quivver GUI-only release.
        // Permit these two fixed public release identities without expanding
        // API probing or admitting arbitrary selector input.
        bool allowed = expected_release_id == "38012673" ||
                       expected_release_id == "35534398";
        for (const auto& entry : discogger_live_corpus_qa::cases) {
            if (expected_release_id == std::to_string(entry.expected_release_id)) {
                allowed = true;
                break;
            }
        }
        if (!allowed)
            throw std::runtime_error("Unrecognized public release QA selector.");
    }
    const auto counts = g_discogs->find_release_dialog->runner_qa_live_search_probe(expected_release_id.c_str());
    // Independent read-only requests distinguish OAuth/transport failures from
    // actual Discogger UI and result-model failures. Never record API bodies.
    // The initial Estiva baseline already authenticates and probes the full
    // public API cohort. Matrix probes must inspect only the native GUI state:
    // repeating a synchronous OAuth request on the foobar UI thread for every
    // case can stall evidence publication under network throttling.
    unsigned identity_ok = 0;
    if (expected_release_id == "38012673") {
        try {
            abort_callback_dummy abort;
            pfc::string8 body;
            discogs_interface->fetcher->fetch_html(
                "https://api.discogs.com/oauth/identity", "", body, abort);
            JSONParser parsed(body);
            const json_t* username = json_object_get(parsed.root, "username");
            identity_ok = json_is_string(username) && json_string_length(username) > 0 ? 1u : 0u;
        } catch (...) {}
    }
    const auto probe_search = [](const char* params, long long expected_id) -> std::array<unsigned, 4> {
        // [0]=valid results, [1]=total hits, [2]=target on this page,
        // [3]=advertised pages. Keep OAuth bodies and queries out of logs.
        std::array<unsigned, 4> result{0, 0, 0, 0};
        try {
            abort_callback_dummy abort;
            pfc::string8 body;
            discogs_interface->fetcher->fetch_html(
                "https://api.discogs.com/database/search", params, body, abort);
            JSONParser parsed(body);
            const json_t* rows = json_object_get(parsed.root, "results");
            if (!json_is_array(rows)) return result;
            result[0] = 1;
            result[1] = static_cast<unsigned>(
                parsed.get_object_int("pagination", "items"));
            const json_t* pagination = json_object_get(parsed.root, "pagination");
            const json_t* pages = json_object_get(pagination, "pages");
            if (json_is_integer(pages)) {
                const json_int_t page_count = json_integer_value(pages);
                if (page_count > 0 && page_count <= 100000)
                    result[3] = static_cast<unsigned>(page_count);
            }
            for (size_t i = 0; i < json_array_size(rows); ++i) {
                const json_t* record = json_array_get(rows, i);
                const json_t* id = json_object_get(record, "id");
                if (json_is_integer(id) && json_integer_value(id) == expected_id)
                    result[2] = 1;
            }
        } catch (...) {}
        return result;
    };
    std::array<unsigned, 4> api_exact{0, 0, 0, 0}, api_broad{0, 0, 0, 0};
    // These fixed API baselines belong to the Estiva reference, not to each
    // independently selected native GUI case (limit request load).
    if (expected_release_id == "38012673") {
        api_exact = probe_search(
            "artist=Estiva&title=Via%20Balearia&per_page=100&page=1", 38012673);
        api_broad = probe_search(
            "q=%22Via%20Balearia%22&per_page=100&page=1", 38012673);
    }
    // Independent public-search cohort: eleven diverse identities plus three
    // original user-reported missing releases,
    // including collaborations, ampersands, UTF-8 and punctuation. Use actual
    // authenticated API requests only in the known-positive live-GUI probe,
    // never again in the empty-result probe (avoids duplicate rate-limit load).
    unsigned cohort_ok = 0, cohort_nonempty = 0, cohort_known = 0;
    unsigned cohort_nonempty_mask = 0, cohort_known_mask = 0;
    // QA-only bounded diagnostics for absent first-page IDs. These do not
    // alter the original fourteen-request first-page evidence or the native
    // GUI search path. At most three extra page-two requests per architecture.
    unsigned cohort_page2_attempt_mask = 0, cohort_page2_ok_mask = 0;
    unsigned cohort_page2_known_mask = 0, cohort_page2_requests = 0;
    unsigned cohort_sunmoon_targeted_ok = 0, cohort_sunmoon_targeted_known = 0;
    const unsigned cohort_total = static_cast<unsigned>(discogger_live_corpus_qa::cases.size());
    if (counts[1] != 0 && expected_release_id == "38012673") {
        for (unsigned i = 0; i < cohort_total; ++i) {
            const auto& entry = discogger_live_corpus_qa::cases[i];
            const auto evidence = probe_search(entry.encoded_search_params, entry.expected_release_id);
            cohort_ok += evidence[0];
            if (evidence[0] && evidence[1] > 0) {
                ++cohort_nonempty;
                cohort_nonempty_mask |= (1u << i);
            }
            if (evidence[2] != 0) {
                ++cohort_known;
                cohort_known_mask |= (1u << i);
            } else if (evidence[0]) {
                // Diagnose pagination and query specificity separately. A
                // missing ID on page 1 is NOT proof it exists on page 2.
                if (evidence[3] >= 2 && cohort_page2_requests < 3) {
                    std::string page_two(entry.encoded_search_params);
                    const std::string suffix = "&page=1";
                    if (page_two.size() >= suffix.size() &&
                        page_two.compare(page_two.size() - suffix.size(),
                            suffix.size(), suffix) == 0) {
                        page_two.replace(page_two.size() - suffix.size(),
                            suffix.size(), "&page=2");
                        ++cohort_page2_requests;
                        cohort_page2_attempt_mask |= (1u << i);
                        const auto page_two_result =
                            probe_search(page_two.c_str(), entry.expected_release_id);
                        if (page_two_result[0]) cohort_page2_ok_mask |= (1u << i);
                        if (page_two_result[2]) cohort_page2_known_mask |= (1u << i);
                    }
                }
                // The historically unstable broad "Sun & Moon" query has
                // no artist filter. Compare it with a structured, release-only
                // query; never upgrade that diagnostic to a successful match.
                if (entry.expected_release_id == 2783977) {
                    const auto targeted = probe_search(
                        "artist=Above%20%26%20Beyond&release_title=Sun%20%26%20Moon&type=release&per_page=100&page=1",
                        entry.expected_release_id);
                    cohort_sunmoon_targeted_ok = targeted[0];
                    cohort_sunmoon_targeted_known = targeted[2];
                }
            }
        }
    }
    const auto evidence = folder / "qa-live-search-probe.txt";
    if (std::filesystem::exists(evidence))
        throw std::runtime_error("Live GUI evidence already existed.");
    std::ofstream out(evidence);
    if (!out) throw std::runtime_error("Could not write live GUI evidence.");
    // Counts and fixed public release identity only. Never record query,
    // headers, OAuth values, responses, profile data or arbitrary error text.
    out << "ARTISTS=" << counts[0] << '\n'
        << "KNOWN_RELEASE_MATCHES=" << counts[1] << '\n'
        << "TREE=" << counts[2] << '\n'
        << "BUTTON=" << discogger_live_search_qa::button.load() << '\n'
        << "INPUT_NONEMPTY=" << discogger_live_search_qa::input_nonempty.load() << '\n'
        << "INPUT_NONEMPTY_CALLS=" << discogger_live_search_qa::input_nonempty_calls.load() << '\n'
        << "INPUT_EMPTY_CALLS=" << discogger_live_search_qa::input_empty_calls.load() << '\n'
        << "INPUT_MEMBER_VALID=" << discogger_live_search_qa::input_member_valid.load() << '\n'
        << "INPUT_HWND_MATCH=" << discogger_live_search_qa::input_hwnd_match.load() << '\n'
        << "INPUT_MEMBER_LENGTH=" << discogger_live_search_qa::input_member_length.load() << '\n'
        << "INPUT_LIVE_LENGTH=" << discogger_live_search_qa::input_live_length.load() << '\n'
        << "PARSED_FIELDS=" << discogger_live_search_qa::parsed_fields.load() << '\n'
        << "QUERY_MINIMAL=" << discogger_live_search_qa::query_minimal.load() << '\n'
        << "QUERY_DETECTED=" << discogger_live_search_qa::query_detected.load() << '\n'
        << "ALT_MODE=" << discogger_live_search_qa::alt_mode.load() << '\n'
        << "REPEAT_QUERY=" << discogger_live_search_qa::repeat_query.load() << '\n'
        << "EARLY_EXIT=" << discogger_live_search_qa::early_exit.load() << '\n'
        << "ROUTED=" << discogger_live_search_qa::routed.load() << '\n'
        << "WORKER_STARTED=" << discogger_live_search_qa::worker_started.load() << '\n'
        << "WORKER_ADVANCED=" << discogger_live_search_qa::worker_advanced.load() << '\n'
        << "WORKER_SUCCESS=" << discogger_live_search_qa::worker_success.load() << '\n'
        << "WORKER_ERROR=" << discogger_live_search_qa::worker_error.load() << '\n'
        << "WORKER_ABORT=" << discogger_live_search_qa::worker_abort.load() << '\n'
        << "RESPONSE_PAGES=" << discogger_live_search_qa::response_pages.load() << '\n'
        << "RESPONSE_ITEMS=" << discogger_live_search_qa::response_items.load() << '\n'
        << "PARSED_MASTERS=" << discogger_live_search_qa::parsed_masters.load() << '\n'
        << "PARSED_RELEASES=" << discogger_live_search_qa::parsed_releases.load() << '\n'
        << "QUERY_LIMIT=" << discogger_live_search_qa::query_limit.load() << '\n'
        << "WORKER_PHASE=" << discogger_live_search_qa::worker_phase.load() << '\n'
        << "FALLBACK_ATTEMPTS=" << discogger_live_search_qa::fallback_attempts.load() << '\n'
        << "PREVIEW_ATTEMPTS=" << discogger_live_search_qa::preview_attempts.load() << '\n'
        << "PREVIEW_SUCCESSES=" << discogger_live_search_qa::preview_successes.load() << '\n'
        << "HTTP_SERVER_RETRIES=" << discogger_live_search_qa::http_server_retries.load() << '\n'
        << "API_IDENTITY=" << identity_ok << '\n'
        << "API_EXACT_OK=" << api_exact[0] << '\n'
        << "API_EXACT_ITEMS=" << api_exact[1] << '\n'
        << "API_EXACT_KNOWN=" << api_exact[2] << '\n'
        << "API_BROAD_OK=" << api_broad[0] << '\n'
        << "API_BROAD_ITEMS=" << api_broad[1] << '\n'
        << "API_BROAD_KNOWN=" << api_broad[2] << '\n'
        << "API_COHORT_TOTAL=" << (counts[1] != 0 && expected_release_id == "38012673" ? cohort_total : 0) << '\n'
        << "API_COHORT_OK=" << cohort_ok << '\n'
        << "API_COHORT_NONEMPTY=" << cohort_nonempty << '\n'
        << "API_COHORT_KNOWN=" << cohort_known << '\n'
        << "API_COHORT_MASK=" << cohort_nonempty_mask << '\n'
        << "API_COHORT_KNOWN_MASK=" << cohort_known_mask << '\n'
        << "API_COHORT_PAGE2_ATTEMPT_MASK=" << cohort_page2_attempt_mask << '\n'
        << "API_COHORT_PAGE2_OK_MASK=" << cohort_page2_ok_mask << '\n'
        << "API_COHORT_PAGE2_KNOWN_MASK=" << cohort_page2_known_mask << '\n'
        << "API_COHORT_SUNMOON_TARGETED_OK=" << cohort_sunmoon_targeted_ok << '\n'
        << "API_COHORT_SUNMOON_TARGETED_KNOWN=" << cohort_sunmoon_targeted_known << '\n';
    out.flush();
    if (!out) throw std::runtime_error("Could not flush live GUI evidence.");
}

void run_disposable_stale_disk_qa() {
    const char* github = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!github || std::string(github) != "true" || !runner || !location)
        throw std::runtime_error("Stale physical metadata QA requires an ephemeral runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Unsafe synthetic stale-metadata test directory.");
    const auto mp3 = folder / "synthetic-metadata.mp3";
    if (!std::filesystem::is_regular_file(mp3) || std::filesystem::is_symlink(mp3))
        throw std::runtime_error("Stale metadata fixture missing or unsafe.");
    const auto pathUnits = mp3.u8string();
    const std::string url = "file://" + std::string(pathUnits.begin(), pathUnits.end());
    metadb_handle_ptr handle = metadb::get()->handle_create(url.c_str(), 0);
    if (!handle || handle->get_subsong_index() != 0)
        throw std::runtime_error("Stale metadata host handle unavailable.");
    metadb_handle_list targets;
    targets.add_item(handle);
    auto manager = std::make_shared<file_info_manager>(targets);
    if (!manager->read_infos())
        throw std::runtime_error("Cannot read disposable original MP3 tags.");
    manager->invalidate_all();
    manager->get_item(0).meta_set("DISCOGGER_QA_STALE", "MUST_NOT_COMMIT");
    manager->validate_item(0);

    // Simulate an independent tag editor changing the file AFTER Discogger
    // captured its snapshot but BEFORE Discogger schedules a write.
    abort_callback_dummy abort;
    service_ptr_t<input_info_writer> other_editor;
    input_entry::g_open_for_info_write(other_editor, nullptr, url.c_str(), abort);
    file_info_impl external_tags;
    other_editor->get_info(0, external_tags, abort);
    external_tags.meta_set("DISCOGGER_QA_EXTERNAL_CHANGE", "PRESERVE");
    other_editor->set_info(0, external_tags, abort);
    other_editor->commit(abort);
    other_editor.release();

    auto read_file = [&mp3]() {
        std::ifstream stream(mp3, std::ios::binary);
        if (!stream) throw std::runtime_error("Stale QA failed to open synthetic MP3.");
        return std::string(std::istreambuf_iterator<char>(stream),
                           std::istreambuf_iterator<char>());
    };
    const auto expected_bytes = read_file();
    const auto expected_mtime = std::filesystem::last_write_time(mp3);
    bool stale_rejected = false;
    try {
        auto lease = discogger_write_safety::acquire_physical_write_lease();
        if (!lease) throw std::runtime_error("Stale metadata write lease unavailable.");
        manager->write_infos({}, std::move(lease), false);
    } catch (const foo_discogs_exception&) {
        stale_rejected = true;
    }
    if (!stale_rejected ||
        expected_bytes != read_file() ||
        expected_mtime != std::filesystem::last_write_time(mp3))
        throw std::runtime_error("Outdated physical snapshot reached metadata writer.");
    service_ptr_t<input_info_reader> verify_reader;
    input_entry::g_open_for_info_read(verify_reader, nullptr, url.c_str(), abort);
    file_info_impl after;
    verify_reader->get_info(0, after, abort);
    if (after.meta_get_count_by_name("DISCOGGER_QA_EXTERNAL_CHANGE") != 1 ||
        after.meta_get_count_by_name("DISCOGGER_QA_STALE") != 0)
        throw std::runtime_error("Fresh external edits or stale write rejection were lost.");
    // Original manager: identical physical bytes/tags and restored timestamp
    // cannot authorize reuse of a preview after the file object was replaced.
    const auto identity_file = folder / "metadata-snapshot-identity.mp3";
    const auto identity_replacement = folder / "metadata-snapshot-replacement.mp3";
    if (std::filesystem::exists(identity_file) || std::filesystem::exists(identity_replacement))
        throw std::runtime_error("Identity snapshot fixture already exists");
    std::filesystem::copy_file(mp3, identity_file);
    const auto identity_url = "file://" + discogger_native_identity_qa::utf8_path(identity_file);
    metadb_handle_list identity_targets;
    identity_targets.add_item(metadb::get()->handle_create(identity_url.c_str(), 0));
    auto identity_manager = std::make_shared<file_info_manager>(identity_targets);
    const auto submissions_before = discogger_qa_writer_submissions;
    const auto stage_identity_noop = [&] {
        if (!identity_manager->read_infos()) throw std::runtime_error("Cannot read identity snapshot MP3");
        identity_manager->invalidate_all();
        identity_manager->validate_item(0);
    };
    stage_identity_noop();
    bool unchanged_callback = false;
    {
        auto lease = discogger_write_safety::acquire_physical_write_lease();
        if (!lease) throw std::runtime_error("Identity no-op lease unavailable");
        identity_manager->write_infos([&] { unchanged_callback = true; }, std::move(lease));
    }
    if (!unchanged_callback) throw std::runtime_error("Unchanged identity no-op was rejected");
    if (discogger_qa_writer_submissions != submissions_before)
        throw std::runtime_error("Unchanged physical target submitted to writer");
    stage_identity_noop();
    const auto identity_bytes = discogger_native_identity_qa::read(identity_file);
    const auto identity_time = std::filesystem::last_write_time(identity_file);
    std::filesystem::copy_file(identity_file, identity_replacement);
    if (!MoveFileExW(identity_replacement.c_str(), identity_file.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Cannot replace synthetic MP3 identity");
    std::filesystem::last_write_time(identity_file, identity_time);
    bool replaced_rejected = false, replaced_callback = false;
    try {
        auto lease = discogger_write_safety::acquire_physical_write_lease();
        if (!lease) throw std::runtime_error("Replacement identity lease unavailable");
        identity_manager->write_infos([&] { replaced_callback = true; }, std::move(lease));
    } catch (const foo_discogs_exception& e) {
        replaced_rejected = std::string(e.what()).find("physical file identity changed since preview") != std::string::npos;
    }
    if (!replaced_rejected || replaced_callback ||
        discogger_native_identity_qa::read(identity_file) != identity_bytes ||
        std::filesystem::last_write_time(identity_file) != identity_time)
        throw std::runtime_error("Original metadata manager accepted a replaced snapshot or changed fixture bytes");
    stage_identity_noop();
    bool refreshed_callback = false;
    {
        auto lease = discogger_write_safety::acquire_physical_write_lease();
        if (!lease) throw std::runtime_error("Refreshed identity lease unavailable");
        identity_manager->write_infos([&] { refreshed_callback = true; }, std::move(lease));
    }
    if (!refreshed_callback) throw std::runtime_error("Fresh physical identity snapshot did not recover");
    log_msg("DISCOGGER_NATIVE_METADATA_SNAPSHOT_IDENTITY=PASS unchanged_noop replaced_denied fresh_read_recovery");
    const auto marker = folder / "qa-stale-disk-rejected.txt";
    if (std::filesystem::exists(marker))
        throw std::runtime_error("Stale QA evidence unexpectedly pre-existing.");
    std::ofstream out(marker);
    if (!out) throw std::runtime_error("Cannot record stale-physical rejection.");
    out << "STALE=REJECTED\\nEXTERNAL=RETAINED\\n";
    out.flush();
    if (!out) throw std::runtime_error("Cannot flush stale-physical rejection.");
}


void run_disposable_unapproved_removal_qa() {
    const char* github = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* directory = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!github || std::string(github) != "true" || !runner || !directory)
        throw std::runtime_error("Destructive-edit QA requires isolated Actions runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(directory));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Destructive-edit QA folder lies outside runner temp.");
    const auto file = folder / "synthetic-embedded.flac";
    if (!std::filesystem::is_regular_file(file) || std::filesystem::is_symlink(file))
        throw std::runtime_error("Missing safe synthetic FLAC.");
    const auto utf = file.u8string();
    const std::string path(utf.begin(), utf.end());
    metadb_handle_ptr handle = metadb::get()->handle_create(("file://" + path).c_str(), 0);
    if (!handle || handle->get_subsong_index() != 0)
        throw std::runtime_error("Invalid physical synthetic FLAC.");
    metadb_handle_list selection;
    selection.add_item(handle);
    const char* removals[] = {"GENRE", "CUESHEET"};
    for (const auto field : removals) {
        auto manager = std::make_shared<file_info_manager>(selection);
        if (!manager->read_infos())
            throw std::runtime_error("Cannot read pristine physical FLAC metadata.");
        manager->invalidate_all();
        auto& info = manager->get_item(0);
        if (info.meta_get_count_by_name(field) == 0)
            throw std::runtime_error("Synthetic FLAC lacks required removal test field.");
        info.meta_remove_field(field);
        manager->validate_item(0);
        bool denied = false;
        try {
            auto lease = discogger_write_safety::acquire_physical_write_lease();
            if (!lease) throw std::runtime_error("Destructive-edit QA write lease unavailable.");
            manager->write_infos({}, std::move(lease), false);
        } catch (const foo_discogs_exception&) { denied = true; }
        if (!denied)
            throw std::runtime_error("Unapproved physical metadata removal was not denied.");
    }
    const auto marker = folder / "qa-unapproved-removal-denied.txt";
    if (std::filesystem::exists(marker))
        throw std::runtime_error("Existing destructive-edit QA marker.");
    std::ofstream out(marker);
    if (!out) throw std::runtime_error("Cannot record destructive-edit denial.");
    out << "GENRE=DENIED\nCUESHEET=DENIED\n";
    out.flush();
    if (!out) throw std::runtime_error("Cannot flush destructive-edit evidence.");
}


void run_disposable_partial_write_audit_qa() {
    // Inject a second-file failure AFTER a REAL first-file physical commit.
    // This exercises the production readback on an isolated host; it is not
    // an induced failure of metadb_io::update_info_async_simple itself.
    const char* actions = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!actions || std::string(actions) != "true" || !runner || !location)
        throw std::runtime_error("Partial write audit requires isolated Actions runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Unsafe partial write audit directory.");

    // Create the disposable second target BEFORE it becomes part of the selection.
    const auto source_flac = folder / "synthetic-embedded.flac";
    if (!std::filesystem::is_regular_file(source_flac) || std::filesystem::is_symlink(source_flac))
        throw std::runtime_error("Unsafe partial recovery source");
    const auto unresolved = folder / "retry-second.flac";
    std::filesystem::copy_file(source_flac, unresolved);
    const char* filenames[] = {"synthetic-metadata.mp3", "retry-second.flac"};
    metadb_handle_list selection;
    std::string paths[2];
    for (size_t i = 0; i < 2; ++i) {
        const auto file = folder / filenames[i];
        if (!std::filesystem::is_regular_file(file) || std::filesystem::is_symlink(file))
            throw std::runtime_error("Partial audit synthetic fixture missing or unsafe.");
        const auto units = file.u8string();
        paths[i] = "file://" + std::string(units.begin(), units.end());
        auto handle = metadb::get()->handle_create(paths[i].c_str(), 0);
        if (!handle || handle->get_subsong_index() != 0)
            throw std::runtime_error("Could not open safe physical QA target.");
        selection.add_item(handle);
    }
    auto manager = std::make_shared<file_info_manager>(selection);
    if (!manager->read_infos())
        throw std::runtime_error("Partial QA could not read original physical metadata.");
    manager->invalidate_all();
    discogger_async_tag_payload payload;
    payload.items_to_update.set_size(2);
    payload.infos_to_write.set_size(2);
    payload.original_infos.set_size(2);
    for (size_t i = 0; i < 2; ++i) {
        file_info_impl proposed = manager->get_item(i);
        proposed.meta_set("DISCOGGER_QA_PARTIAL", i == 0 ? "FIRST" : "SECOND");
        payload.items_to_update[i] = selection[i];
        payload.original_infos[i] = payload.original_copies.append_copy(manager->get_item(i));
        payload.infos_to_write[i] = payload.staged_infos.append_copy(proposed);
    }
    {
        auto identify = discogger_write_safety::make_artwork_native_identity_reader();
        for (const auto& path : paths) {
            const auto id = identify(path.c_str());
            if (id.empty()) throw std::runtime_error("Missing native submission witness.");
            payload.submitted_identities.push_back(id);
        }
    }
    payload.submitted_count = 2;
    const auto before_audit = discogger_audit_failed_write(payload);
    if (before_audit.original != 2 || before_audit.count() != 2 ||
        before_audit.identity_retained != 2 || before_audit.identity_rebound != 0)
        throw std::runtime_error(
            "Physical baseline mismatch: original=" + std::to_string(before_audit.original) +
            " requested=" + std::to_string(before_audit.requested) +
            " divergent=" + std::to_string(before_audit.divergent) +
            " unreadable=" + std::to_string(before_audit.unreadable));

    // SDK write only the first synthetic file and inject failure before the
    // second. Actual, fresh physical input reader classifies both outcomes.
    abort_callback_dummy abort;
    service_ptr_t<input_info_writer> writer;
    input_entry::g_open_for_info_write(writer, nullptr, paths[0].c_str(), abort);
    file_info_impl edited;
    writer->get_info(0, edited, abort);
    edited.meta_set("DISCOGGER_QA_PARTIAL", "FIRST");
    writer->set_info(0, edited, abort);
    writer->commit(abort);
    writer.release();
    const auto audit = discogger_audit_failed_write(payload);
    if (audit.count() != 2 || audit.requested != 1 || audit.original != 1 ||
        audit.divergent != 0 || audit.unreadable != 0 ||
        !audit.cannot_confirm_unchanged())
        throw std::runtime_error(
            "Physical partial-commit readback: original=" + std::to_string(audit.original) +
            " requested=" + std::to_string(audit.requested) +
            " divergent=" + std::to_string(audit.divergent) +
            " unreadable=" + std::to_string(audit.unreadable));
    // The SDK may keep or replace the MP3 object. The untouched FLAC must
    // retain its ID; metadata state and identity state are separate evidence.
    bool mp3_rebound = false;
    {
        auto identify = discogger_write_safety::make_artwork_native_identity_reader();
        const auto first_now = identify(paths[0].c_str());
        if (first_now.empty() || identify(paths[1].c_str()) != payload.submitted_identities[1])
            throw std::runtime_error("Native partial identity evidence unavailable.");
        mp3_rebound = first_now != payload.submitted_identities[0];
    }
    if (audit.identity_rebound != (mp3_rebound ? 1u : 0u) ||
        audit.identity_retained != (mp3_rebound ? 1u : 2u))
        throw std::runtime_error("Native audit did not distinguish metadata and physical identity.");
    // Negative: same metadata on a distinct disposable file is not proof of
    // continuity. Copy only the already synthetic MP3 into an unused QA name.
    const auto copy = folder / "synthetic-identity-readback-copy.mp3";
    if (std::filesystem::exists(copy))
        throw std::runtime_error("Identity QA copy already exists.");
    std::filesystem::copy_file(folder / filenames[0], copy);
    const auto copy_units = copy.u8string();
    const auto copy_path = "file://" + std::string(copy_units.begin(), copy_units.end());
    const auto saved_handle = payload.items_to_update[0];
    payload.items_to_update[0] = metadb::get()->handle_create(copy_path.c_str(), 0);
    const auto rebound = discogger_audit_failed_write(payload);
    payload.items_to_update[0] = saved_handle;
    if (rebound.requested != 1 || rebound.original != 1 ||
        rebound.identity_rebound != 1 || rebound.identity_retained != 1)
        throw std::runtime_error("Equal metadata on a different file lost identity distinction.");
    // The existing disposable physical copy carries requested metadata but
    // is not the previously reviewed object. It cannot inherit artwork
    // authority; the original mixed write/no-op selection is checked in full.
    {
        auto identify = discogger_write_safety::make_artwork_native_identity_reader();
        const auto current_first = identify(paths[0].c_str());
        const auto current_second = identify(paths[1].c_str());
        const std::vector<std::string> reviewed{current_first, current_second};
        const auto original_paths = [&](size_t i){return paths[i].c_str();};
        const auto replaced_paths = [&](size_t i){return i == 0 ? copy_path.c_str() : paths[i].c_str();};
        if (!discogger_write_safety::reviewed_artwork_identities_match(reviewed, 2, original_paths, identify) ||
            discogger_write_safety::reviewed_artwork_identities_match(reviewed, 2, replaced_paths, identify))
            throw std::runtime_error("Native dependent artwork review binding lost.");
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal, identify);
        if (plan.protect_physical(copy_path.c_str(), &reviewed[0]) ||
            plan.phase() != discogger_write_safety::artwork_plan_phase::rejected)
            throw std::runtime_error("Native rebound artwork target inherited approval.");
        discogger_write_safety::artwork_journal retained;
        discogger_write_safety::artwork_batch_plan retained_plan(retained, identify);
        if (!retained_plan.protect_physical(paths[0].c_str(), &reviewed[0]) ||
            !retained_plan.protect_physical(paths[1].c_str(), &reviewed[1]))
            throw std::runtime_error("Native retained artwork identities rejected.");
    }
    const auto saved_identity = payload.submitted_identities[0];
    payload.submitted_identities[0].clear();
    const auto missing = discogger_audit_failed_write(payload);
    payload.submitted_identities[0] = saved_identity;
    if (missing.unreadable != 1 || missing.original != 1 ||
        missing.identity_retained != 1 || missing.identity_rebound != 0)
        throw std::runtime_error("Missing submission witness was accepted.");
    // The failed-write cleanup must revoke old permission and in-memory edits.
    manager->discard_pending_changes();
    bool denied = false;
    try { manager->invalidate_all(); }
    catch (const foo_discogs_exception&) { denied = true; }
    if (!denied)
        throw std::runtime_error("Partial-commit path retained obsolete write approval.");

    // The failed selection is retained. Retry only its unresolved physical member.
    const auto completed = folder / filenames[0];
    const auto bytes = discogger_native_identity_qa::read(completed);
    const auto stamp = std::filesystem::last_write_time(completed);
    const auto& retry_url = paths[1];
    const auto saved = discogger_native_identity_qa::read(unresolved);
    const auto saved_time = std::filesystem::last_write_time(unresolved);
    HANDLE lock_file = CreateFileW(unresolved.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock_file == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot lock retry fixture");
    HANDLE attempt = CreateFileW(unresolved.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const auto reason = GetLastError();
    CloseHandle(lock_file);
    if (attempt != INVALID_HANDLE_VALUE) CloseHandle(attempt);
    if (attempt != INVALID_HANDLE_VALUE || reason != ERROR_SHARING_VIOLATION ||
        discogger_native_identity_qa::read(unresolved) != saved ||
        std::filesystem::last_write_time(unresolved) != saved_time)
        throw std::runtime_error("Locked target not protected");
    input_entry::g_open_for_info_write(writer, nullptr, retry_url.c_str(), abort);
    file_info_impl retry;
    writer->get_info(0, retry, abort);
    retry.meta_set("DISCOGGER_QA_PARTIAL", "SECOND");
    writer->set_info(0, retry, abort);
    writer->commit(abort);
    writer.release();
    {
        service_ptr_t<input_info_reader> verify;
        input_entry::g_open_for_info_read(verify, nullptr, retry_url.c_str(), abort);
        file_info_impl physical;
        verify->get_info(0, physical, abort);
        const auto value = physical.meta_get("DISCOGGER_QA_PARTIAL", 0);
        if (!value || std::strcmp(value, "SECOND") ||
            discogger_native_identity_qa::read(completed) != bytes ||
            std::filesystem::last_write_time(completed) != stamp)
            throw std::runtime_error("Partial retry mismatch");
    }
    const auto after_retry = discogger_audit_failed_write(payload);
    if (after_retry.count() != 2 || after_retry.requested != 2 || after_retry.original ||
        after_retry.unreadable || after_retry.divergent)
        throw std::runtime_error("Retry did not reconcile both original targets");
    std::filesystem::remove(unresolved);
    const auto marker = folder / "qa-injected-partial-audit.txt";
    if (std::filesystem::exists(marker))
        throw std::runtime_error("Partial audit marker unexpectedly exists.");
    std::ofstream out(marker);
    if (!out) throw std::runtime_error("Cannot record partial audit marker.");
    out << "RETRY_BOTH_REQUESTED=PASS\n";
    out << "FIRST=REQUESTED\nSECOND=ORIGINAL\nSNAPSHOTS=REVOKED\n";
    out << "IDENTITY_READBACK=PASS\nMP3_IDENTITY=" << (mp3_rebound ? "REBOUND" : "RETAINED")
        << "\nFLAC_IDENTITY=RETAINED\nDISTINCT_COPY=REBOUND\nMISSING_WITNESS=UNVERIFIED\n";
    out.flush();
    if (!out) throw std::runtime_error("Could not flush partial audit evidence.");
}

void record_disposable_partial_qa_error(const char* reason) noexcept {
    try {
        const char* actions = std::getenv("GITHUB_ACTIONS");
        const char* runner = std::getenv("RUNNER_TEMP");
        const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
        if (!actions || std::string(actions) != "true" || !runner || !location)
            return;
        const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
        const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
        const auto prefix = root.native() + std::filesystem::path::preferred_separator;
        if (folder.native().size() <= prefix.size() ||
            _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
            !std::filesystem::is_directory(folder))
            return;
        std::ofstream out(folder / "qa-injected-partial-error.txt");
        if (out) out << "PARTIAL_QA_FAILED=" << (reason ? reason : "unknown") << '\n';
    } catch (...) {}
}


static thread_local const char* qa_sidecar_artwork_stage = "dispatch";

void record_disposable_sidecar_qa_error(const char* reason = "unknown failure") noexcept {
    try {
        const char* actions = std::getenv("GITHUB_ACTIONS");
        const char* runner = std::getenv("RUNNER_TEMP");
        const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
        if (!actions || std::string(actions) != "true" || !runner || !location) return;
        const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
        const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
        const auto prefix = root.native() + std::filesystem::path::preferred_separator;
        if (folder.native().size() <= prefix.size() ||
            _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
            !std::filesystem::is_directory(folder)) return;
        std::ofstream out(folder / "qa-sidecar-error.txt");
        if (out) {
            // This command only touches generated runner-local fixtures. Keep
            // diagnostics bounded/single-line; never emit provider URLs.
            std::string detail = discogger_write_safety::artwork_report_field(reason ? reason : "unknown failure");
            if (detail.find("://") != std::string::npos) detail = "non-local diagnostic omitted";
            out << "STAGE=" << qa_sidecar_artwork_stage << '\n'
                << "IDENTITY_PHASE=" << discogger_native_identity_qa::phase << '\n'
                << "DETAIL=" << detail << '\n';
        }
    } catch (...) {}
}

void run_disposable_sidecar_artwork_qa() {
    qa_sidecar_artwork_stage = "environment";
    const char* actions = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!actions || std::string(actions) != "true" || !runner || !location || !g_discogs)
        throw std::runtime_error("Sidecar artwork QA requires isolated Actions runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Unsafe sidecar artwork QA directory.");
    qa_sidecar_artwork_stage = "fixture-create";
    const auto sidecar = folder / "synthetic-cover.jpg";
    const auto marker = folder / "qa-sidecar-artwork.txt";
    if (std::filesystem::exists(sidecar) || std::filesystem::exists(marker))
        throw std::runtime_error("Sidecar artwork QA fixture unexpectedly exists.");
    // These bytes are generated for this test; no user artwork or media is read.
    const std::string original = "synthetic-sidecar-original";
    const std::string replacement = "synthetic-sidecar-replaced";
    {
        std::ofstream out(sidecar, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Cannot create disposable sidecar.");
        out.write(original.data(), static_cast<std::streamsize>(original.size()));
        out.flush();
        if (!out) throw std::runtime_error("Cannot flush disposable sidecar.");
    }
    if (!std::filesystem::is_regular_file(sidecar) || std::filesystem::is_symlink(sidecar))
        throw std::runtime_error("Unsafe disposable sidecar target.");
    const auto units = sidecar.u8string();
    const pfc::string8 host_path(std::string(units.begin(), units.end()).c_str());
    auto bytes = [&]() {
        std::ifstream in(sidecar, std::ios::binary);
        if (!in) throw std::runtime_error("Cannot read disposable sidecar.");
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    auto buffer_for = [](const std::string& value) {
        MemoryBlock buffer;
        buffer.set_size(value.size());
        std::memcpy(buffer.get_ptr(), value.data(), value.size());
        return buffer;
    };
    abort_callback_dummy abort;
    discogger_write_safety::artwork_journal sidecar_journal;
    if (discogger_decodable_artwork(buffer_for("<html>error</html>")) ||
        discogger_decodable_artwork(buffer_for("\xff\xd8" "broken image data")) ||
        discogger_decodable_artwork(buffer_for("\x89PNG\r\n\x1a\nbroken image data")) ||
        discogger_decodable_artwork(buffer_for("not a supported image format")))
        throw std::runtime_error("Invalid network artwork accepted.");
    for (const auto& invalid : {std::string("invalid image response"), std::string("\xff\xd8truncated jpeg")}) {
        auto body = buffer_for(invalid);
        std::map<pfc::string8, MemoryBlock> pending;
        struct reset_response { ~reset_response() { qa_artwork_response = nullptr; } } reset;
        qa_artwork_response = &body;
        bool rejected = false;
        try { planned_artwork_bytes("https://example.invalid/art.jpg", pending, abort); }
        catch (const foo_discogs_exception&) { rejected = true; }
        if (!rejected || !pending.empty())
            throw std::runtime_error("Broken artwork entered the preparation cache");
    }
    auto original_buffer = buffer_for(original);
    const auto original_time = std::filesystem::last_write_time(sidecar);
    qa_sidecar_artwork_stage = "first-noop";
    g_discogs->write_image(original_buffer, host_path, abort, &sidecar_journal);
    if (bytes() != original || std::filesystem::last_write_time(sidecar) != original_time)
        throw std::runtime_error("Identical sidecar artwork was rewritten.");
    auto replacement_buffer = buffer_for(replacement);
    qa_sidecar_artwork_stage = "replacement";
    g_discogs->write_image(replacement_buffer, host_path, abort, &sidecar_journal);
    if (bytes() != replacement)
        throw std::runtime_error("Sidecar artwork replacement did not commit.");
    const auto replacement_time = std::filesystem::last_write_time(sidecar);
    qa_sidecar_artwork_stage = "second-noop";
    g_discogs->write_image(replacement_buffer, host_path, abort, &sidecar_journal);
    if (bytes() != replacement ||
        std::filesystem::last_write_time(sidecar) != replacement_time)
        throw std::runtime_error("Repeated sidecar artwork was rewritten.");
    qa_sidecar_artwork_stage = "empty-denial";
    MemoryBlock empty;
    bool denied = false;
    try { g_discogs->write_image(empty, host_path, abort, &sidecar_journal); }
    catch (const foo_discogs_exception&) { denied = true; }
    if (!denied || bytes() != replacement ||
        std::filesystem::last_write_time(sidecar) != replacement_time)
        throw std::runtime_error("Empty sidecar artwork request changed existing file.");
    qa_sidecar_artwork_stage = "receipts";
    using receipt_state = discogger_write_safety::artwork_receipt_state;
    const auto& receipts = sidecar_journal.entries();
    if (receipts.size() != 4 || receipts[0].state != receipt_state::unchanged ||
        receipts[1].state != receipt_state::verified || receipts[2].state != receipt_state::unchanged ||
        receipts[3].state != receipt_state::preflight || receipts[1].target != host_path.get_ptr())
        throw std::runtime_error("Native sidecar receipt classification mismatch.");
    qa_sidecar_artwork_stage = "destination-conflict";
    discogger_write_safety::artwork_journal claims;
    require_artwork_sidecar_claim(&claims, host_path, pfc::string8("synthetic-A"), false);
    require_artwork_sidecar_claim(&claims, host_path, pfc::string8("synthetic-A"), false);
    bool collision_denied = false;
    try { require_artwork_sidecar_claim(&claims, host_path, pfc::string8("synthetic-B"), false); }
    catch (const foo_discogs_exception&) { collision_denied = true; }
    if (!collision_denied || claims.entries().size() != 1 ||
        claims.entries()[0].state != receipt_state::preflight || bytes() != replacement ||
        std::filesystem::last_write_time(sidecar) != replacement_time)
        throw std::runtime_error("Conflicting destination was not safely denied.");
    qa_sidecar_artwork_stage = "batch-plan-conflict";
    discogger_write_safety::artwork_journal planned_journal;
    discogger_write_safety::artwork_batch_plan planned(planned_journal, discogger_write_safety::make_artwork_native_identity_reader());
    using admission = discogger_write_safety::artwork_plan_admission;
    int dispatched = 0;
    const auto alternate = host_path;
    if (planned.stage(host_path.get_ptr(), {}, "synthetic-A", true, 0, [&]() {
            ++dispatched; g_discogs->write_image(original_buffer, host_path, abort, &planned_journal); return true;
        }) != admission::added ||
        planned.stage(alternate.get_ptr(), {}, "synthetic-B", true, 1, [&]() { ++dispatched; return true; }) != admission::rejected)
        throw std::runtime_error("Native conflicting plan did not reject.");
    bool execution_denied = false;
    try { planned.execute([&]() { abort.check(); }, [](size_t) {}); }
    catch (const std::logic_error&) { execution_denied = true; }
    if (!execution_denied || dispatched != 0 || !planned_journal.entries().empty() ||
        bytes() != replacement || std::filesystem::last_write_time(sidecar) != replacement_time)
        throw std::runtime_error("Native rejected artwork plan started a physical writer.");
    qa_sidecar_artwork_stage = "batch-plan-noop";
    discogger_write_safety::artwork_journal noop_journal;
    discogger_write_safety::artwork_batch_plan noop_plan(noop_journal, discogger_write_safety::make_artwork_native_identity_reader());
    int noop_writers = 0;
    auto noop_action = [&]() { ++noop_writers; g_discogs->write_image(replacement_buffer, host_path, abort, &noop_journal); return true; };
    if (noop_plan.stage(host_path.get_ptr(), {}, "synthetic-B", true, 0, noop_action) != admission::added ||
        noop_plan.stage(host_path.get_ptr(), {}, "synthetic-B", true, 1, noop_action) != admission::duplicate)
        throw std::runtime_error("Native identical plan did not deduplicate.");
    std::vector<size_t> refreshes;
    noop_plan.execute([&]() { abort.check(); }, [&](size_t i) { refreshes.push_back(i); });
    if (noop_writers != 1 || refreshes != std::vector<size_t>{0,1} || noop_journal.entries().size() != 1 ||
        noop_journal.entries()[0].state != receipt_state::unchanged || bytes() != replacement ||
        std::filesystem::last_write_time(sidecar) != replacement_time)
        throw std::runtime_error("Native unique no-op plan evidence differs.");
    qa_sidecar_artwork_stage = "prepared-original-helpers";
    std::size_t prepared_checks=0;
    const auto prepared_check=[&](bool ok,const char* message){if(!ok)throw std::runtime_error(message);++prepared_checks;};
    const auto path_for=[](const std::filesystem::path& path){return pfc::string8(discogger_native_identity_qa::utf8_path(path).c_str());};
    const auto first_prepared=folder / "prepared-first.jpg",last_prepared=folder / "prepared-last.jpg";
    const auto directory_path=path_for(folder);
    const pfc::string8 source_a("synthetic-prepared-A"),source_b("synthetic-prepared-B");
    {
        std::map<pfc::string8,MemoryBlock> cache;
        cache.emplace(source_a,replacement_buffer);cache.emplace(source_b,MemoryBlock{});
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        stage_artwork_sidecar(&plan,&journal,path_for(first_prepared),directory_path,source_a,true,0,cache,abort);
        stage_artwork_sidecar(&plan,&journal,path_for(last_prepared),directory_path,source_b,true,1,cache,abort);
        bool refused=false;
        try{plan.execute([&](){abort.check();},[](size_t){});}catch(const foo_discogs_exception&){refused=true;}
        prepared_check(refused&&journal.plan_dispatched()==0&&journal.entries().empty()&&
            !std::filesystem::exists(first_prepared)&&!std::filesystem::exists(last_prepared),
            "Late original sidecar preparation failure partially wrote files");
    }
    std::map<pfc::string8,MemoryBlock> prepared_cache;
    prepared_cache.emplace(source_a,replacement_buffer);prepared_cache.emplace(source_b,original_buffer);
    const auto* borrowed=&planned_artwork_bytes(source_a,prepared_cache,abort);
    for(int n=0;n<64;++n)prepared_cache.emplace(pfc::string8(("synthetic-other-"+std::to_string(n)).c_str()),original_buffer);
    prepared_check(borrowed==&prepared_cache.find(source_a)->second&&
        borrowed==&planned_artwork_bytes(source_a,prepared_cache,abort)&&
        discogger_write_safety::artwork_bytes_equal(borrowed->get_ptr(),borrowed->get_count(),replacement_buffer.get_ptr(),replacement_buffer.get_count()),
        "Prepared raw artwork was copied or invalidated by cache growth");
    for(int repeat=0;repeat<2;++repeat) {
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        stage_artwork_sidecar(&plan,&journal,path_for(first_prepared),directory_path,source_a,true,0,prepared_cache,abort);
        stage_artwork_sidecar(&plan,&journal,path_for(first_prepared),directory_path,source_a,true,1,prepared_cache,abort);
        stage_artwork_sidecar(&plan,&journal,path_for(last_prepared),directory_path,source_b,true,2,prepared_cache,abort);
        const auto first_time=repeat?std::filesystem::last_write_time(first_prepared):std::filesystem::file_time_type{};
        const auto last_time=repeat?std::filesystem::last_write_time(last_prepared):std::filesystem::file_time_type{};
        std::vector<size_t> refreshed;
        plan.execute([&](){abort.check();},[&](size_t index){refreshed.push_back(index);});
        const auto expected_state=repeat?receipt_state::unchanged:receipt_state::verified;
        prepared_check(refreshed==std::vector<size_t>{0,1,2}&&journal.plan_dispatched()==2&&journal.entries().size()==2&&
            journal.entries()[0].state==expected_state&&journal.entries()[1].state==expected_state&&
            discogger_native_identity_qa::read(first_prepared)==replacement&&discogger_native_identity_qa::read(last_prepared)==original&&
            (!repeat||(std::filesystem::last_write_time(first_prepared)==first_time&&std::filesystem::last_write_time(last_prepared)==last_time)),
            "Prepared original sidecar write/no-op/deduplication differs");
    }
    {
        std::map<pfc::string8,MemoryBlock> cache;cache.emplace(source_a,MemoryBlock{});
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        const auto time=std::filesystem::last_write_time(first_prepared);
        stage_artwork_sidecar(&plan,&journal,path_for(first_prepared),directory_path,source_a,false,0,cache,abort);
        plan.execute([&](){abort.check();},[](size_t){});
        prepared_check(journal.entries().size()==1&&journal.entries()[0].state==receipt_state::skipped_existing&&
            cache.find(source_a)->second.get_count()==0&&discogger_native_identity_qa::read(first_prepared)==replacement&&
            std::filesystem::last_write_time(first_prepared)==time,"Protected existing image fetched or wrote during preparation");
    }
    qa_sidecar_artwork_stage = "partial-write-review";
    {
        using admission = discogger_write_safety::artwork_plan_admission;
        using op_state = discogger_write_safety::artwork_operation_state;
        const auto a = folder / "recovery-first.jpg", b = folder / "recovery-second.jpg",
                   c = folder / "recovery-third.jpg";
        const auto pa=path_for(a), pb=path_for(b), pc=path_for(c);
        discogger_write_safety::artwork_recovery_review review;
        discogger_write_safety::artwork_journal failed_journal;
        {
            discogger_write_safety::artwork_batch_plan plan(failed_journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
            stage_artwork_sidecar(&plan,&failed_journal,pa,directory_path,source_a,true,0,prepared_cache,abort);
            // Inject a late failure through the actual low-level SDK writer,
            // after a genuine preceding commit, not a preparation failure.
            if (plan.stage(pb.get_ptr(),{},source_b.get_ptr(),true,1,[&]() -> bool {
                    MemoryBlock empty;
                    g_discogs->write_image(empty,pb,abort,&failed_journal);
                    throw std::runtime_error("Empty writer unexpectedly returned");
                }) != admission::added)
                throw std::runtime_error("Cannot stage injected late sidecar failure");
            stage_artwork_sidecar(&plan,&failed_journal,pc,directory_path,source_b,true,2,prepared_cache,abort);
            bool stopped=false;
            try {plan.execute([&](){abort.check();},[](size_t){});} catch(const foo_discogs_exception&){stopped=true;}
            if (!stopped || failed_journal.plan_dispatched()!=2 || failed_journal.entries().size()!=2 ||
                failed_journal.entries()[0].state!=receipt_state::verified || failed_journal.entries()[1].state!=receipt_state::preflight ||
                failed_journal.operations().size()!=3 || failed_journal.operations()[0].state!=op_state::action_returned ||
                failed_journal.operations()[1].state!=op_state::dispatching || failed_journal.operations()[2].state!=op_state::prepared ||
                discogger_native_identity_qa::read(a)!=replacement || std::filesystem::exists(b) || std::filesystem::exists(c))
                throw std::runtime_error("Partial native sidecar result or plan ledger differs");
            review.remember_failed(failed_journal);
        }
        const auto first_time=std::filesystem::last_write_time(a);
        if (!review.pending() || review.approve_new_request([](const char*){return false;}) || !review.pending())
            throw std::runtime_error("Declined partial-write review did not retain the latch");
        // The confirmation may pump a newer failure callback. Exercise the
        // original planner/writer, and keep the real marker until a fresh review.
        const auto interrupted = folder / "recovery-new-failure.jpg";
        const auto pi = path_for(interrupted);
        const auto marker_path = folder / "reentrant-review.pending";
        discogger_write_safety::artwork_restart_marker review_marker(marker_path);
        review_marker.arm();
        int retired = 0;
        const bool stale_accepted = review.approve_new_request([&](const char*) {
            discogger_write_safety::artwork_journal newer;
            discogger_write_safety::artwork_batch_plan newer_plan(newer);
            if (newer_plan.stage(pi.get_ptr(), {}, "synthetic-new-failure", true, 0, [&]() -> bool {
                    MemoryBlock empty;
                    g_discogs->write_image(empty, pi, abort, &newer);
                    return true;
                }) != admission::added) throw std::runtime_error("Cannot stage reentrant original writer");
            bool failed = false;
            try { newer_plan.execute([&] { abort.check(); }, [](size_t) {}); }
            catch (const foo_discogs_exception&) { failed = true; }
            if (!failed || newer.plan_dispatched() != 1 || newer.entries().size() != 1 ||
                newer.entries()[0].state != receipt_state::preflight)
                throw std::runtime_error("Reentrant original writer failure was not exercised");
            review.remember_failed(newer);
            return true;
        }, true, [&] { review_marker.clear(); ++retired; });
        if (stale_accepted || !review.pending() || retired != 0 || !std::filesystem::exists(marker_path) ||
            std::filesystem::exists(interrupted) || std::filesystem::exists(b) || std::filesystem::exists(c) ||
            discogger_native_identity_qa::read(a) != replacement || std::filesystem::last_write_time(a) != first_time)
            throw std::runtime_error("Stale review cleared the marker or resumed an interrupted writer");
        if (!review.approve_new_request([&](const char* evidence){
                const std::string report(evidence);
                return report.find("recovery-new-failure.jpg")!=std::string::npos &&
                    report.find("synthetic-new-failure") == std::string::npos;
            }, true, [&] { review_marker.clear(); ++retired; }) || review.pending() ||
            retired != 1 || std::filesystem::exists(marker_path))
            throw std::runtime_error("Explicit fresh-request review failed");
        discogger_write_safety::artwork_journal fresh;
        discogger_write_safety::artwork_batch_plan plan(fresh,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        stage_artwork_sidecar(&plan,&fresh,pa,directory_path,source_a,true,0,prepared_cache,abort);
        stage_artwork_sidecar(&plan,&fresh,pb,directory_path,source_b,true,1,prepared_cache,abort);
        stage_artwork_sidecar(&plan,&fresh,pc,directory_path,source_b,true,2,prepared_cache,abort);
        plan.execute([&](){abort.check();},[](size_t){});
        if (fresh.entries().size()!=3 || fresh.entries()[0].state!=receipt_state::unchanged ||
            fresh.entries()[1].state!=receipt_state::verified || fresh.entries()[2].state!=receipt_state::verified ||
            std::filesystem::last_write_time(a)!=first_time || discogger_native_identity_qa::read(a)!=replacement ||
            discogger_native_identity_qa::read(b)!=original || discogger_native_identity_qa::read(c)!=original)
            throw std::runtime_error("Fresh sidecar plan did not preserve the already-correct file");
    }
    qa_sidecar_artwork_stage = "reentrant-review-class";
    const auto review_checks = discogger_recovery_review_qa::run();
    qa_sidecar_artwork_stage = "native-identities";
    const auto identity_checks = discogger_native_identity_qa::run(folder / "native-artwork-identities",
        [&](const std::filesystem::path& path, const std::string& bytes) {
            MemoryBlock data; data.set_size(bytes.size());
            std::memcpy(data.get_ptr(), bytes.data(), bytes.size());
            const auto utf8 = discogger_native_identity_qa::utf8_path(path);
            g_discogs->write_image(data, pfc::string8(utf8.c_str()), abort);
        });
    qa_sidecar_artwork_stage = "failed-writer-observation";
    {
        using observation = discogger_write_safety::artwork_failure_observation;
        for (const auto point : {artwork_qa_failure_point::before_sdk_write, artwork_qa_failure_point::after_sdk_commit}) {
            const bool after_commit = point == artwork_qa_failure_point::after_sdk_commit;
            const auto target = folder / (after_commit ? "observation-post-commit.jpg" : "observation-pre-commit.jpg");
            if (std::filesystem::exists(target)) throw std::runtime_error("Observation fixture exists");
            discogger_native_identity_qa::write(target, original);
            const auto time = std::filesystem::last_write_time(target);
            const pfc::string8 target_path(discogger_native_identity_qa::utf8_path(target).c_str());
            discogger_write_safety::artwork_journal journal;
            bool failed = false;
            {
                struct fault_scope {
                    explicit fault_scope(artwork_qa_failure_point value) { artwork_qa_failure = value; }
                    ~fault_scope() { artwork_qa_failure = artwork_qa_failure_point::none; }
                } fault(point);
                try { g_discogs->write_image(replacement_buffer, target_path, abort, &journal); }
                catch (const std::runtime_error& e) { failed = std::string(e.what()) == "synthetic artwork writer interruption"; }
            }
            const auto expected = after_commit ? observation::desired_bytes : observation::sampled_prior_bytes;
            if (!failed || journal.entries().size() != 1 ||
                journal.entries()[0].state != receipt_state::mutation_started ||
                journal.entries()[0].observation != expected ||
                discogger_native_identity_qa::read(target) != (after_commit ? replacement : original) ||
                (!after_commit && std::filesystem::last_write_time(target) != time))
                throw std::runtime_error("Actual sidecar writer interruption observation did not preserve original failure");
        }
    }
    qa_sidecar_artwork_stage = "evidence";
    std::ofstream out(marker);
    if (!out) throw std::runtime_error("Cannot record sidecar artwork QA.");
    out << "NOOP=PASS\nREPLACE=PASS\nEMPTY=DENIED\nRECEIPTS=PASS\nDESTINATION_CONFLICT=DENIED\nBATCH_PLAN_ZERO_WRITES=PASS\nBATCH_PLAN_NOOP=PASS\n";
    out << "NATIVE_IDENTITIES=PASS checks=" << identity_checks << "\n";
    out << "PREPARED_BATCH=PASS checks=" << prepared_checks << "\n";
    out << "PARTIAL_REVIEW_FRESH_PLAN=PASS\n";
    out << "REENTRANT_REVIEW=PASS checks=" << review_checks + 1 << "\n";
    out << "SIDECAR_FAILURE_OBSERVATION=PASS checks=2\n";
    out.flush();
    if (!out) throw std::runtime_error("Cannot flush sidecar artwork QA.");
}


const char* qa_embedded_artwork_stage = "dispatch";
void record_disposable_embedded_qa_error(const char* reason = nullptr) noexcept {
    try {
        const char* actions = std::getenv("GITHUB_ACTIONS");
        const char* runner = std::getenv("RUNNER_TEMP");
        const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
        if (!actions || std::string(actions) != "true" || !runner || !location) return;
        const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
        const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
        const auto prefix = root.native() + std::filesystem::path::preferred_separator;
        if (folder.native().size() <= prefix.size() ||
            _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
            !std::filesystem::is_directory(folder)) return;
        std::ofstream out(folder / "qa-embedded-error.txt");
        if (out) {
            std::string detail=discogger_write_safety::artwork_report_field(reason?reason:"unknown failure");
            if(detail.find("://")!=std::string::npos)detail="non-local diagnostic omitted";
            out << "STAGE=" << qa_embedded_artwork_stage << '\n' << "DETAIL=" << detail << '\n';
        }
    } catch (...) {}
}
void run_disposable_embedded_artwork_qa() {
    qa_embedded_artwork_stage = "environment";
    const char* actions = std::getenv("GITHUB_ACTIONS");
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* location = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    if (!actions || std::string(actions) != "true" || !runner || !location || !g_discogs)
        throw std::runtime_error("Embedded artwork QA requires isolated Actions runner.");
    const auto root = std::filesystem::weakly_canonical(std::filesystem::u8path(runner));
    const auto folder = std::filesystem::weakly_canonical(std::filesystem::u8path(location));
    const auto prefix = root.native() + std::filesystem::path::preferred_separator;
    if (folder.native().size() <= prefix.size() ||
        _wcsnicmp(folder.c_str(), prefix.c_str(), prefix.size()) != 0 ||
        !std::filesystem::is_directory(folder))
        throw std::runtime_error("Unsafe embedded artwork QA directory.");
    qa_embedded_artwork_stage = "request-snapshot";
    {
        CConf config;
        config.save_album_art = true;
        config.embed_artist_art = false;
        config.album_art_filename_string = "original-cover";
        multi_uartwork selection;
        selection.setflag(af::alb_sd, 30, true);
        selection.setflag(af::art_emb, 31, true);
        uartwork_guids guids;
        guids.append_single_val(album_art_ids::cover_front);
        const artwork_request_settings request(config, selection, guids);
        const auto blocks = request.selection.vuart.size();
        config.save_album_art = false;
        config.embed_artist_art = true;
        config.album_art_filename_string = "changed-cover";
        selection.setflag(af::alb_sd, 30, false);
        selection.setflag(af::art_emb, 31, false);
        selection.setflag(af::alb_sd, 62, true);
        guids[0] = album_art_ids::cover_back;
        if (!request.config.save_album_art || request.config.embed_artist_art ||
            std::strcmp(static_cast<const char*>(request.config.album_art_filename_string), "original-cover") != 0 ||
            !request.selection.getflag_readonly(af::alb_sd, 30) ||
            !request.selection.getflag_readonly(af::art_emb, 31) ||
            request.selection.getflag_readonly(af::alb_sd, 62) ||
            request.selection.vuart.size() != blocks || request.guids.get_count() != 1 ||
            !pfc::guid_equal(request.guids[0], album_art_ids::cover_front))
            throw std::runtime_error("Artwork request changed after capture.");
    }
    qa_embedded_artwork_stage = "fixture";
    const auto flac = folder / "synthetic-embedded.flac";
    const auto marker = folder / "qa-embedded-artwork.txt";
    if (!std::filesystem::is_regular_file(flac) || std::filesystem::is_symlink(flac) ||
        std::filesystem::exists(marker))
        throw std::runtime_error("Unsafe embedded artwork QA fixture.");
    const auto units = flac.u8string();
    const std::string url = "file://" + std::string(units.begin(), units.end());
    auto item = metadb::get()->handle_create(url.c_str(), 0);
    if (!item || item->get_subsong_index() != 0)
        throw std::runtime_error("Embedded artwork QA lacks physical FLAC handle.");
    abort_callback_dummy abort;
    auto raw_file = [&]() {
        std::ifstream in(flac, std::ios::binary);
        if (!in) throw std::runtime_error("Cannot read synthetic FLAC artwork target.");
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    auto query_image = [&](GUID guid) {
        album_art_editor_instance_ptr editor =
            album_art_editor_v2::g_open(nullptr, item->get_path(), abort);
        album_art_data_ptr data = editor->query(guid, abort);
        if (!data.is_valid() || data->size() == 0)
            throw std::runtime_error("Synthetic embedded picture is empty.");
        return std::string(static_cast<const char*>(data->data()), data->size());
    };
    qa_embedded_artwork_stage = "read-front";
    const auto front = query_image(album_art_ids::cover_front);
    bool back_missing = false;
    try { (void)query_image(album_art_ids::cover_back); }
    catch (const exception_album_art_not_found&) { back_missing = true; }
    if (!back_missing)
        throw std::runtime_error("Synthetic FLAC unexpectedly has back cover.");
    file_info_impl physical_before;
    {
        service_ptr_t<input_info_reader> reader;
        input_entry::g_open_for_info_read(reader, nullptr, item->get_path(), abort);
        reader->get_info(0, physical_before, abort);
    }
    MemoryBlock picture;
    picture.set_size(front.size());
    std::memcpy(picture.get_ptr(), front.data(), front.size());
    const auto original_bytes = raw_file();
    const auto original_time = std::filesystem::last_write_time(flac);
    discogger_write_safety::artwork_journal embedded_journal;
    qa_embedded_artwork_stage = "front-noop";
    g_discogs->embed_image(picture, item, album_art_ids::cover_front, abort, &embedded_journal);
    if (raw_file() != original_bytes || std::filesystem::last_write_time(flac) != original_time)
        throw std::runtime_error("Identical embedded front cover was rewritten.");
    qa_embedded_artwork_stage = "back-add";
    g_discogs->embed_image(picture, item, album_art_ids::cover_back, abort, &embedded_journal);
    const auto updated_bytes = raw_file();
    if (updated_bytes == original_bytes ||
        query_image(album_art_ids::cover_front) != front ||
        query_image(album_art_ids::cover_back) != front)
        throw std::runtime_error("Synthetic embedded back-cover commit/readback failed.");
    file_info_impl physical_after;
    {
        service_ptr_t<input_info_reader> reader;
        input_entry::g_open_for_info_read(reader, nullptr, item->get_path(), abort);
        reader->get_info(0, physical_after, abort);
    }
    qa_embedded_artwork_stage = "metadata";
    if (!file_info::g_is_meta_equal(physical_before, physical_after) ||
        !replaygain_info::g_equal(physical_before.get_replaygain(),
                                 physical_after.get_replaygain()))
        throw std::runtime_error("Embedded artwork commit changed physical FLAC tags.");
    const auto updated_time = std::filesystem::last_write_time(flac);
    qa_embedded_artwork_stage = "back-noop";
    g_discogs->embed_image(picture, item, album_art_ids::cover_back, abort, &embedded_journal);
    if (raw_file() != updated_bytes || std::filesystem::last_write_time(flac) != updated_time)
        throw std::runtime_error("Repeated embedded back cover was rewritten.");
    qa_embedded_artwork_stage = "empty-denial";
    MemoryBlock empty;
    bool denied = false;
    try { g_discogs->embed_image(empty, item, album_art_ids::cover_back, abort, &embedded_journal); }
    catch (const foo_discogs_exception&) { denied = true; }
    if (!denied || raw_file() != updated_bytes ||
        std::filesystem::last_write_time(flac) != updated_time)
        throw std::runtime_error("Empty embedded artwork request changed FLAC.");
    qa_embedded_artwork_stage = "invalid-target-denial";
    const auto virtual_target = metadb::get()->handle_create(url.c_str(), 1);
    if (!virtual_target || virtual_target->get_subsong_index() != 1)
        throw std::runtime_error("Expected virtual fixture handle.");
    for (const auto& target : {metadb_handle_ptr{}, virtual_target}) {
        bool rejected = false;
        try { g_discogs->embed_image(picture, target, album_art_ids::cover_back, abort, &embedded_journal); }
        catch (const foo_discogs_exception&) { rejected = true; }
        if (!rejected || raw_file() != updated_bytes ||
            std::filesystem::last_write_time(flac) != updated_time)
            throw std::runtime_error("Invalid/virtual embedded artwork target was not denied safely.");
    }
    qa_embedded_artwork_stage = "receipts";
    using receipt_state = discogger_write_safety::artwork_receipt_state;
    const auto& receipts = embedded_journal.entries();
    if (receipts.size() != 6 || receipts[0].state != receipt_state::unchanged ||
        receipts[1].state != receipt_state::verified || receipts[2].state != receipt_state::unchanged ||
        receipts[3].state != receipt_state::preflight || receipts[4].state != receipt_state::preflight ||
        receipts[5].state != receipt_state::preflight || receipts[0].kind == receipts[1].kind ||
        receipts[1].target != item->get_path())
        throw std::runtime_error("Native embedded receipt classification mismatch.");
    qa_embedded_artwork_stage = "embedded-plan-conflict";
    discogger_write_safety::artwork_journal slot_journal;
    discogger_write_safety::artwork_batch_plan slot_plan(slot_journal, discogger_write_safety::make_artwork_native_identity_reader());
    using admission = discogger_write_safety::artwork_plan_admission;
    const auto back_slot = artwork_plan_slot(album_art_ids::cover_back);
    int slot_writers = 0;
    if (!slot_plan.protect_physical(item->get_path()) ||
        slot_plan.stage(item->get_path(), back_slot, "synthetic-A", true, 0, [&]() {
            ++slot_writers; g_discogs->embed_image(picture, item, album_art_ids::cover_back, abort, &slot_journal); return true;
        }) != admission::added ||
        slot_plan.stage(item->get_path(), back_slot, "synthetic-B", true, 1, [&]() { ++slot_writers; return true; }) != admission::rejected)
        throw std::runtime_error("Native conflicting embedded slot plan did not reject.");
    bool slot_denied = false;
    try { slot_plan.execute([&]() { abort.check(); }, [](size_t) {}); }
    catch (const std::logic_error&) { slot_denied = true; }
    if (!slot_denied || slot_writers != 0 || !slot_journal.entries().empty() || raw_file() != updated_bytes ||
        std::filesystem::last_write_time(flac) != updated_time)
        throw std::runtime_error("Native rejected slot plan started an embedded writer.");
    qa_embedded_artwork_stage = "prepared-original-embedded";
    std::size_t prepared_embedded_checks=0;
    const auto prepared_check=[&](bool ok,const char* message){if(!ok)throw std::runtime_error(message);++prepared_embedded_checks;};
    const pfc::string8 ready_source("synthetic-prepared-picture"),empty_source("synthetic-empty-picture");
    qa_embedded_artwork_stage = "prepared-mixed-failure";
    {
        std::map<pfc::string8,MemoryBlock> cache;cache.emplace(ready_source,picture);cache.emplace(empty_source,MemoryBlock{});
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        if(!plan.protect_physical(item->get_path()))throw std::runtime_error("Cannot protect prepared FLAC");
        const auto sidecar=folder / "mixed-prepared-sidecar.jpg";
        const pfc::string8 sidecar_path(discogger_native_identity_qa::utf8_path(sidecar).c_str());
        const pfc::string8 directory_path(discogger_native_identity_qa::utf8_path(folder).c_str());
        stage_artwork_sidecar(&plan,&journal,sidecar_path,directory_path,ready_source,true,0,cache,abort);
        stage_artwork_embedded(&plan,&journal,item,album_art_ids::cover_back,empty_source,1,cache,abort);
        bool refused=false;
        try{plan.execute([&](){abort.check();},[](size_t){});}catch(const foo_discogs_exception&){refused=true;}
        prepared_check(refused&&journal.plan_dispatched()==0&&journal.entries().empty()&&!std::filesystem::exists(sidecar)&&
            raw_file()==updated_bytes&&std::filesystem::last_write_time(flac)==updated_time,
            "Late embedded preparation failure partially committed mixed artwork");
    }
    qa_embedded_artwork_stage = "prepared-embedded-noop";
    {
        std::map<pfc::string8,MemoryBlock> cache;cache.emplace(ready_source,picture);
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        if(!plan.protect_physical(item->get_path()))throw std::runtime_error("Cannot protect prepared no-op FLAC");
        stage_artwork_embedded(&plan,&journal,item,album_art_ids::cover_front,ready_source,0,cache,abort);
        stage_artwork_embedded(&plan,&journal,item,album_art_ids::cover_back,ready_source,1,cache,abort);
        plan.execute([&](){abort.check();},[](size_t){});
        prepared_check(journal.entries().size()==2&&journal.entries()[0].state==receipt_state::unchanged&&
            journal.entries()[1].state==receipt_state::unchanged&&raw_file()==updated_bytes&&
            std::filesystem::last_write_time(flac)==updated_time,"Prepared embedded original no-op changed FLAC");
    }
    qa_embedded_artwork_stage = "prepared-icon-write";
    {
        std::map<pfc::string8,MemoryBlock> cache;cache.emplace(ready_source,picture);
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        if(!plan.protect_physical(item->get_path()))throw std::runtime_error("Cannot protect prepared icon FLAC");
        stage_artwork_embedded(&plan,&journal,item,album_art_ids::icon,ready_source,0,cache,abort);
        plan.execute([&](){abort.check();},[](size_t){});
        qa_embedded_artwork_stage = "prepared-icon-readback";
        const auto icon=query_image(album_art_ids::icon);
        discogger_native_identity_qa::write(folder / "cycle-sdk-icon.png", icon);
        IStream* stream=SHCreateMemStream(reinterpret_cast<const BYTE*>(icon.data()),static_cast<UINT>(icon.size()));
        if(!stream)throw std::runtime_error("Cannot inspect prepared PNG icon");
        bool valid_icon=false;
        {GdiplusScope verification_runtime;Gdiplus::Bitmap image(stream);valid_icon=image.GetLastStatus()==Gdiplus::Ok&&image.GetWidth()==32&&image.GetHeight()==32;}
        stream->Release();
        file_info_impl after;
        {service_ptr_t<input_info_reader> reader;input_entry::g_open_for_info_read(reader,nullptr,item->get_path(),abort);reader->get_info(0,after,abort);}
        prepared_check(valid_icon&&journal.entries().size()==1&&journal.entries()[0].state==receipt_state::verified&&
            query_image(album_art_ids::cover_front)==front&&query_image(album_art_ids::cover_back)==front&&
            file_info::g_is_meta_equal(physical_after,after)&&replaygain_info::g_equal(physical_after.get_replaygain(),after.get_replaygain()),
            "Prepared original PNG icon failed readback or changed FLAC tags");
    }
    qa_embedded_artwork_stage = "prepared-invalid-icon-denial";
    {
        MemoryBlock invalid;const std::string not_image="synthetic-not-an-image";
        invalid.set_size(not_image.size());std::memcpy(invalid.get_ptr(),not_image.data(),not_image.size());
        std::map<pfc::string8,MemoryBlock> cache;cache.emplace(ready_source,picture);cache.emplace(empty_source,invalid);
        discogger_write_safety::artwork_journal journal;
        discogger_write_safety::artwork_batch_plan plan(journal,discogger_write_safety::make_artwork_native_identity_reader(),discogger_write_safety::make_artwork_native_destination_reader(),discogger_write_safety::make_artwork_native_version_reader());
        if(!plan.protect_physical(item->get_path()))throw std::runtime_error("Cannot protect failed-conversion FLAC");
        const auto sidecar=folder / "invalid-icon-sidecar.jpg";
        const pfc::string8 sidecar_path(discogger_native_identity_qa::utf8_path(sidecar).c_str());
        const pfc::string8 directory_path(discogger_native_identity_qa::utf8_path(folder).c_str());
        stage_artwork_sidecar(&plan,&journal,sidecar_path,directory_path,ready_source,true,0,cache,abort);
        stage_artwork_embedded(&plan,&journal,item,album_art_ids::icon,empty_source,1,cache,abort);
        const auto before=raw_file();const auto time=std::filesystem::last_write_time(flac);
        bool refused=false;
        try{plan.execute([&](){abort.check();},[](size_t){});}catch(const discogger_write_safety::artwork_identity_error&){refused=true;}
        prepared_check(refused&&journal.plan_dispatched()==0&&journal.entries().empty()&&!std::filesystem::exists(sidecar)&&
            raw_file()==before&&std::filesystem::last_write_time(flac)==time,
            "Invalid original icon conversion partially wrote mixed artwork");
    }
    qa_embedded_artwork_stage = "failed-writer-observation";
    {
        using observation = discogger_write_safety::artwork_failure_observation;
        for (const auto point : {artwork_qa_failure_point::before_sdk_write, artwork_qa_failure_point::after_sdk_commit}) {
            const bool after_commit = point == artwork_qa_failure_point::after_sdk_commit;
            const auto target = folder / (after_commit ? "observation-post-commit.flac" : "observation-pre-commit.flac");
            if (std::filesystem::exists(target)) throw std::runtime_error("Observation fixture exists");
            // Start with the actual original synthetic FLAC, whose back slot
            // was absent; retain the front artwork and all physical metadata.
            discogger_native_identity_qa::write(target, original_bytes);
            const auto time = std::filesystem::last_write_time(target);
            const auto target_url = "file://" + discogger_native_identity_qa::utf8_path(target);
            const auto target_item = metadb::get()->handle_create(target_url.c_str(), 0);
            if (!target_item || target_item->get_subsong_index() != 0)
                throw std::runtime_error("No physical observation fixture handle");
            discogger_write_safety::artwork_journal journal;
            bool failed = false;
            {
                struct fault_scope {
                    explicit fault_scope(artwork_qa_failure_point value) { artwork_qa_failure = value; }
                    ~fault_scope() { artwork_qa_failure = artwork_qa_failure_point::none; }
                } fault(point);
                try { g_discogs->embed_image(picture, target_item, album_art_ids::cover_back, abort, &journal); }
                catch (const std::runtime_error& e) { failed = std::string(e.what()) == "synthetic artwork writer interruption"; }
            }
            const auto expected = after_commit ? observation::desired_bytes : observation::sampled_prior_absence;
            if (!failed || journal.entries().size() != 1 ||
                journal.entries()[0].state != receipt_state::mutation_started ||
                journal.entries()[0].observation != expected)
                throw std::runtime_error("Actual embedded writer interruption observation did not preserve original failure");
            {
                album_art_editor_instance_ptr editor = album_art_editor_v2::g_open(nullptr, target_item->get_path(), abort);
                auto first = editor->query(album_art_ids::cover_front, abort);
                if (!first.is_valid() || !discogger_write_safety::artwork_bytes_equal(first->data(), first->size(), picture.get_ptr(), picture.get_count()))
                    throw std::runtime_error("Failure observation changed existing front artwork");
                bool back_present = false;
                try {
                    const auto back = editor->query(album_art_ids::cover_back, abort);
                    back_present = back.is_valid() && discogger_write_safety::artwork_bytes_equal(back->data(), back->size(), picture.get_ptr(), picture.get_count());
                    if (!back_present) throw std::runtime_error("Unexpected embedded failure observation bytes");
                } catch (const exception_album_art_not_found&) {}
                if (back_present != after_commit) throw std::runtime_error("Embedded failure observation disagreed with fresh reader");
            }
            file_info_impl after;
            { service_ptr_t<input_info_reader> reader; input_entry::g_open_for_info_read(reader, nullptr, target_item->get_path(), abort); reader->get_info(0, after, abort); }
            if (!file_info::g_is_meta_equal(physical_before, after) ||
                !replaygain_info::g_equal(physical_before.get_replaygain(), after.get_replaygain()) ||
                (!after_commit && (discogger_native_identity_qa::read(target) != original_bytes ||
                    std::filesystem::last_write_time(target) != time)))
                throw std::runtime_error("Embedded failure observation changed physical metadata or precommit fixture");
        }
    }
    qa_embedded_artwork_stage = "evidence";
    std::ofstream out(marker);
    if (!out) throw std::runtime_error("Cannot record embedded artwork QA.");
    out << "FRONT_NOOP=PASS\nBACK_ADDED=PASS\nBACK_NOOP=PASS\nEMPTY=DENIED\nMETA=UNCHANGED\nINVALID_TARGETS=DENIED\nREQUEST_SNAPSHOT=PASS\nRECEIPTS=PASS\nEMBEDDED_PLAN_ZERO_WRITES=PASS\n";
    out << "PREPARED_EMBEDDED=PASS checks=" << prepared_embedded_checks << "\n";
    out << "EMBEDDED_FAILURE_OBSERVATION=PASS checks=2\n";
    out.flush();
    if (!out) throw std::runtime_error("Cannot flush embedded artwork QA.");
}

// R93: exercise the same asynchronous physical writer on an isolated
// two-format batch. Every invocation takes a fresh disk snapshot.
static const GUID qa_cycle_command = {0x4a1d5a1d,0x9b8e,0x43a4,{0xa8,0x33,0x6b,0x8c,0x32,0x6d,0x21,0x10}};
void run_disposable_cycle_qa() {
    namespace fs = std::filesystem;
    const char* runner = std::getenv("RUNNER_TEMP");
    const char* directory = std::getenv("DISCOGGER_QA_MEDIA_DIR");
    const char* actions = std::getenv("GITHUB_ACTIONS");
    if (!runner || !directory || !actions || std::string(actions) != "true")
        throw std::runtime_error("Isolated cycle requires Actions");
    const auto folder = fs::canonical(fs::u8path(directory));
    if (folder.parent_path() != fs::canonical(fs::u8path(runner)))
        throw std::runtime_error("Invalid cycle root");
    int phase = -1;
    std::ifstream request(folder / "cycle.request");
    if (!(request >> phase) || phase < 0 || phase > 4)
        throw std::runtime_error("Invalid cycle request");
    const auto done = folder / ("cycle-" + std::to_string(phase) + ".done");
    if (fs::exists(done)) throw std::runtime_error("Duplicate cycle");
    metadb_handle_list targets;
    for (const char* name : {"cycle.mp3", "cycle.flac"}) {
        const auto file = folder / name;
        if (!fs::is_regular_file(file) || fs::is_symlink(file) ||
            fs::hard_link_count(file) != 1 || fs::canonical(file) != file)
            throw std::runtime_error("Unsafe cycle target");
        const auto utf = file.u8string();
        auto handle = metadb::get()->handle_create(("file://" + std::string(utf.begin(), utf.end())).c_str(), 0);
        if (!handle || handle->get_subsong_index() != 0)
            throw std::runtime_error("Nonphysical cycle handle");
        targets.add_item(handle);
    }
    auto manager = std::make_shared<file_info_manager>(targets);
    if (!manager->read_infos()) throw std::runtime_error("Cycle read failed");
    manager->invalidate_all();
    constexpr const char* key = "DISCOGGER_QA_CYCLE";
    for (size_t i = 0; i < 2; ++i) {
        auto& info = manager->get_item(i);
        const size_t count = phase == 2 ? i + 1 : (phase == 3 ? 1u : 0u);
        if (info.meta_get_count_by_name(key) != count ||
            info.meta_get_count_by_name("DISCOGGER_QA_RUNNER") != 1)
            throw std::runtime_error("Cycle input mismatch");
        if (phase <= 1) {
            info.meta_set(key, "First");
            if (i == 1) info.meta_add(key, "Second");
        } else if (phase == 2) info.meta_set(key, "Revised");
        else if (phase == 3) info.meta_remove_field(key);
        manager->validate_item(i);
    }
    const auto complete = [done]() {
        std::ofstream out(done);
        out << "OK" << std::flush;
        if (!out) throw std::runtime_error("Cycle callback receipt failed");
    };
    if (phase == 0) {
        manager->discard_pending_changes();
        complete();
        return;
    }
    auto lease = discogger_write_safety::acquire_physical_write_lease();
    if (!lease) throw std::runtime_error("Cycle lease unavailable");
    manager->write_infos(complete, std::move(lease), phase == 2 || phase == 3);
}

class discogger_runner_media_commands : public mainmenu_commands {
public:
    t_uint32 get_command_count() override { return 13; }
    GUID get_command(t_uint32 index) override {
        static const GUID commands[] = {
            qa_mp3_command, qa_flac_command, qa_targets_command, qa_batch_command,
            qa_populated_gui_command, qa_stale_disk_command, qa_removal_command,
            qa_partial_audit_command, qa_sidecar_artwork_command,
            qa_embedded_artwork_command, qa_live_search_probe_command, qa_native_profile_migration_command, qa_cycle_command
        };
        return index < 13 ? commands[index] : GUID{};
    }
    void get_name(t_uint32 index, pfc::string_base& out) override {
        static const char* names[] = {
            "Discogger QA MP3 write", "Discogger QA FLAC write",
            "Discogger QA unsafe targets", "Discogger QA incomplete batch",
            "Discogger QA populated GUI", "Discogger QA stale disk",
            "Discogger QA unsafe removals", "Discogger QA injected partial",
            "Discogger QA sidecar artwork", "Discogger QA embedded artwork",
            "Discogger QA live search probe", "Discogger QA native profile migration", "Discogger QA batch cycle"
        };
        out = index < 13 ? names[index] : "Invalid Discogger QA command";
    }
    bool get_description(t_uint32, pfc::string_base& out) override {
        out = "Test-only physical metadata writer for disposable GitHub runner media.";
        return true;
    }
    GUID get_parent() override { return mainmenu_groups::file; }
    void execute(t_uint32 index, service_ptr_t<service_base>) override {
        try {
            if (index > 12) throw std::runtime_error("Invalid synthetic QA action.");
            if (index == 12) run_disposable_cycle_qa();
            else if (index == 11) run_native_profile_migration_qa();
            else if (index == 10) run_live_search_probe_qa();
            else if (index == 9) run_disposable_embedded_artwork_qa();
            else if (index == 8) run_disposable_sidecar_artwork_qa();
            else if (index == 7) run_disposable_partial_write_audit_qa();
            else if (index == 6) run_disposable_unapproved_removal_qa();
            else if (index == 5) run_disposable_stale_disk_qa();
            else if (index == 4) run_populated_search_gui_qa();
            else if (index == 3) run_disposable_incomplete_batch_qa();
            else if (index == 2) run_disposable_target_rejection_qa();
            else run_disposable_media_writer_qa(index);
        } catch (const std::exception& e) {
            if (index == 7) record_disposable_partial_qa_error(e.what());
            if (index == 8) record_disposable_sidecar_qa_error(e.what());
            if (index == 9) record_disposable_embedded_qa_error(e.what());
            console::printf("DISCOGGER_RUNNER_MEDIA_QA_ERROR: %s", e.what());
        } catch (...) {
            if (index == 7) record_disposable_partial_qa_error("unknown failure");
            if (index == 8) record_disposable_sidecar_qa_error();
            if (index == 9) record_disposable_embedded_qa_error();
            console::print("DISCOGGER_RUNNER_MEDIA_QA_ERROR: unknown failure");
        }
    }
};
static mainmenu_commands_factory_t<discogger_runner_media_commands> runner_media_factory;
} // namespace
