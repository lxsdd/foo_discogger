#include "stdafx.h"
#include "tags.h"
#include "discogger_tooltips.h"
#include "discogger_win32_workspace.h"
#include "tests/native_stage_timings.h"
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
#include <future>
#include <thread>
#endif
#include "resource.h"
#include <gdiplus.h>
#include <filesystem> //makeBuffer
#include <limits>
#include <algorithm>

#include "SDK\imageViewer.h"
#include "libPPUI\clipboard.h"

#include "tasks.h"
#include "utils.h"
#include "utils_menu.h"
#include "multiformat.h"
#include "foo_discogs.h"
#include "file_info_manager.h"
#include "tag_writer.h"
#include "json_helpers.h"

#include "track_matching_utils.h"
#include "discogger_track_mapping_row.h"
#include "discogger_match_review_overview.h"
#include "discogger_preview_completion.h"
#include "discogger_artist_artwork_count.h"
#include "ol_cache.h"

#include "preview_dialog.h"
#ifdef SIM_VA_MA_BETA
#include "configuration_dialog.h"
#endif

#include "track_matching_dialog.h"
#include "discogger_preview_ownership.h"
#include "discogger_release_id.h"

#define ENCODE_DISCOGS(d,t)		((d==-1||t==-1) ? -1 : ((d<<16)|t))
#define DECODE_DISCOGS_DISK(i)	((i==-1) ? -1 : (i>>16))
#define DECODE_DISCOGS_TRACK(i)	((i==-1) ? -1 : (i & 0xFFFF))

// {F4939F4B-0B02-4B5C-8BD3-FACB68775A35}
static const GUID guid_cfg_dialog_position_track_matching_dlg = { 0xf4939f4b, 0xb02, 0x4b5c, { 0x8b, 0xd3, 0xfa, 0xcb, 0x68, 0x77, 0x5a, 0x35 } };
static cfgDialogPosition cfg_dialog_position_track_matching_dlg(guid_cfg_dialog_position_track_matching_dlg);

// The original matching dialog uses this tag priority when resolving a
// physical file's artist; exercise that production helper in native QA.
pfc::string8 file_info_get_artist_name(file_info_impl finfo, metadb_handle_ptr item);

namespace {
// A plain, scoped modal dialog owns only the already rendered text.
// No TagWriter pointer, callback, write or automatic clipboard action.
class CMatchReviewDialog : public CDialogImpl<CMatchReviewDialog>,
    public CDialogResize<CMatchReviewDialog> {
    pfc::string8 m_message;
    fb2k::CDarkModeHooks m_dark;
public:
    enum { IDD = IDD_DIALOG_MATCH_REVIEW };
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    bool qa_cancel_on_open = false;
#endif
    explicit CMatchReviewDialog(const pfc::string8& message) : m_message(message) {}
    BEGIN_MSG_MAP(CMatchReviewDialog)
        MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
        MESSAGE_HANDLER(WM_CLOSE, OnClose)
        COMMAND_ID_HANDLER(IDC_BTN_REVIEW_SELECT_ALL, OnSelectAll)
        COMMAND_ID_HANDLER(IDC_BTN_REVIEW_COPY_ALL, OnCopyAll)
        COMMAND_ID_HANDLER(IDOK, OnCloseCommand)
        COMMAND_ID_HANDLER(IDCANCEL, OnCloseCommand)
        CHAIN_MSG_MAP(CDialogResize<CMatchReviewDialog>)
    END_MSG_MAP()
    BEGIN_DLGRESIZE_MAP(CMatchReviewDialog)
        DLGRESIZE_CONTROL(IDC_STATIC_REVIEW_INTRO, DLSZ_SIZE_X)
        DLGRESIZE_CONTROL(IDC_EDIT_MATCH_REVIEW, DLSZ_SIZE_X | DLSZ_SIZE_Y)
        DLGRESIZE_CONTROL(IDC_STATIC_REVIEW_FOOTER, DLSZ_SIZE_X | DLSZ_MOVE_Y)
        DLGRESIZE_CONTROL(IDC_BTN_REVIEW_SELECT_ALL, DLSZ_MOVE_Y)
        DLGRESIZE_CONTROL(IDC_BTN_REVIEW_COPY_ALL, DLSZ_MOVE_Y)
        DLGRESIZE_CONTROL(IDOK, DLSZ_MOVE_X | DLSZ_MOVE_Y)
    END_DLGRESIZE_MAP()
    LRESULT OnInitDialog(UINT, WPARAM, LPARAM, BOOL&) {
        discogger_help::install(m_hWnd, IDD_DIALOG_MATCH_REVIEW);
        DlgResize_Init(false, true);
        m_dark.AddDialog(m_hWnd);
        m_dark.AddControls(m_hWnd);
        uSetDlgItemText(m_hWnd, IDC_EDIT_MATCH_REVIEW, m_message);
        const HWND edit = GetDlgItem(IDC_EDIT_MATCH_REVIEW);
        ::SetFocus(edit);
        ::SendMessageW(edit, EM_SETSEL, 0, 0);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
        if (qa_cancel_on_open && !::PostMessageW(m_hWnd, WM_COMMAND, IDCANCEL, 0))
            EndDialog(-1);
#endif
        return FALSE;
    }
    LRESULT OnCopyAll(WORD, WORD, HWND, BOOL&) {
        // Copy the immutable review snapshot without moving the caret or scrolling.
        bool copied = false;
        try {
            ClipboardHelper::OpenScope scope;
            scope.Open(m_hWnd);
            ClipboardHelper::SetString(m_message);
            scope.Close();
            copied = ::IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE;
        } catch (...) {
            copied = false;
        }
        uSetDlgItemText(m_hWnd, IDC_STATIC_REVIEW_FOOTER, copied ?
            "Comparison copied. No tags were changed." :
            "Copy failed. Select all and press Ctrl+C to try again.");
        return 0;
    }
    LRESULT OnSelectAll(WORD, WORD, HWND, BOOL&) {
        const HWND edit = GetDlgItem(IDC_EDIT_MATCH_REVIEW);
        ::SetFocus(edit);
        ::SendMessageW(edit, EM_SETSEL, 0, -1);
        return 0;
    }
    LRESULT OnCloseCommand(WORD, WORD id, HWND, BOOL&) {
        EndDialog(id);
        return 0;
    }
    LRESULT OnClose(UINT, WPARAM, LPARAM, BOOL&) {
        EndDialog(IDCANCEL);
        return 0;
    }
};

// Reserve a separate submenu header ID; child commands must not collide
// with MusicBrainz or the other form commands, even on large compilations.
enum matching_form_menu_id : UINT {
    ID_URL_DC_INFO = 1000, ID_URL_LC_INFO, ID_URL_RELEASE, ID_URL_MASTER_RELEASE,
    ID_URL_ARTIST, ID_URL_ARTISTS_HEADER,
    ID_URL_ARTISTS, ID_URL_MB_REL = 1100, ID_URL_MB_RELGRP, ID_URL_MB_COVERS, ID_URL_MB_ARTIST, ID_URL_MB_LOAD
};
constexpr size_t matching_artist_menu_limit = ID_URL_MB_REL - ID_URL_ARTISTS;
// The original popup owns its submenus. Release on every return/exception,
// including the runner-only inspection of actual native menu objects.
struct matching_menu_owner {
    HMENU value;
    ~matching_menu_owner() { if (value) DestroyMenu(value); }
};
}
// The context-menu summary and native fixtures use the same read-only
// snapshot of every selected handle, independent of automatic mapping.
static discogger_search::local_release_summary matching_local_release_summary(metadb_handle_list_cref files) {
    discogger_search::local_release_summary summary;
    for (size_t i = 0; i < files.get_count(); ++i) {
        file_info_impl info;
        if (!files[i] || !files[i]->get_info(info)) {
            summary.observe_unavailable();
            continue;
        }
        const size_t count = info.meta_get_count_by_name("DISCOGS_RELEASE_ID");
        summary.observe(count, count ? info.meta_get("DISCOGS_RELEASE_ID", 0) : nullptr);
    }
    return summary;
}

//private
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
// Exercise the original TagWriter route against real host metadb snapshots.
// Forced hints affect only the disposable runner profile's synthetic handle;
// no physical tag update is invoked, and the original snapshot is restored.
static void runner_qa_numbered_track_matching(metadb_handle_list_cref files) {
    if (files.get_count() != 1 || !files[0])
        throw std::runtime_error("Numbered matching QA requires one synthetic handle");
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
        }
    } settings;
    CONF.match_tracks_using_duration = false;
    CONF.match_tracks_using_number = true;
    CONF.assume_tracks_sorted = true; // Invalid evidence must block this fallback.
    file_info_impl original;
    if (!files[0]->get_info(original))
        throw std::runtime_error("Numbered matching QA cannot read synthetic metadata");
    const auto stats = files[0]->get_filestats();
    const auto hint = [&](const file_info& info) {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(files[0], info, stats, true);
        hints->on_done();
    };
    auto release = std::make_shared<Release>("410998");
    release->loaded = release->loaded_preview = true;
    auto disc = std::make_shared<ReleaseDisc>();
    disc->disc_number = 1;
    auto track = std::make_shared<ReleaseTrack>();
    track->track_number = track->disc_track_number = 1;
    disc->tracks.append_single(track);
    release->discs.append_single(disc);
    TagWriter writer(std::make_shared<file_info_manager>(files), release);
    const auto check = [&](const char* track_value, const char* disc_value,
                           int expected, bool multiple_track = false, bool multiple_disc = false) {
        file_info_impl info = original;
        info.meta_remove_field("TRACKNUMBER");
        info.meta_remove_field("DISCNUMBER");
        info.meta_remove_field("TOTALTRACKS");
        info.meta_remove_field("TOTALDISCS");
        if (track_value) info.meta_set("TRACKNUMBER", track_value);
        if (disc_value) info.meta_set("DISCNUMBER", disc_value);
        if (multiple_track) info.meta_add("TRACKNUMBER", "2");
        if (multiple_disc) info.meta_add("DISCNUMBER", "2");
        hint(info);
        file_info_impl actual;
        if (!files[0]->get_info(actual) || !file_info::g_is_meta_equal(info, actual))
            throw std::runtime_error("Native numbered matching test snapshot was not applied");
        writer.match_tracks();
        if (writer.m_match_status != expected || writer.m_track_mappings.get_count() != 1 ||
            writer.m_track_mappings[0].enabled != (expected != MATCH_FAIL) ||
            writer.m_track_mappings[0].discogs_disc != 0 ||
            writer.m_track_mappings[0].discogs_track != 0 ||
            writer.m_track_mappings[0].file_index != 0)
            throw std::runtime_error(std::string("Native numbered matching accepted conflicting evidence: track=[") +
                (track_value ? track_value : "missing") + "] disc=[" +
                (disc_value ? disc_value : "missing") + "] status=" + std::to_string(writer.m_match_status));
    };
    try {
        for (const char* number : {"1", "01", " 1 ", "1/1", " 1 / 1 "}) {
            check(number, nullptr, MATCH_SUCCESS);
            check("1", number, MATCH_SUCCESS);
        }
        for (const char* number : {"1remix", "1.0", "+1", "-1", "0", "1/", "1/0",
                                  "2/1", "1/2x", "1/2/3", "2147483648", "1/2147483648", "2"}) {
            check(number, "1", MATCH_FAIL);
            check("1", number, MATCH_FAIL);
        }
        check("1", "1", MATCH_FAIL, true);
        check("1", "1", MATCH_FAIL, false, true);
        check(nullptr, "1remix", MATCH_FAIL);
        check(nullptr, nullptr, MATCH_ASSUME); // Truly absent numbering retains explicit opt-in.
        CONF.assume_tracks_sorted = false;
        check(nullptr, nullptr, MATCH_FAIL);
        check("1", "1", MATCH_SUCCESS); // Recovery after rejected/absent input.
        // Equal numbers and explicit assumed order cannot override a known mix conflict.
        const auto version_case = [&](const char* local, const char* remote, bool numbered,
                                      int expected, const char* additional = nullptr, const char* mix = nullptr, const char* version = nullptr) {
            CONF.match_tracks_using_number = numbered;
            CONF.assume_tracks_sorted = true;
            track->title = remote;
            file_info_impl info = original;
            for (const char* field : {"TITLE", "TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                info.meta_remove_field(field);
            if (local) info.meta_set("TITLE", local);
            if (additional) info.meta_add("TITLE", additional);
            info.meta_remove_field("REMIX");
            info.meta_remove_field("VERSION");
            if (mix) info.meta_set("REMIX", mix);
            if (version) info.meta_set("VERSION", version);
            if (numbered) info.meta_set("TRACKNUMBER", "1");
            hint(info);
            file_info_impl actual;
            if (!files[0]->get_info(actual) || !file_info::g_is_meta_equal(info, actual))
                throw std::runtime_error("Native track-version snapshot was not applied");
            writer.match_tracks();
            if (writer.m_match_status != expected || writer.m_track_mappings.get_count() != 1 ||
                writer.m_track_mappings[0].enabled != (expected != MATCH_FAIL) ||
                writer.m_track_mappings[0].file_index != 0)
                throw std::runtime_error("Native explicit track-version veto failed");
            using discogger_match_policy::review_reason;
            if (writer.m_match_review_reason != (expected == MATCH_FAIL ? review_reason::version : review_reason::none))
                throw std::runtime_error("Native track-version reason stale or absent");
        };
        version_case("Song (Radio Edit)", "Song [Extended Mix]", true, MATCH_FAIL);
        version_case("Song (Radio Edit)", "Song [Extended Mix]", false, MATCH_FAIL);
        version_case("Song (2025 Remaster)", "Song (2026 Remaster)", true, MATCH_FAIL);
        version_case("Insomnia (Monster Mix)", "Insomnia (Radio Edit)", true, MATCH_FAIL);
        version_case("Eple (Original Edit)", "Eple (Extended Edit)", false, MATCH_FAIL);
        version_case("Insomnia (Monster Mix)", "Insomnia [Monster Mix]", true, MATCH_SUCCESS);
        version_case("Song (Extended Mix)", "Song [Extended Mix]", true, MATCH_FAIL, "Song (Radio Edit)");
        version_case("Song (Extended Mix)", "Song [Extended Mix]", true, MATCH_SUCCESS);
        version_case("Song", "Song [Extended Mix]", false, MATCH_ASSUME);
        version_case(nullptr, "Song [Extended Mix]", true, MATCH_SUCCESS);
        version_case("Song", "Song [Extended Mix]", true, MATCH_FAIL, nullptr,"Radio Edit");
        version_case("Song", "Song [Extended Mix]", false, MATCH_FAIL, nullptr,nullptr,"Radio Edit");
        version_case("Song", "Song [Extended Mix]", true, MATCH_SUCCESS, nullptr,"Extended Mix");
        version_case("Song", "Song [Extended Mix]", true, MATCH_FAIL, nullptr,"Extended Mix","Dub Mix");
        const auto release_id_case = [&](const char* local, const char* extra, bool numbered, int expected) {
            CONF.match_tracks_using_number = numbered;
            CONF.assume_tracks_sorted = true;
            track->title = "";
            file_info_impl info = original;
            for (const char* field : {"TITLE", "TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS", "DISCOGS_RELEASE_ID"})
                info.meta_remove_field(field);
            if (local) info.meta_set("DISCOGS_RELEASE_ID", local);
            if (extra) info.meta_add("DISCOGS_RELEASE_ID", extra);
            if (numbered) info.meta_set("TRACKNUMBER", "1");
            hint(info);
            file_info_impl actual;
            if (!files[0]->get_info(actual) || !file_info::g_is_meta_equal(info, actual))
                throw std::runtime_error("Native release-ID snapshot was not applied");
            const auto summary = matching_local_release_summary(files);
            if (summary.unavailable || summary.mixed ||
                (local && extra && summary.invalid != 1) ||
                (!local && summary.missing != 1) ||
                (local && !extra && discogger_search::valid_release_id(local) &&
                 (summary.valid != 1 || summary.first_id != discogger_search::canonical_release_id(local))))
                throw std::runtime_error("Native matching local release summary failed");
            writer.match_tracks();
            if (writer.m_match_status != expected || writer.m_track_mappings.get_count() != 1 ||
                writer.m_track_mappings[0].enabled != (expected != MATCH_FAIL) ||
                writer.m_track_mappings[0].file_index != 0)
                throw std::runtime_error("Native existing release-ID veto failed");
            using discogger_match_policy::review_reason;
            if (writer.m_match_review_reason != (expected == MATCH_FAIL ? review_reason::release_id : review_reason::none))
                throw std::runtime_error("Native release-ID reason stale or absent");
        };
        release_id_case("410998", nullptr, true, MATCH_SUCCESS);
        release_id_case("000410998", nullptr, true, MATCH_SUCCESS);
        release_id_case("410999", nullptr, true, MATCH_FAIL);
        release_id_case("410999", nullptr, false, MATCH_FAIL);
        release_id_case("410998", "410999", true, MATCH_FAIL);
        release_id_case("410998x", nullptr, true, MATCH_FAIL);
        release_id_case("0", nullptr, false, MATCH_FAIL);
        release_id_case("410998", nullptr, false, MATCH_ASSUME);
        release_id_case(nullptr, nullptr, true, MATCH_SUCCESS);
        // The standard Discogs-specific edition fields are distinct from
        // generic DATE/COUNTRY and the user-customizable format expression.
        release->master_id = "410990";
        release->country = "Germany";
        release->release_year = "2024";
        for (const char* catalog : {"ABC-12", "XYZ 99", "none"}) {
            auto label = std::make_shared<ReleaseLabel>();
            label->catalog = catalog;
            release->labels.append_single(label);
        }
        const auto edition_case = [&](const char* field, const char* local, const char* extra,
                                     bool numbered, int expected, const char* local_id = nullptr) {
            CONF.match_tracks_using_number = numbered;
            CONF.assume_tracks_sorted = true;
            file_info_impl info = original;
            for (const char* name : {"TITLE", "TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS",
                    "DISCOGS_RELEASE_ID", "DISCOGS_MASTER_RELEASE_ID", "DISCOGS_COUNTRY",
                    "DISCOGS_RELEASE_YEAR", "DISCOGS_CATALOG"})
                info.meta_remove_field(name);
            if (local) info.meta_set(field, local);
            if (extra) info.meta_add(field, extra);
            if (local_id) info.meta_set("DISCOGS_RELEASE_ID", local_id);
            if (numbered) info.meta_set("TRACKNUMBER", "1");
            // Generic fields may describe the original issue or file format.
            info.meta_set("DATE", "1980");
            info.meta_set("DISCOGS_FORMAT", "custom display format");
            hint(info);
            file_info_impl actual;
            if (!files[0]->get_info(actual) || !file_info::g_is_meta_equal(info, actual))
                throw std::runtime_error("Native edition snapshot was not applied");
            writer.match_tracks();
            using discogger_match_policy::review_reason;
            const auto reason = expected != MATCH_FAIL ? review_reason::none :
                local_id ? review_reason::release_id : review_reason::edition;
            if (writer.m_match_status != expected || writer.m_match_review_reason != reason ||
                writer.m_track_mappings.get_count() != 1 ||
                writer.m_track_mappings[0].enabled != (expected != MATCH_FAIL) ||
                writer.m_track_mappings[0].file_index != 0 ||
                writer.m_track_mappings[0].discogs_disc != 0 || writer.m_track_mappings[0].discogs_track != 0)
                throw std::runtime_error("Native edition identity veto failed");
        };
        edition_case("DISCOGS_MASTER_RELEASE_ID", "000410990", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_MASTER_RELEASE_ID", "410991", nullptr, true, MATCH_FAIL);
        edition_case("DISCOGS_MASTER_RELEASE_ID", "410990x", nullptr, false, MATCH_FAIL);
        edition_case("DISCOGS_MASTER_RELEASE_ID", "410990", "410991", true, MATCH_FAIL);
        edition_case("DISCOGS_COUNTRY", " germany ", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_COUNTRY", "US", nullptr, true, MATCH_FAIL);
        edition_case("DISCOGS_COUNTRY", "Germany", "US", false, MATCH_FAIL);
        edition_case("DISCOGS_COUNTRY", "Unknown", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_RELEASE_YEAR", "2024", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_RELEASE_YEAR", "2023", nullptr, false, MATCH_FAIL);
        edition_case("DISCOGS_RELEASE_YEAR", "2024x", nullptr, true, MATCH_FAIL);
        edition_case("DISCOGS_RELEASE_YEAR", "0000", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_CATALOG", "abc-12", "XYZ 99", true, MATCH_SUCCESS);
        edition_case("DISCOGS_CATALOG", "ABC12", nullptr, true, MATCH_FAIL);
        edition_case("DISCOGS_CATALOG", "ABC-12", "OTHER", true, MATCH_FAIL);
        edition_case("DISCOGS_CATALOG", "none", nullptr, false, MATCH_ASSUME);
        edition_case("DISCOGS_COUNTRY", "US", nullptr, true, MATCH_FAIL, "410999");
        edition_case("DISCOGS_COUNTRY", nullptr, nullptr, true, MATCH_SUCCESS);
        release->master_id = "";
        edition_case("DISCOGS_MASTER_RELEASE_ID", "410990", nullptr, true, MATCH_FAIL);
        edition_case("DISCOGS_MASTER_RELEASE_ID", "0", nullptr, true, MATCH_FAIL);
        edition_case("DISCOGS_MASTER_RELEASE_ID", "0", nullptr, true, MATCH_SUCCESS, release->id.c_str());
        release->country = "";
        release->release_year = "";
        release->labels.force_reset();
        edition_case("DISCOGS_COUNTRY", "US", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_RELEASE_YEAR", "2024", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_CATALOG", "ABC-12", nullptr, true, MATCH_SUCCESS);
        edition_case("DISCOGS_COUNTRY", nullptr, nullptr, false, MATCH_ASSUME);
    } catch (...) {
        hint(original);
        throw;
    }
    hint(original);
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored))
        throw std::runtime_error("Native numbered matching QA did not restore its metadata snapshot");
    log_msg("DISCOGGER_NATIVE_NUMBER_METADATA_QA=PASS");
}

// Missing track numbers must not erase independent disc-number evidence.
// Only the existing synthetic handle and an isolated SDK-only QA handle are
// used; hinting never opens or writes physical media.
static void runner_qa_partial_disc_matching(metadb_handle_list_cref files) {
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
        }
    } settings;
    file_info_impl original;
    if (files.get_count() != 1 || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Partial disc matching QA requires one synthetic source");
    pfc::string8 second_path = files[0]->get_path();
    second_path << ".disc-hint-qa";
    auto second = metadb::get()->handle_create(playable_location_impl(second_path, 0));
    if (second == files[0]) throw std::runtime_error("Partial disc matching QA handle collision");
    metadb_handle_list selected = files;
    selected.add_item(second);
    const auto stats = files[0]->get_filestats();
    const auto hint = [&](metadb_handle_ptr item, const file_info& info) {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(item, info, stats, true);
        hints->on_done();
    };
    auto release = std::make_shared<Release>("410999");
    release->loaded = release->loaded_preview = true;
    for (int number : {1, 2}) {
        auto disc = std::make_shared<ReleaseDisc>();
        disc->disc_number = number;
        auto track = std::make_shared<ReleaseTrack>();
        track->track_number = number;
        track->disc_track_number = 1;
        track->discogs_duration_seconds = number == 1 ? 120 : 180;
        disc->tracks.append_single(track);
        release->discs.append_single(disc);
    }
    TagWriter writer(std::make_shared<file_info_manager>(selected), release);
    const auto check = [&](const char* first_disc, const char* second_disc,
                           bool duration, bool numbering, bool assumption, int expected,
                           const char* first_track = nullptr, const char* second_track = nullptr,
                           bool tied = false) {
        CONF.match_tracks_using_duration = duration;
        CONF.match_tracks_using_number = numbering;
        CONF.assume_tracks_sorted = assumption;
        release->discs[1]->tracks[0]->discogs_duration_seconds = tied ? 120 : 180;
        for (size_t i = 0; i < 2; ++i) {
            file_info_impl info = original;
            info.meta_remove_field("TRACKNUMBER");
            info.meta_remove_field("DISCNUMBER");
            info.meta_remove_field("TOTALTRACKS");
            info.meta_remove_field("TOTALDISCS");
            const char* value = i == 0 ? first_disc : second_disc;
            if (value) info.meta_set("DISCNUMBER", value);
            const char* track_value = i == 0 ? first_track : second_track;
            if (track_value) info.meta_set("TRACKNUMBER", track_value);
            // Unique durations deliberately reverse the positional order.
            info.set_length(i == 0 && !tied ? 180 : 120);
            hint(selected[i], info);
            file_info_impl actual;
            if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(info, actual) ||
                selected[i]->get_length() != info.get_length())
                throw std::runtime_error("Partial disc matching QA snapshot was not applied");
        }
        writer.match_tracks();
        if (writer.m_match_status != expected || writer.m_track_mappings.get_count() != 2)
            throw std::runtime_error(std::string("Native partial disc hints were discarded: expected=") +
                std::to_string(expected) + " actual=" + std::to_string(writer.m_match_status));
        for (size_t i = 0; i < 2; ++i) {
            const auto& mapping = writer.m_track_mappings[i];
            if (mapping.enabled != (expected != MATCH_FAIL) || mapping.file_index != i ||
                (expected != MATCH_FAIL && (mapping.discogs_track != 0 ||
                 mapping.discogs_disc != static_cast<int>(duration ? 1 - i : i))))
                throw std::runtime_error("Native partial disc matching lost approvals or chosen track identity");
        }
    };
    try {
        check("1", "2", false, true, true, MATCH_ASSUME);
        check("2", "1", false, true, true, MATCH_FAIL);
        check("2", nullptr, false, true, true, MATCH_FAIL);
        check(nullptr, "2", false, true, true, MATCH_ASSUME);
        check("3", "2", false, true, true, MATCH_FAIL);
        check("2", "1", true, true, true, MATCH_SUCCESS);
        check("1", "2", true, true, true, MATCH_FAIL); // Clear earlier duration approvals.
        check("2", "1", false, false, true, MATCH_ASSUME); // Explicitly disabled number matching.
        check("1", "2", false, true, false, MATCH_FAIL);
        check(nullptr, nullptr, false, true, true, MATCH_ASSUME);
        check("2", "1", true, true, false, MATCH_SUCCESS); // Recovery, no assumption needed.
        check(nullptr, nullptr, true, true, false, MATCH_SUCCESS, "1", "1");
        check(nullptr, nullptr, true, true, true, MATCH_SUCCESS, "2", "1");
        check(nullptr, nullptr, true, true, true, MATCH_SUCCESS, "1", nullptr);
        check(nullptr, nullptr, false, true, true, MATCH_FAIL, "1", "1");
        check(nullptr, nullptr, true, true, true, MATCH_FAIL, "1", "1", true);
        check(nullptr, nullptr, true, true, true, MATCH_FAIL, "1", "2");
        check(nullptr, nullptr, true, true, true, MATCH_FAIL, "1", "3");
        check(nullptr, nullptr, true, true, true, MATCH_FAIL, "1", "1junk");
        check(nullptr, nullptr, true, true, true, MATCH_SUCCESS, "1/2", "1/2");
        check(nullptr, nullptr, true, true, true, MATCH_FAIL, "1/3", "1");

        // Add an incompatible but strictly nearest track to the original
        // release topology. The final position guard must veto it.
        auto extra = std::make_shared<ReleaseTrack>();
        extra->track_number = 3;
        extra->disc_track_number = 2;
        extra->discogs_duration_seconds = 240;
        release->discs[1]->tracks.append_single(extra);
        pfc::string8 third_path = second_path;
        third_path << ".third";
        auto third = metadb::get()->handle_create(playable_location_impl(third_path, 0));
        if (third == files[0] || third == second)
            throw std::runtime_error("Ambiguous numbering QA handle collision");
        selected.add_item(third);
        TagWriter extended(std::make_shared<file_info_manager>(selected), release);
        const auto verify_extended = [&](const char* first, int expected) {
            CONF.match_tracks_using_duration = true;
            CONF.match_tracks_using_number = true;
            CONF.assume_tracks_sorted = true;
            const int lengths[] = {240, 180, 120};
            const int discs[] = {1, 1, 0}, tracks[] = {1, 0, 0};
            for (size_t i = 0; i < 3; ++i) {
                file_info_impl info = original;
                for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                    info.meta_remove_field(field);
                info.meta_set("TRACKNUMBER", i == 0 ? first : "1");
                info.set_length(lengths[i]);
                hint(selected[i], info);
                file_info_impl actual;
                if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(info, actual) ||
                    selected[i]->get_length() != info.get_length())
                    throw std::runtime_error("Ambiguous numbering QA snapshot not applied");
            }
            extended.match_tracks();
            using discogger_match_policy::review_reason;
            if (extended.m_match_status != expected || extended.m_track_mappings.get_count() != 3 ||
                extended.m_match_review_reason != (expected == MATCH_FAIL ? review_reason::numbering : review_reason::none))
                throw std::runtime_error("Native ambiguous numbering position guard failed");
            for (size_t i = 0; i < 3; ++i) {
                const auto& mapping = extended.m_track_mappings[i];
                if (mapping.enabled != (expected != MATCH_FAIL) || mapping.file_index != i ||
                    (expected != MATCH_FAIL && (mapping.discogs_disc != discs[i] || mapping.discogs_track != tracks[i])))
                    throw std::runtime_error("Native ambiguous numbering mapping identity failed");
            }
        };
        verify_extended("2", MATCH_SUCCESS);
        verify_extended("1", MATCH_FAIL);
        verify_extended("2", MATCH_SUCCESS);
    } catch (...) {
        hint(files[0], original);
        throw;
    }
    hint(files[0], original);
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored) ||
        files[0]->get_length() != original.get_length())
        throw std::runtime_error("Partial disc matching QA did not restore its synthetic source");
    log_msg("DISCOGGER_NATIVE_PARTIAL_DISC_MATCH_QA=PASS");
}

// Compare declared edition counters through the original automatic matcher.
static void runner_qa_release_totals_matching(metadb_handle_list_cref files) {
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
        }
    } settings;
    file_info_impl original;
    if (files.get_count() != 1 || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Release total QA requires one synthetic source");
    pfc::string8 path = files[0]->get_path();
    path << ".release-totals-qa";
    auto second = metadb::get()->handle_create(playable_location_impl(path, 0));
    if (second == files[0]) throw std::runtime_error("Release total QA handle collision");
    metadb_handle_list selected = files;
    selected.add_item(second);
    const auto stats = files[0]->get_filestats();
    const auto hint = [&](metadb_handle_ptr item, const file_info& info) {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(item, info, stats, true);
        hints->on_done();
    };
    auto release = std::make_shared<Release>("411000");
    release->loaded = release->loaded_preview = true;
    for (int number : {1, 2}) {
        auto disc = std::make_shared<ReleaseDisc>();
        disc->disc_number = number;
        auto track = std::make_shared<ReleaseTrack>();
        track->track_number = number;
        track->disc_track_number = 1;
        track->discogs_duration_seconds = number == 1 ? 120 : 180;
        disc->tracks.append_single(track);
        release->discs.append_single(disc);
    }
    TagWriter writer(std::make_shared<file_info_manager>(selected), release);
    enum class source { numbers, duration, assumption, disabled };
    const auto check = [&](const char* track_total, const char* disc_total,
                           const char* inline_track_total, const char* inline_disc_total,
                           int expected, source mode = source::numbers,
                           const char* duplicate_field = nullptr) {
        CONF.match_tracks_using_duration = mode == source::duration;
        CONF.match_tracks_using_number = mode != source::disabled;
        CONF.assume_tracks_sorted = true;
        file_info_impl expected_info[2];
        auto hints = metadb_hint_list_v3::create();
        for (size_t i = 0; i < 2; ++i) {
            auto& info = expected_info[i];
            info = original;
            for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                info.meta_remove_field(field);
            if (mode == source::numbers) {
                pfc::string8 track_number = "1"; // Per-disc numbering, both discs.
                pfc::string8 disc_number = std::to_string(i + 1).c_str();
                if (inline_track_total) track_number << "/" << inline_track_total;
                if (inline_disc_total) disc_number << "/" << inline_disc_total;
                info.meta_set("TRACKNUMBER", track_number);
                info.meta_set("DISCNUMBER", disc_number);
            }
            if (track_total) info.meta_set("TOTALTRACKS", track_total);
            if (disc_total) info.meta_set("TOTALDISCS", disc_total);
            if (duplicate_field) info.meta_add(duplicate_field, "3");
            info.set_length(i == 0 ? 180 : 120);
            hints->add_hint_forced(selected[i], info, stats, true);
        }
        hints->on_done();
        for (size_t i = 0; i < 2; ++i) {
            const auto& info = expected_info[i];
            file_info_impl actual;
            if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(info, actual) ||
                selected[i]->get_length() != info.get_length())
                throw std::runtime_error("Release total QA snapshot was not applied");
        }
        writer.match_tracks();
        if (writer.m_match_status != expected || writer.m_track_mappings.get_count() != 2)
            throw std::runtime_error(std::string("Native release total conflict: expected=") +
                std::to_string(expected) + " actual=" + std::to_string(writer.m_match_status));
        for (size_t i = 0; i < 2; ++i) {
            const auto& mapping = writer.m_track_mappings[i];
            const size_t target = mode == source::duration ? 1 - i : i;
            if (mapping.enabled != (expected != MATCH_FAIL) || mapping.file_index != i ||
                (expected != MATCH_FAIL && (mapping.discogs_disc != static_cast<int>(target) ||
                 mapping.discogs_track != 0)))
                throw std::runtime_error("Native release total validation lost candidate identity or approvals");
        }
    };
    try {
        check(nullptr, nullptr, nullptr, nullptr, MATCH_SUCCESS);
        check("2", "2", nullptr, nullptr, MATCH_SUCCESS);
        check("1", "2", nullptr, nullptr, MATCH_SUCCESS); // Per-disc track total.
        check(nullptr, nullptr, "2", "2", MATCH_SUCCESS);
        check("2", "2", "1", "2", MATCH_SUCCESS); // Local inline + global standalone total.
        check(nullptr, nullptr, "3", "2", MATCH_FAIL);
        check(nullptr, nullptr, "2", "3", MATCH_FAIL);
        check("3", "2", nullptr, nullptr, MATCH_FAIL);
        check("2", "1", nullptr, nullptr, MATCH_FAIL);
        for (const char* bad : {"0", "-1", "2junk", "2/2", "2147483648"}) {
            check(bad, "2", nullptr, nullptr, MATCH_FAIL);
            check("2", bad, nullptr, nullptr, MATCH_FAIL);
        }
        check("2", "2", nullptr, nullptr, MATCH_FAIL, source::numbers, "TOTALTRACKS");
        check("2", "2", nullptr, nullptr, MATCH_FAIL, source::numbers, "TOTALDISCS");
        check("2", "2", nullptr, nullptr, MATCH_SUCCESS, source::duration);
        check("3", "2", nullptr, nullptr, MATCH_FAIL, source::duration);
        check("2", "2", nullptr, nullptr, MATCH_ASSUME, source::assumption);
        check("2", "3", nullptr, nullptr, MATCH_FAIL, source::assumption);
        check("3", "3", nullptr, nullptr, MATCH_ASSUME, source::disabled);
        check("2", "2", nullptr, nullptr, MATCH_SUCCESS); // Recovery after rejection.

        // Different disc sizes distinguish a per-target-disc counter from a
        // whole-release counter, even after the duration matcher reorders files.
        auto extra_track = std::make_shared<ReleaseTrack>();
        extra_track->discogs_duration_seconds = 140;
        release->discs[0]->tracks.append_single(extra_track);
        pfc::string8 third_path = path;
        third_path << ".third";
        auto third = metadb::get()->handle_create(playable_location_impl(third_path, 0));
        if (third == files[0] || third == second)
            throw std::runtime_error("Mixed-disc total QA handle collision");
        selected.add_item(third);
        TagWriter mixed(std::make_shared<file_info_manager>(selected), release);
        const auto check_mixed = [&](const char* a, const char* b, const char* c, int expected) {
            CONF.match_tracks_using_duration = true;
            CONF.match_tracks_using_number = true;
            const char* totals[] = {a, b, c};
            const int lengths[] = {180, 120, 140};
            const int discs[] = {1, 0, 0}, tracks[] = {0, 0, 1};
            file_info_impl expected_info[3];
            auto hints = metadb_hint_list_v3::create();
            for (size_t i = 0; i < 3; ++i) {
                auto& info = expected_info[i];
                info = original;
                for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                    info.meta_remove_field(field);
                info.meta_set("TOTALTRACKS", totals[i]);
                info.set_length(lengths[i]);
                hints->add_hint_forced(selected[i], info, stats, true);
            }
            hints->on_done();
            for (size_t i = 0; i < 3; ++i) {
                const auto& info = expected_info[i];
                file_info_impl actual;
                if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(info, actual) ||
                    selected[i]->get_length() != info.get_length())
                    throw std::runtime_error("Mixed-disc total QA snapshot was not applied");
            }
            mixed.match_tracks();
            if (mixed.m_match_status != expected || mixed.m_track_mappings.get_count() != 3)
                throw std::runtime_error("Native mixed-disc totals did not constrain the chosen edition");
            for (size_t i = 0; i < 3; ++i) {
                const auto& mapping = mixed.m_track_mappings[i];
                if (mapping.enabled != (expected != MATCH_FAIL) || mapping.file_index != i ||
                    (expected != MATCH_FAIL && (mapping.discogs_disc != discs[i] ||
                     mapping.discogs_track != tracks[i])))
                    throw std::runtime_error("Native mixed-disc total validation lost the duration candidate");
            }
        };
        check_mixed("1", "2", "2", MATCH_SUCCESS);
        check_mixed("2", "1", "2", MATCH_FAIL);
        check_mixed("3", "3", "3", MATCH_SUCCESS);
        check_mixed("1", "2", "2", MATCH_SUCCESS);

        // Preserve conventional 1/12 numbering on a genuinely twelve-track
        // edition, rather than pretending that a one-track release has twelve.
        auto album = std::make_shared<Release>("411001");
        album->loaded = album->loaded_preview = true;
        auto album_disc = std::make_shared<ReleaseDisc>();
        album_disc->disc_number = 1;
        metadb_handle_list album_files = files;
        for (size_t i = 0; i < 12; ++i) {
            auto album_track = std::make_shared<ReleaseTrack>();
            album_track->track_number = album_track->disc_track_number = static_cast<int>(i + 1);
            album_disc->tracks.append_single(album_track);
            if (i != 0) {
                pfc::string8 album_path = path;
                album_path << ".album-" << std::to_string(i).c_str();
                album_files.add_item(metadb::get()->handle_create(playable_location_impl(album_path, 0)));
            }
        }
        album->discs.append_single(album_disc);
        TagWriter album_writer(std::make_shared<file_info_manager>(album_files), album);
        const auto check_album = [&](const char* declared, int expected) {
            CONF.match_tracks_using_duration = false;
            CONF.match_tracks_using_number = true;
            file_info_impl expected_info[12];
            auto hints = metadb_hint_list_v3::create();
            for (size_t i = 0; i < 12; ++i) {
                auto& info = expected_info[i];
                info = original;
                for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                    info.meta_remove_field(field);
                pfc::string8 number = std::to_string(i + 1).c_str();
                number << "/" << declared;
                info.meta_set("TRACKNUMBER", number);
                info.meta_set("DISCNUMBER", "1/1");
                info.meta_set("TOTALTRACKS", "12");
                info.meta_set("TOTALDISCS", "1");
                hints->add_hint_forced(album_files[i], info, stats, true);
            }
            hints->on_done();
            for (size_t i = 0; i < 12; ++i) {
                const auto& info = expected_info[i];
                file_info_impl actual;
                if (!album_files[i]->get_info(actual) || !file_info::g_is_meta_equal(info, actual))
                    throw std::runtime_error("Twelve-track edition QA snapshot was not applied");
            }
            album_writer.match_tracks();
            if (album_writer.m_match_status != expected || album_writer.m_track_mappings.get_count() != 12)
                throw std::runtime_error("Native twelve-track edition counter was not respected");
            for (size_t i = 0; i < 12; ++i) {
                const auto& mapping = album_writer.m_track_mappings[i];
                if (mapping.enabled != (expected != MATCH_FAIL) || mapping.file_index != i ||
                    (expected != MATCH_FAIL && (mapping.discogs_disc != 0 ||
                     mapping.discogs_track != static_cast<int>(i))))
                    throw std::runtime_error("Native twelve-track edition lost track identity or approvals");
            }
        };
        check_album("12", MATCH_SUCCESS);
        check_album("13", MATCH_FAIL);
        check_album("12", MATCH_SUCCESS);
        // R92: exercise full editions with a bonus track, and four discs
        // whose track numbers restart. Reverse file order to exclude a
        // positional fallback. One inconsistent final row vetoes approval.
        const auto check_edition = [&](size_t discs, size_t per_disc, bool conflict) {
            const size_t count = discs * per_disc;
            auto edition = std::make_shared<Release>("411092");
            edition->loaded = edition->loaded_preview = true;
            metadb_handle_list selection;
            auto hints = metadb_hint_list_v3::create();
            for (size_t d = 0; d < discs; ++d) {
                auto part = std::make_shared<ReleaseDisc>();
                part->disc_number = static_cast<int>(d + 1);
                for (size_t t = 0; t < per_disc; ++t) {
                    const size_t row = d * per_disc + t;
                    auto item = std::make_shared<ReleaseTrack>();
                    item->track_number = static_cast<int>(row + 1);
                    item->disc_track_number = static_cast<int>(t + 1);
                    part->tracks.append_single(item);
                    pfc::string8 location = path;
                    location << ".r92-" << std::to_string(count).c_str() << "-" << std::to_string(row).c_str();
                    auto handle = metadb::get()->handle_create(playable_location_impl(location, 0));
                    selection.add_item(handle);
                    file_info_impl info;
                    const size_t target = count - 1 - row;
                    info.meta_set("DISCNUMBER", std::to_string(1 + target / per_disc).c_str());
                    info.meta_set("TRACKNUMBER", std::to_string(1 + target % per_disc).c_str());
                    info.meta_set("TOTALDISCS", std::to_string(discs).c_str());
                    info.meta_set("TOTALTRACKS", std::to_string(
                        conflict && row + 1 == count ? per_disc - 1 : per_disc).c_str());
                    info.set_length(180);
                    hints->add_hint_forced(handle, info, stats, true);
                }
                edition->discs.append_single(part);
            }
            hints->on_done();
            CONF.match_tracks_using_number = true;
            CONF.match_tracks_using_duration = false;
            CONF.assume_tracks_sorted = false;
            const int passes = count == 256 && !conflict ? 15 : 1;
            for (int pass = 0; pass < passes; ++pass) {
                TagWriter candidate(std::make_shared<file_info_manager>(selection), edition);
                const auto start = discogger_timing::clock_type::now();
                candidate.match_tracks();
                if (count == 256 && !conflict) discogger_timing::match.record(start);
                if (candidate.m_match_status != (conflict ? MATCH_FAIL : MATCH_SUCCESS) ||
                    candidate.m_track_mappings.get_count() != count)
                    throw std::runtime_error("R92 edition approval mismatch");
                for (size_t row = 0; row < count; ++row) {
                    const auto& mapped = candidate.m_track_mappings[row];
                    const size_t target = count - 1 - row;
                    if (mapped.enabled == conflict || mapped.file_index != row ||
                        (!conflict && (mapped.discogs_disc != static_cast<int>(target / per_disc) ||
                                       mapped.discogs_track != static_cast<int>(target % per_disc))))
                        throw std::runtime_error("R92 edition mapping mismatch");
                }
            }
        };
        for (bool conflict : {false, true, false}) {
            check_edition(1, 13, conflict);
            check_edition(2, 7, conflict);
            check_edition(3, 7, conflict);
            check_edition(4, 3, conflict);
            check_edition(16, 16, conflict); // R94 indexed path and recovery
            check_edition(15, 17, conflict);
            check_edition(1, 257, conflict);
            check_edition(16, 32, conflict);
            check_edition(32, 32, conflict);
            check_edition(25, 41, conflict);
        }
    } catch (...) {
        hint(files[0], original);
        throw;
    }
    hint(files[0], original);
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored) ||
        files[0]->get_length() != original.get_length())
        throw std::runtime_error("Release total QA did not restore its synthetic source");
    log_msg("DISCOGGER_NATIVE_RELEASE_TOTAL_MATCH_QA=PASS");
}

// Exercise checked duration scoring through the original TagWriter route.
static void runner_qa_duration_domain_matching(metadb_handle_list_cref files) {
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        bool discard_suffix = CONF.discard_numeric_suffix;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
            CONF.discard_numeric_suffix = discard_suffix;
        }
    } settings;
    file_info_impl original;
    if (files.get_count() != 1 || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Duration domain QA requires one synthetic source");
    pfc::string8 path = files[0]->get_path();
    path << ".duration-domain-qa";
    auto second = metadb::get()->handle_create(playable_location_impl(path, 0));
    if (second == files[0]) throw std::runtime_error("Duration domain QA handle collision");
    metadb_handle_list selected = files;
    selected.add_item(second);
    const auto stats = files[0]->get_filestats();
    const auto restore = [&] {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(files[0], original, stats, true);
        hints->on_done();
    };
    auto release = std::make_shared<Release>("411002");
    release->loaded = release->loaded_preview = true;
    auto disc = std::make_shared<ReleaseDisc>();
    disc->disc_number = 1;
    disc->tracks.append_single(std::make_shared<ReleaseTrack>());
    disc->tracks.append_single(std::make_shared<ReleaseTrack>());
    release->discs.append_single(disc);
    TagWriter writer(std::make_shared<file_info_manager>(selected), release);
    const auto check = [&](double a, double b, int main_a, int main_b, int hidden_a, int hidden_b,
                           int expected, bool reversed = false, bool assumption = true, bool duration = true,
                           const char* local_version = nullptr, const char* remote_version = nullptr,
                           const char* first_release_id = nullptr, const char* second_release_id = nullptr,
                           const char* first_number = nullptr, const char* second_number = nullptr,
                           bool numbering = false,
                           discogger_match_policy::review_reason expected_reason = discogger_match_policy::review_reason::none,
                           const char* other_local = nullptr, const char* other_remote = nullptr,
                           const char* additional_title = nullptr,
                           const char* first_country = nullptr, const char* second_country = nullptr,
                           const char* first_artist = nullptr, const char* second_artist = nullptr,
                           const char* additional_artist = nullptr) {
        CONF.match_tracks_using_duration = duration;
        CONF.match_tracks_using_number = numbering;
        CONF.assume_tracks_sorted = assumption;
        const double lengths[] = {a, b};
        const int main[] = {main_a, main_b}, hidden[] = {hidden_a, hidden_b};
        file_info_impl expected_info[2];
        auto hints = metadb_hint_list_v3::create();
        for (size_t i = 0; i < 2; ++i) {
            disc->tracks[i]->track_number = disc->tracks[i]->disc_track_number = static_cast<int>(i + 1);
            disc->tracks[i]->discogs_duration_seconds = main[i];
            disc->tracks[i]->discogs_hidden_duration_seconds = hidden[i];
            const char* remote = i == (reversed ? 1u : 0u) ? remote_version : other_remote;
            disc->tracks[i]->title = remote ? remote : "";
            auto& info = expected_info[i];
            info = original;
            for (const char* field : {"TITLE", "TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS", "DISCOGS_RELEASE_ID"})
                info.meta_remove_field(field);
            const char* number = i == 0 ? first_number : second_number;
            if (number) info.meta_set("TRACKNUMBER", number);
            const char* local = i == 0 ? local_version : other_local;
            if (local) info.meta_set("TITLE", local);
            if (i == 0 && additional_title) info.meta_add("TITLE", additional_title);
            info.meta_remove_field("ARTIST");
            const char* artist = i == 0 ? first_artist : second_artist;
            if (artist) info.meta_set("ARTIST", artist);
            if (i == 0 && additional_artist) info.meta_add("ARTIST", additional_artist);
            info.meta_remove_field("DISCOGS_COUNTRY");
            const char* country = i == 0 ? first_country : second_country;
            if (country) info.meta_set("DISCOGS_COUNTRY", country);
            const char* local_id = i == 0 ? first_release_id : second_release_id;
            if (local_id) info.meta_set("DISCOGS_RELEASE_ID", local_id);
            info.set_length(lengths[i]);
            hints->add_hint_forced(selected[i], info, stats, true);
        }
        hints->on_done();
        for (size_t i = 0; i < 2; ++i) {
            file_info_impl actual;
            if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(expected_info[i], actual) ||
                selected[i]->get_length() != lengths[i])
                throw std::runtime_error("Duration domain QA snapshot was not applied");
        }
        const auto summary = matching_local_release_summary(selected);
        if (summary.unavailable ||
            (first_release_id && second_release_id &&
             summary.mixed != !discogger_search::same_positive_discogs_id(first_release_id, second_release_id)) ||
            summary.missing != static_cast<size_t>(!first_release_id) + static_cast<size_t>(!second_release_id))
            throw std::runtime_error("Native matching selection release summary failed");
        writer.match_tracks();
        if (writer.m_match_status != expected || writer.m_track_mappings.get_count() != 2)
            throw std::runtime_error(std::string("Native duration domain mismatch: expected=") +
                std::to_string(expected) + " actual=" + std::to_string(writer.m_match_status));
        if ((expected != MATCH_FAIL || expected_reason != discogger_match_policy::review_reason::none) &&
            writer.m_match_review_reason != expected_reason)
            throw std::runtime_error("Native duration/number reason stale or absent");
        for (size_t i = 0; i < 2; ++i) {
            const auto& mapping = writer.m_track_mappings[i];
            if (mapping.enabled != (expected != MATCH_FAIL) || mapping.file_index != i ||
                (expected != MATCH_FAIL && (mapping.discogs_disc != 0 ||
                 mapping.discogs_track != static_cast<int>(reversed ? 1 - i : i))))
                throw std::runtime_error("Native duration domain lost candidate identity or approvals");
            using discogger_match_policy::match_basis;
            const auto basis = writer.review_basis_for_pair(i, mapping.discogs_disc, mapping.discogs_track);
            if ((expected == MATCH_FAIL && basis != match_basis::none) ||
                (expected == MATCH_ASSUME && basis != match_basis::assumed_order) ||
                (expected == MATCH_SUCCESS && (basis == match_basis::none || basis == match_basis::assumed_order)) ||
                (expected != MATCH_FAIL && writer.review_basis_for_pair(i, 0, 1 - mapping.discogs_track) != match_basis::none))
                throw std::runtime_error("Native per-track automatic evidence lost or attached to wrong pair");
        }
        if (a == 120 && b == 120 && main_a == 120 && main_b == 120 && !hidden_a && !hidden_b) {
            const std::string review(writer.describe_match_review(0, 0, 0).c_str());
            if (review.find("not ranked or approved") == std::string::npos ||
                review.find("Disc 1, row 2") == std::string::npos)
                throw std::runtime_error("Native equal-duration alternative not displayed as review only");
        }
    };
    const int max = (std::numeric_limits<int>::max)();
    const int min = (std::numeric_limits<int>::min)();
    try {
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS);
        // Prior approvals must disappear before malformed trees reach any route.
        const auto track_a = disc->tracks[0];
        const auto track_b = disc->tracks[1];
        const auto restore_tree = [&] {
            release->discs.set_size(1);
            release->discs[0] = disc;
            disc->tracks.set_size(2);
            disc->tracks[0] = track_a;
            disc->tracks[1] = track_b;
        };
        try {
            for (int kind = 0; kind < 4; ++kind) {
                check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS);
                switch (kind) {
                case 0: release->discs[0].reset(); break;
                case 1: disc->tracks[1].reset(); break;
                case 2: release->discs.set_size(0); break;
                case 3: disc->tracks.set_size(0); break;
                }
                writer.match_tracks();
                const bool rejected = writer.m_match_status == MATCH_FAIL &&
                    writer.m_match_review_reason == discogger_match_policy::review_reason::insufficient &&
                    writer.m_track_mappings.get_count() == 0;
                restore_tree();
                if (!rejected) throw std::runtime_error("Native matching retained invalid topology approval");
                check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS);
            }
        } catch (...) { restore_tree(); throw; }
        log_msg("DISCOGGER_NATIVE_MATCHING_TOPOLOGY_QA=PASS cases=4");
        check(180, 120, 120, 180, 0, 0, MATCH_SUCCESS, true);
        check(150, 195, 120, 180, 30, 15, MATCH_SUCCESS);
        check(125, 185, 120, 180, 0, 0, MATCH_SUCCESS);
        // Individual disagreement cannot borrow the remaining album budget.
        check(125, 180, 120, 180, 0, 0, MATCH_SUCCESS);
        check(115, 180, 120, 180, 0, 0, MATCH_SUCCESS);
        check(126, 180, 120, 180, 0, 0, MATCH_FAIL);
        check(114, 180, 120, 180, 0, 0, MATCH_FAIL);
        check(180, 126, 120, 180, 0, 0, MATCH_FAIL, true);
        check(126, 185, 120, 180, 0, 0, MATCH_FAIL);
        // A missing duration or rounded zero is not positive match evidence.
        check(1, 180, 0, 180, 0, 0, MATCH_FAIL);
        check(0, 180, 1, 180, 0, 0, MATCH_FAIL);
        check(0.49, 180, 1, 180, 0, 0, MATCH_FAIL);
        check(3, 180, 0, 180, 3, 0, MATCH_SUCCESS);
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS);
        check(120, 180, -1, 180, 0, 0, MATCH_FAIL);
        check(120, 180, 120, 180, -1, 0, MATCH_FAIL);
        check(120, 180, min, 180, 0, 0, MATCH_FAIL);
        check(120, 180, 120, 180, max, 0, MATCH_FAIL);
        check(120, 180, max, 180, 1, 0, MATCH_FAIL);
        check(120, 180, 0, 0, -1, 0, MATCH_FAIL);
        check(120, 180, 0, 0, 0, 0, MATCH_ASSUME);
        check(120, 180, 0, 0, 0, 0, MATCH_FAIL, false, false);
        check(120, static_cast<double>(max) + 1, 120, max, 0, 0, MATCH_FAIL);
        check(120, 120, 120, 120, 0, 0, MATCH_FAIL);
        const auto combined = [&](int a, int b, int main_a, int main_b,
                                  const char* first, const char* second, int expected,
                                  bool numbering = true, const char* local_mix = nullptr,
                                  const char* remote_mix = nullptr, const char* release_id = nullptr) {
            check(a, b, main_a, main_b, 0, 0, expected, true, true, true,
                  local_mix, remote_mix, release_id, nullptr, first, second, numbering);
        };
        combined(120, 120, 120, 120, "2", "1", MATCH_SUCCESS);
        combined(122, 122, 120, 124, "2", "1", MATCH_SUCCESS);
        combined(125, 125, 120, 120, "2", "1", MATCH_SUCCESS);
        combined(126, 126, 120, 120, "2", "1", MATCH_FAIL);
        combined(120, 125, 120, 125, "2", "1", MATCH_FAIL);
        combined(120, 120, 120, 120, "2", "2", MATCH_FAIL);
        combined(120, 120, 120, 120, "2", nullptr, MATCH_FAIL);
        combined(120, 120, 120, 120, "2junk", "1", MATCH_FAIL);
        combined(120, 120, 120, 120, "2", "1", MATCH_FAIL, false);
        combined(120, 120, 120, 120, "2", "1", MATCH_FAIL, true,
                 "Song (Radio Edit)", "Song (Extended Mix)");
        combined(120, 120, 120, 120, "2", "1", MATCH_FAIL, true,
                 nullptr, nullptr, "411003");
        combined(120, 120, 120, 120, "2", "1", MATCH_SUCCESS);
        using discogger_match_policy::review_reason;
        const auto partial = [&](int a, int b, int main_a, int main_b,
                                 const char* first, const char* second, int expected,
                                 review_reason reason = review_reason::none,
                                 bool use_duration = true) {
            check(a, b, main_a, main_b, 0, 0, expected, true, true, use_duration,
                  nullptr, nullptr, nullptr, nullptr, first, second, true, reason);
        };
        partial(180, 120, 120, 180, "2", nullptr, MATCH_SUCCESS);
        partial(180, 120, 120, 180, nullptr, "1", MATCH_SUCCESS);
        partial(180, 120, 120, 180, "1", nullptr, MATCH_FAIL, review_reason::duration);
        partial(180, 120, 120, 180, "2junk", nullptr, MATCH_FAIL, review_reason::numbering);
        partial(180, 120, 120, 180, "3", nullptr, MATCH_FAIL, review_reason::numbering);
        partial(180, 126, 120, 180, "2", nullptr, MATCH_FAIL, review_reason::duration);
        partial(120, 120, 120, 120, "2", nullptr, MATCH_FAIL, review_reason::duration);
        partial(180, 120, 0, 0, "2", nullptr, MATCH_FAIL, review_reason::numbering);
        partial(180, 120, 120, 180, "2", nullptr, MATCH_FAIL, review_reason::numbering, false);
        partial(122, 120, 120, 124, "2", nullptr, MATCH_SUCCESS);
        partial(180, 120, 120, 180, nullptr, "1", MATCH_SUCCESS);
        check(120, 180, 0, 0, 0, 0, MATCH_FAIL, false, false, true,
              nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, true, review_reason::insufficient);
        // Full title evidence may resolve equal duration scores, but never
        // approve on title alone or erase a known number/release conflict.
        const auto title_tie = [&](const char* first, const char* second,
                                   const char* remote_first, const char* remote_second,
                                   int expected, const char* extra = nullptr,
                                   const char* local_id = nullptr,
                                   int file_length = 120, int remote_length = 120,
                                   bool duration_enabled = true, bool assume = true) {
            check(file_length, file_length, remote_length, remote_length, 0, 0,
                  expected, true, assume, duration_enabled, first, remote_first,
                  local_id, nullptr, nullptr, nullptr, false, review_reason::none,
                  second, remote_second, extra);
        };
        title_tie("Song (Radio Edit)", "Song (Extended Mix)",
                  "Song (Radio Edit)", "Song (Extended Mix)", MATCH_SUCCESS);
        title_tie("  song (radio edit) ", "SONG (EXTENDED MIX)",
                  "Song (Radio Edit)", "Song (Extended Mix)", MATCH_SUCCESS);
        title_tie("Jóga (Howie B Main Mix)", "Jóga (Howie B Alternate Mix)",
                  "Jóga (Howie B Main Mix)", "Jóga (Howie B Alternate Mix)", MATCH_SUCCESS);
        title_tie("Song", "Other", "Song", "Other", MATCH_SUCCESS, nullptr, nullptr, 125);
        title_tie("Song", "Other", "Song", "Other", MATCH_FAIL, nullptr, nullptr, 126);
        title_tie("Song", "Other", "Song", "Song", MATCH_FAIL);
        title_tie("Song", "Song", "Song", "Other", MATCH_FAIL);
        title_tie("Song (Radio Edit)", "Song [Radio Edit]",
                  "Song (Radio Edit)", "Song [Radio Edit]", MATCH_FAIL);
        title_tie("Song", "Song (Extended Mix)", "Song", "Song (Extended Mix)", MATCH_FAIL);
        title_tie("Song (Extended Mix)", "Song", "Song (Extended Mix)", "Song", MATCH_FAIL);
        title_tie("Café", "Cafe", "Café", "Cafe", MATCH_FAIL);
        title_tie("Song", nullptr, "Song", "Other", MATCH_FAIL);
        title_tie(nullptr, "Other", "Song", "Other", MATCH_FAIL);
        title_tie("Song", "Other", "Song", nullptr, MATCH_FAIL);
        title_tie("Song", "Other", "Song", "Other", MATCH_FAIL, "Other");
        title_tie("Song", "Other", "Song", "Other", MATCH_FAIL, nullptr, "411003");
        title_tie("Song", "Other", "Song", "Other", MATCH_FAIL, nullptr, nullptr,
                  120, 120, false, false);
        title_tie("Song", "Other", "Song", "Other", MATCH_FAIL, nullptr, nullptr,
                  120, 0, true, false);
        title_tie("Song", "Other", "Song", "Other", MATCH_SUCCESS);
        // A numbered row may coexist with independently identified title rows.
        check(120, 120, 120, 120, 0, 0, MATCH_SUCCESS, true, true, true,
              "Song (Radio Edit)", "Song (Radio Edit)", nullptr, nullptr, "2", nullptr,
              true, review_reason::none, "Song (Extended Mix)", "Song (Extended Mix)");
        check(120, 120, 120, 120, 0, 0, MATCH_FAIL, true, true, true,
              "Song (Radio Edit)", "Song (Radio Edit)", nullptr, nullptr, "1", nullptr,
              true, review_reason::duration, "Song (Extended Mix)", "Song (Extended Mix)");
        check(120, 120, 120, 120, 0, 0, MATCH_FAIL, true, true, true,
              "Song (Radio Edit)", "Song (Radio Edit)", nullptr, nullptr, "2junk", nullptr,
              true, review_reason::numbering, "Song (Extended Mix)", "Song (Extended Mix)");
        // DG-R2-F002: independent numbering plus complete titles and
        // admissible duration evidence can identify a unique non-nearest row.
        check(301, 300, 300, 301, 0, 0, MATCH_SUCCESS, false, true, true,
              "Alpha", "Alpha", nullptr, nullptr, "1", "2", true,
              review_reason::none, "Beta", "Beta");
        check(301, 300, 300, 301, 0, 0, MATCH_SUCCESS, false, true, true,
              "Alpha", "Alpha", nullptr, nullptr, "1", nullptr, true,
              review_reason::none, "Beta", "Beta");
        check(301, 300, 301, 300, 0, 0, MATCH_SUCCESS, true, true, true,
              "Alpha", "Alpha", nullptr, nullptr, "2", "1", true,
              review_reason::none, "Beta", "Beta");
        check(306, 300, 300, 301, 0, 0, MATCH_FAIL, false, true, true,
              "Alpha", "Alpha", nullptr, nullptr, "1", "2", true,
              review_reason::duration, "Beta", "Beta");
        // A title must not justify choosing the more distant remaining row.
        check(120, 120, 120, 122, 0, 0, MATCH_FAIL, false, true, true,
              "Other", "Other", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::duration, "Song", "Song");
        check(120, 121, 120, 180, 0, 0, MATCH_FAIL);
        check(120, 180, 0, 180, 120, 0, MATCH_SUCCESS);
        check(120, 180, 0, 0, 120, 180, MATCH_ASSUME);
        check(120, 180, -1, 180, 0, 0, MATCH_ASSUME, false, true, false);
        // A unique other-track title vetoes any automatic route. Duration
        // and numbering cannot overwrite this independent contradictory evidence.
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, true,
              "Sunset", "Sunrise", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::title, "Sunrise", "Sunset");
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, false,
              "Sunset", "Sunrise", nullptr, nullptr, "1", "2", true,
              review_reason::title, "Sunrise", "Sunset");
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, false,
              "Sunset", "Sunrise", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::title, "Sunrise", "Sunset");
        // A later row must disable the entire candidate, not just its row.
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, true,
              "Sunrise", "Sunrise", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::title, "Sunrise", "Sunset");
        // Preserve the established concrete release-ID conflict priority.
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, true,
              "Sunset", "Sunrise", "411003", nullptr, nullptr, nullptr, false,
              review_reason::release_id, "Sunrise", "Sunset");
        // Missing, unrelated and non-unique titles are not veto evidence.
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "Sunrise", "Sunrise", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::none, "Sunset", "Sunset");
        // R85: a late same-title alternative with unknown duration must
        // precede unrelated equal-length rows; cap output and count omissions.
        {
            const auto other = disc->tracks[1];
            const int saved_duration = other->discogs_duration_seconds;
            auto before = writer.m_track_mappings[0];
            const auto previous_status = writer.m_match_status;
            other->discogs_duration_seconds = 120;
            for (size_t n = 0; n < 5; ++n) {
                auto candidate = std::make_shared<ReleaseTrack>();
                candidate->title = "Duration-only candidate";
                candidate->discogs_duration_seconds = 120;
                disc->tracks.append_single(candidate);
            }
            auto exact = std::make_shared<ReleaseTrack>();
            exact->title = "Sunrise";
            disc->tracks.append_single(exact);
            const std::string review(writer.describe_match_review(0, 0, 0).c_str());
            disc->tracks.set_size(2);
            other->discogs_duration_seconds = saved_duration;
            const auto identity_row = review.find("Disc 1, row 8: Sunrise (duration unknown)");
            const auto duration_row = review.find("Disc 1, row 2");
            if (identity_row == std::string::npos || duration_row == std::string::npos ||
                identity_row >= duration_row || review.find("Disc 1, row 5") != std::string::npos ||
                review.find("+3 more") == std::string::npos ||
                writer.m_track_mappings[0] != before ||
                writer.m_track_mappings[0].basis != before.basis ||
                writer.m_match_status != previous_status)
                throw std::runtime_error("Native title-only alternative lost or review modified mapping");
        }

        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "Unrelated", "Sunrise", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::none, nullptr, "Sunset");
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "Sunset", "Sunrise", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::none, nullptr, "Sunset", "Unrelated");
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "Sunset", nullptr, nullptr, nullptr, nullptr, nullptr, false,
              review_reason::none, "Sunset", "Sunset");
        // Exact full titles that differ only by a possible base/suffix
        // relationship are not unique contradictory evidence.
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "Sunset (Mix)", "Sunset", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::none, "Sunset (Mix)", "Sunset (Mix)");
        check(180, 120, 120, 180, 0, 0, MATCH_SUCCESS, true, true, true,
              "Sunset", "Sunset", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::none, "Sunrise", "Sunrise");
        // Compilation: an exact duplicate title alone is neutral, but two
        // distinct single explicit track credits can contradict the assignment.
        auto artist_a = std::make_shared<Artist>("42001");
        auto artist_b = std::make_shared<Artist>("42002");
        auto credit_a = std::make_shared<ReleaseArtist>("42001", artist_a);
        auto credit_b = std::make_shared<ReleaseArtist>("42002", artist_b);
        credit_a->name = "Alpha"; credit_b->name = "Beta";
        disc->tracks[0]->artists.append_single(credit_a);
        disc->tracks[1]->artists.append_single(credit_b);
        disc->tracks[0]->has_explicit_track_artists = disc->tracks[1]->has_explicit_track_artists = true;
        const auto credit_case = [&](const char* first, const char* second, int expected,
                                     int mode = 0, const char* extra = nullptr) {
            check(120, 180, 120, 180, 0, 0, expected, false, true, mode == 0,
                  "Shared Title", "Shared Title", nullptr, nullptr,
                  mode == 1 ? "1" : nullptr, mode == 1 ? "2" : nullptr, mode == 1,
                  expected == MATCH_FAIL ? review_reason::title : review_reason::none,
                  "Shared Title", "Shared Title", nullptr, nullptr, nullptr, first, second, extra);
        };
        credit_case("Alpha", "Beta", MATCH_SUCCESS);
        // Homonymous credits cannot resolve equal title and duration by name.
        credit_b->name = "Alpha";
        check(300, 300, 300, 300, 0, 0, MATCH_FAIL, false, false, true,
              "Shared Title", "Shared Title", nullptr, nullptr, nullptr, nullptr,
              false, review_reason::none, "Shared Title", "Shared Title",
              nullptr, nullptr, nullptr, "Alpha", "Alpha");
        credit_b->name = "Beta";
        // Same-title compilation rows: known explicit single track credits
        // distinguish otherwise equal duration candidates.
        check(300, 300, 300, 300, 0, 0, MATCH_SUCCESS, false, true, true,
              "Shared Title", "Shared Title", nullptr, nullptr, nullptr, nullptr,
              false, review_reason::none, "Shared Title", "Shared Title",
              nullptr, nullptr, nullptr, "Alpha", "Beta");
        check(301, 300, 300, 301, 0, 0, MATCH_SUCCESS, false, true, true,
              "Shared Title", "Shared Title", nullptr, nullptr, nullptr, nullptr,
              false, review_reason::none, "Shared Title", "Shared Title",
              nullptr, nullptr, nullptr, "Alpha", "Beta");
        credit_case("Beta", "Alpha", MATCH_FAIL);
        credit_case("Beta", "Alpha", MATCH_FAIL, 1);
        credit_case("Beta", "Alpha", MATCH_FAIL, 2);
        credit_case(" alpha ", "BETA", MATCH_SUCCESS, 1);
        credit_case("Alpha", "Beta", MATCH_ASSUME, 2);
        credit_case("Beta", nullptr, MATCH_SUCCESS, 0, "Alpha");
        credit_case("Unknown", "Other", MATCH_SUCCESS);
        credit_b->anv = "Alias";
        credit_case("Beta", "Alpha", MATCH_SUCCESS);
        credit_b->anv = "";
        credit_b->id = "042001";
        credit_case("Beta", "Alpha", MATCH_SUCCESS);
        credit_b->id = "42002";
        disc->tracks[1]->has_explicit_track_artists = false;
        credit_case("Beta", "Alpha", MATCH_SUCCESS);
        disc->tracks[1]->has_explicit_track_artists = true;
        credit_case("Beta", "Alpha", MATCH_FAIL);
        credit_case("Alpha", "Beta", MATCH_SUCCESS);
        // DG-R2-F003: use the actual standard display formatter, not a
        // guessed normalization. Both display spellings may be identical.
        CONF.discard_numeric_suffix = true;
        credit_a->name = "Echo"; credit_b->name = "Echo (2)";
        credit_case("Echo", "Echo", MATCH_SUCCESS, 1);
        // Same displayed artist, same title, same duration: no independent
        // identity evidence, hence no automatic selection.
        check(300, 300, 300, 300, 0, 0, MATCH_FAIL, false, true, true,
              "Shared Title", "Shared Title", nullptr, nullptr, nullptr, nullptr,
              false, review_reason::duration, "Shared Title", "Shared Title",
              nullptr, nullptr, nullptr, "Echo", "Echo");
        log_msg("DISCOGGER_NATIVE_REVIEW_II_F002_JOINT=PASS");
        CONF.discard_numeric_suffix = false;
        credit_case("Echo", "Echo", MATCH_FAIL, 1);
        credit_a->name = "Alpha"; credit_b->name = "Beta";
        CONF.discard_numeric_suffix = settings.discard_suffix;
        // DG-R2-F012: two known Beta alternatives still contradict Alpha.
        {
            pfc::string8 third_path = files[0]->get_path();
            third_path << ".duration-domain-qa-third";
            const auto third = metadb::get()->handle_create(playable_location_impl(third_path, 0));
            if (!third || third == files[0] || third == second)
                throw std::runtime_error("Compilation third handle collision");
            auto third_track = std::make_shared<ReleaseTrack>();
            third_track->artists.append_single(credit_b);
            third_track->has_explicit_track_artists = true;
            disc->tracks.append_single(third_track);
            metadb_handle_list all = selected;
            all.add_item(third);
            CONF.match_tracks_using_duration = true;
            CONF.match_tracks_using_number = true;
            CONF.assume_tracks_sorted = true;
            auto hints = metadb_hint_list_v3::create();
            for (size_t i = 0; i < 3; ++i) {
                auto& track = disc->tracks[i];
                track->title = "Shared Title";
                track->track_number = track->disc_track_number = static_cast<int>(i + 1);
                track->discogs_duration_seconds = static_cast<int>(300 + i);
                track->discogs_hidden_duration_seconds = 0;
                file_info_impl info = original;
                for (const char* field : {"TITLE","ARTIST","TRACKNUMBER","DISCNUMBER","TOTALTRACKS","TOTALDISCS","DISCOGS_RELEASE_ID","DISCOGS_COUNTRY"})
                    info.meta_remove_field(field);
                info.meta_set("TITLE", "Shared Title");
                info.meta_set("ARTIST", "Beta");
                info.meta_set("TRACKNUMBER", std::to_string(i + 1).c_str());
                info.set_length(static_cast<double>(300 + i));
                hints->add_hint_forced(all[i], info, stats, true);
            }
            hints->on_done();
            TagWriter three(std::make_shared<file_info_manager>(all), release);
            three.match_tracks();
            if (three.m_match_status != MATCH_FAIL || three.m_match_review_reason != review_reason::title ||
                three.m_track_mappings.get_count() != 3)
                throw std::runtime_error("DG-R2-F012 compilation contradiction not rejected");
            for (size_t i = 0; i < 3; ++i)
                if (three.m_track_mappings[i].enabled)
                    throw std::runtime_error("DG-R2-F012 approved a contradictory mapping");
            disc->tracks.set_size(2);
        }
        disc->tracks[0]->artists.set_size(0);
        disc->tracks[1]->artists.set_size(0);
        disc->tracks[0]->has_explicit_track_artists = disc->tracks[1]->has_explicit_track_artists = false;
        // DG-R2-F001: real matcher on duration, number and assumed-order paths.
        const std::pair<const char*, const char*> version_cases[] = {
            {"Aurora (Instrumental)", "Aurora (Vocal Mix)"},
            {"Aurora (Dub)", "Aurora (Vocal Mix)"},
            {"Aurora (Live)", "Aurora (Original Mix)"},
            {"Aurora (2011 Remastered)", "Aurora (2020 Remastered)"}
        };
        for (const auto& pair : version_cases) {
            check(300, 180, 300, 180, 0, 0, MATCH_FAIL, false, true, true,
                  pair.first, pair.second, nullptr, nullptr, "1", "2", true, review_reason::version);
            check(300, 180, 300, 180, 0, 0, MATCH_FAIL, false, true, false,
                  pair.first, pair.second, nullptr, nullptr, "1", "2", true, review_reason::version);
            check(300, 180, 300, 180, 0, 0, MATCH_FAIL, false, true, false,
                  pair.first, pair.second, nullptr, nullptr, nullptr, nullptr, false, review_reason::version);
        }
        log_msg("DISCOGGER_NATIVE_REVIEW_II_BLOCK_A=PASS");
        // Short explicit titles use exact base identity, not the discovery minimum.
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, true,
              "Go (Radio Edit)", "Go (Extended Mix)", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::version);
        check(180, 120, 120, 180, 0, 0, MATCH_FAIL, true, true, true,
              "X (Radio Edit)", "x [Extended Mix]", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::version);
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, false,
              "Go (Radio Edit)", "Go (Extended Mix)", nullptr, nullptr, "1", "2", true,
              review_reason::version);
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, false,
              "Go (Radio Edit)", "Go (Extended Mix)", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::version);
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "Go (Extended Mix)", "go [extended mix]");
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "A! (Radio Edit)", "A (Extended Mix)");
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS, false, true, true,
              "E.P (Radio Edit)", "E P (Extended Mix)");
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, true,
              "E.P (Radio Edit)", "e.p [Extended Mix]", nullptr, nullptr, nullptr, nullptr, false,
              review_reason::version);
        // Same duration (including reversed mappings), but different explicit mix.
        check(120, 180, 120, 180, 0, 0, MATCH_FAIL, false, true, true,
              "Song (Radio Edit)", "Song (Extended Mix)");
        check(180, 120, 120, 180, 0, 0, MATCH_FAIL, true, true, true,
              "Song (Radio Edit)", "Song [Extended Mix]");
        check(180, 120, 120, 180, 0, 0, MATCH_SUCCESS, true, true, true,
              "Song (Extended Mix)", "Song [Extended Mix]");
        check(180, 120, 120, 180, 0, 0, MATCH_FAIL, true, true, true,
              "Jóga (Howie B Main Mix)", "Jóga (Howie B Alternate Mix)");
        // One conflicting later file vetoes the entire reversed duration candidate.
        check(180, 120, 120, 180, 0, 0, MATCH_FAIL, true, true, true,
              nullptr, nullptr, "411002", "411003");
        check(180, 120, 120, 180, 0, 0, MATCH_SUCCESS, true, true, true,
              nullptr, nullptr, "000411002", "411002");
        release->country = "Germany";
        check(180, 120, 120, 180, 0, 0, MATCH_SUCCESS, true, true, true,
              nullptr, nullptr, "411002", "411002", nullptr, nullptr, false, review_reason::none,
              nullptr, nullptr, nullptr, "Germany", "germany");
        check(180, 120, 120, 180, 0, 0, MATCH_FAIL, true, true, true,
              nullptr, nullptr, "411002", "411002", nullptr, nullptr, false, review_reason::edition,
              nullptr, nullptr, nullptr, "Germany", "US");
        check(180, 120, 120, 180, 0, 0, MATCH_FAIL, true, true, true,
              nullptr, nullptr, "411002", "411003", nullptr, nullptr, false, review_reason::release_id,
              nullptr, nullptr, nullptr, "US", "Germany");
        check(180, 120, 120, 180, 0, 0, MATCH_SUCCESS, true, true, true,
              nullptr, nullptr, "411002", "411002", nullptr, nullptr, false, review_reason::none,
              nullptr, nullptr, nullptr, nullptr, "Germany");
        check(180, 120, 120, 180, 0, 0, MATCH_SUCCESS, true, true, true,
              nullptr, nullptr, nullptr, "411002");
        check(120, 180, 120, 180, 0, 0, MATCH_SUCCESS);
    } catch (...) {
        restore();
        throw;
    }
    restore();
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored) ||
        files[0]->get_length() != original.get_length())
        throw std::runtime_error("Duration domain QA did not restore its synthetic source");
    log_msg("DISCOGGER_NATIVE_DURATION_DOMAIN_QA=PASS");
}

// Original JSON tracklist -> ReleaseTrack -> TagWriter, using only synthetic
// host metadata hints. No API requests, physical files or tag writes.
static void runner_qa_duration_text_matching(metadb_handle_list_cref files) {
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        bool hidden = CONF.parse_hidden_as_regular;
        bool titles = CONF.parse_hidden_merge_titles;
        int flags = CONF.cache_offline_cache_flag;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
            CONF.parse_hidden_as_regular = hidden;
            CONF.parse_hidden_merge_titles = titles;
            CONF.cache_offline_cache_flag = flags;
        }
    } settings;
    struct json_input {
        json_t* value;
        explicit json_input(const std::string& raw) : value(json_loads(raw.c_str(), 0, nullptr)) {
            if (!value) throw std::runtime_error("Invalid synthetic duration JSON");
        }
        ~json_input() { json_decref(value); }
    };
    file_info_impl original;
    if (files.get_count() != 1 || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Duration text QA requires one synthetic source");
    pfc::string8 path = files[0]->get_path();
    path << ".duration-text-qa";
    const auto second = metadb::get()->handle_create(playable_location_impl(path, 0));
    if (second == files[0]) throw std::runtime_error("Duration text QA handle collision");
    metadb_handle_list selected = files;
    selected.add_item(second);
    const auto stats = files[0]->get_filestats();
    auto restore = [&] {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(files[0], original, stats, true);
        hints->on_done();
    };
    CONF.match_tracks_using_duration = true;
    CONF.match_tracks_using_number = false;
    CONF.assume_tracks_sorted = true;
    CONF.parse_hidden_as_regular = false;
    CONF.parse_hidden_merge_titles = true;
    CONF.cache_offline_cache_flag |= Offline::CacheFlags::MERGE_SUBTRACKS | Offline::CacheFlags::MERGE_TRACKS_TO_HEADER;
    size_t cases = 0;
    const auto check = [&](const std::string& raw, int expected, int total, int hidden = 0,
                           double first_length = 120, double second_length = 180, bool reversed = false) {
        json_input tracklist(raw);
        json_input formats(R"([{"name":"CD","qty":"1","descriptions":[]}])");
        auto release = std::make_shared<Release>("411002");
        release->loaded = release->loaded_preview = true;
        parseReleaseFormats(formats.value, release->formats);
        // The enclosing original release parser derives this from CD qty=1.
        release->discogs_total_discs = 1;
        parseAllReleaseTracks(tracklist.value, true, release->formats, release.get(), release.get(), release.get());
        if (release->discs.get_count() != 1 || release->discs[0]->tracks.get_count() != 2)
            throw std::runtime_error(std::string("Original duration parser lost synthetic track topology case=") +
                std::to_string(cases) + " discs=" + std::to_string(release->discs.get_count()) +
                " tracks=" + std::to_string(release->get_total_track_count()) + " json=" + raw);
        const auto track = release->discs[0]->tracks[0];
        int seconds = 99;
        auto encoded = track->get_discogs_duration_seconds();
        if (track->discogs_hidden_duration_seconds != hidden ||
            track->try_duration_seconds(seconds) != (total >= 0) ||
            (total >= 0 && (seconds != total || !encoded.get_cvalue().equals(std::to_string(total).c_str()))) ||
            (total < 0 && !encoded.get_cvalue().is_empty()))
            throw std::runtime_error("Original duration parser published invalid numeric evidence");
        const double lengths[] = {first_length, second_length};
        file_info_impl expected_info[2];
        auto hints = metadb_hint_list_v3::create();
        for (size_t i = 0; i < 2; ++i) {
            expected_info[i] = original;
            for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                expected_info[i].meta_remove_field(field);
            expected_info[i].set_length(lengths[i]);
            hints->add_hint_forced(selected[i], expected_info[i], stats, true);
        }
        hints->on_done();
        for (size_t i = 0; i < 2; ++i) {
            file_info_impl actual;
            if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(expected_info[i], actual) ||
                selected[i]->get_length() != lengths[i])
                throw std::runtime_error("Duration text QA snapshot was not applied");
        }
        TagWriter writer(std::make_shared<file_info_manager>(selected), release);
        writer.match_tracks();
        if (writer.m_match_status != expected || writer.m_track_mappings.get_count() != 2)
            throw std::runtime_error(std::string("Native parsed-duration match mismatch case=") +
                std::to_string(cases) + " expected=" + std::to_string(expected) +
                " actual=" + std::to_string(writer.m_match_status));
        for (size_t i = 0; i < 2; ++i) {
            const auto& mapping = writer.m_track_mappings[i];
            if (mapping.enabled != (expected != MATCH_FAIL) || mapping.file_index != i ||
                (expected != MATCH_FAIL && (mapping.discogs_disc != 0 ||
                 mapping.discogs_track != static_cast<int>(reversed ? 1 - i : i))))
                throw std::runtime_error("Parsed duration lost mapping identity or approvals");
        }
        ++cases;
    };
    const auto ordinary = [](const char* first, const char* second_duration = "3:00") {
        return std::string("[{\"type_\":\"track\",\"position\":\"1\",\"title\":\"First\",\"duration\":\"") + first +
            "\"},{\"type_\":\"track\",\"position\":\"2\",\"title\":\"Second\",\"duration\":\"" + second_duration + "\"}]";
    };
    const auto hidden = [](const char* main, const char* a, const char* b) {
        return std::string("[{\"type_\":\"track\",\"position\":\"1a\",\"title\":\"Main\",\"duration\":\"") + main +
            "\"},{\"type_\":\"track\",\"position\":\"1b\",\"title\":\"Hidden-A\",\"duration\":\"" + a +
            "\"},{\"type_\":\"track\",\"position\":\"1c\",\"title\":\"Hidden-B\",\"duration\":\"" + b +
            "\"},{\"type_\":\"track\",\"position\":\"2\",\"title\":\"Second\",\"duration\":\"3:00\"}]";
    };
    const auto index = [](const char* parent, const char* a, const char* b) {
        return std::string("[{\"type_\":\"index\",\"position\":\"1\",\"title\":\"Index\",\"duration\":\"") + parent +
            "\",\"sub_tracks\":[{\"type_\":\"track\",\"position\":\"1.1\",\"title\":\"Part-A\",\"duration\":\"" + a +
            "\"},{\"type_\":\"track\",\"position\":\"1.2\",\"title\":\"Part-B\",\"duration\":\"" + b +
            "\"}]},{\"type_\":\"track\",\"position\":\"2\",\"title\":\"Second\",\"duration\":\"3:00\"}]";
    };
    const auto heading = [](const char* parent) {
        return std::string("[{\"type_\":\"heading\",\"title\":\"Heading\",\"duration\":\"") + parent +
            "\"},{\"type_\":\"track\",\"position\":\"1.1\",\"title\":\"Part-A\",\"duration\":\"\"}," +
            "{\"type_\":\"track\",\"position\":\"2\",\"title\":\"Second\",\"duration\":\"3:00\"}]";
    };
    try {
        for (const char* valid : {"2:00", "02.00", "0:02:00", " 2 : 00 "}) {
            if (duration_in_seconds(valid) != 120) throw std::runtime_error("Original duration wrapper rejected valid text");
            check(ordinary(valid), MATCH_SUCCESS, 120);
        }
        for (const char* invalid : {"2:00junk", "-2:00", "+2:00", "2:60", "2::00", "120",
                                   "1:02:03:04", "2147483648:00", "35791394:08"}) {
            if (duration_in_seconds(invalid) != -1) throw std::runtime_error("Original duration wrapper accepted malformed text");
            check(ordinary(invalid), MATCH_FAIL, -1);
        }
        check(ordinary("", ""), MATCH_ASSUME, 0);
        check(ordinary("0:00", "0:00"), MATCH_ASSUME, 0);
        check(ordinary("35791394:07"), MATCH_SUCCESS, (std::numeric_limits<int>::max)(), 0,
            (std::numeric_limits<int>::max)());
        check(hidden("2:00", "0:30", "0:15"), MATCH_SUCCESS, 165, 45, 165);
        check(hidden("2:00", "0:30", "0:15"), MATCH_SUCCESS, 165, 45, 180, 165, true);
        check(hidden("2:00", "bad:00", "0:15"), MATCH_FAIL, -1, -1);
        check(hidden("2:00", "35791394:07", "0:01"), MATCH_FAIL, -1, -1);
        check(hidden("35791394:07", "0:01", "0:00"), MATCH_FAIL, -1, 1);
        check(index("2:00", "", ""), MATCH_SUCCESS, 120);
        check(index("bad:00", "", ""), MATCH_FAIL, -1);
        check(index("bad:00", "2:00", ""), MATCH_FAIL, -1);
        check(index("2:00", "bad:00", ""), MATCH_FAIL, -1);
        check(index("2:00", "", "bad:00"), MATCH_FAIL, -1);
        check(heading("2:00"), MATCH_SUCCESS, 120);
        check(heading("bad:00"), MATCH_FAIL, -1);
        check(index("2:00", "", ""), MATCH_SUCCESS, 120);
        check(ordinary("2:00"), MATCH_SUCCESS, 120);
    } catch (...) {
        restore();
        throw;
    }
    restore();
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored) ||
        files[0]->get_length() != original.get_length())
        throw std::runtime_error("Duration text QA did not restore its synthetic source");
    log_msg(PFC_string_formatter() << "DISCOGGER_NATIVE_DURATION_TEXT_QA=PASS cases=" << cases);
}

// Qualify the actual section parser and matcher: repeated captions/positions
// are not identities, and grouping must not drop logical track numbering.
static Release_ptr runner_qa_heading_groups(metadb_handle_list_cref files) {
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        int flags = CONF.cache_offline_cache_flag;
        bool hidden = CONF.parse_hidden_as_regular;
        bool hidden_titles = CONF.parse_hidden_merge_titles;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
            CONF.cache_offline_cache_flag = flags;
            CONF.parse_hidden_as_regular = hidden;
            CONF.parse_hidden_merge_titles = hidden_titles;
        }
    } settings;
    struct json_input {
        json_t* value;
        explicit json_input(const std::string& raw) : value(json_loads(raw.c_str(), 0, nullptr)) {
            if (!value) throw std::runtime_error("Invalid synthetic heading JSON");
        }
        ~json_input() { json_decref(value); }
    };
    struct expected_row { const char* title; int seconds; int disc; int number; };
    file_info_impl original;
    if (files.get_count() != 1 || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Heading QA requires one synthetic source");
    const auto stats = files[0]->get_filestats();
    auto restore = [&] {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(files[0], original, stats, true);
        hints->on_done();
    };
    const auto node = [](const char* type, const std::string& pos, const char* title, const char* duration) {
        return std::string("{\"type_\":\"") + type + "\",\"position\":\"" + pos +
            "\",\"title\":\"" + title + "\",\"duration\":\"" + duration + "\"}";
    };
    const auto head = [&](const char* title, const char* duration) { return node("heading", "", title, duration); };
    const auto track = [&](const std::string& pos, const char* title, const char* duration = "") {
        return node("track", pos, title, duration);
    };
    const auto list = [](std::initializer_list<std::string> nodes) {
        std::string result = "[";
        for (const auto& value : nodes) { if (result.size() > 1) result += ','; result += value; }
        return result + ']';
    };
    const auto index = [&](const char* title, const char* duration) {
        auto result = node("index", "1", title, duration);
        result.pop_back();
        return result + ",\"sub_tracks\":" + list({track("1.1", "Index-A"), track("1.2", "Index-B")}) + '}';
    };
    CONF.match_tracks_using_duration = true;
    CONF.match_tracks_using_number = false;
    CONF.assume_tracks_sorted = true;
    CONF.parse_hidden_as_regular = false;
    CONF.parse_hidden_merge_titles = true;
    size_t cases = 0;
    const auto check = [&](const std::string& raw, bool merge, const std::vector<expected_row>& expected,
                           int status, std::vector<double> lengths = {}, int discs = 1, bool reversed = false) {
        CONF.cache_offline_cache_flag = settings.flags &
            ~(Offline::CacheFlags::MERGE_TRACKS_TO_HEADER | Offline::CacheFlags::MERGE_SUBTRACKS);
        CONF.cache_offline_cache_flag |= Offline::CacheFlags::MERGE_SUBTRACKS;
        if (merge) CONF.cache_offline_cache_flag |= Offline::CacheFlags::MERGE_TRACKS_TO_HEADER;
        json_input input(raw);
        json_input formats(std::string("[{\"name\":\"CD\",\"qty\":\"") + std::to_string(discs) + "\",\"descriptions\":[]}]");
        auto release = std::make_shared<Release>("411003");
        release->title = "Synthetic grouped heading release";
        release->loaded = release->loaded_preview = true;
        parseReleaseFormats(formats.value, release->formats);
        release->discogs_total_discs = discs;
        parseAllReleaseTracks(input.value, true, release->formats, release.get(), release.get(), release.get());
        const auto fail = [&](const std::string& message) {
            throw std::runtime_error(std::string("Heading QA case=") + std::to_string(cases) + " " + message + " json=" + raw);
        };
        if (release->get_total_track_count() != expected.size() || release->discs.get_count() != static_cast<size_t>(discs))
            fail("wrong original track topology tracks=" + std::to_string(release->get_total_track_count()) +
                 " discs=" + std::to_string(release->discs.get_count()));
        std::vector<std::pair<size_t, size_t>> positions;
        size_t row = 0;
        for (size_t d = 0; d < release->discs.get_count(); ++d) {
            for (size_t t = 0; t < release->discs[d]->tracks.get_count(); ++t, ++row) {
                const auto actual = release->discs[d]->tracks[t];
                const auto& want = expected[row];
                int seconds = 99;
                if (!actual->title.equals(want.title) || actual->track_number != static_cast<int>(row + 1) ||
                    release->discs[d]->disc_number != want.disc || actual->disc_track_number != want.number ||
                    actual->try_duration_seconds(seconds) != (want.seconds >= 0) ||
                    (want.seconds >= 0 && seconds != want.seconds)) fail(std::string("lost title, ordinal or duration row=") + std::to_string(row) +
                        " title=" + actual->title.get_ptr() + " ordinal=" + std::to_string(actual->disc_track_number) +
                        " global=" + std::to_string(actual->track_number) + " duration=" + std::to_string(seconds));
                positions.emplace_back(d, t);
            }
        }
        metadb_handle_list selected;
        for (size_t i = 0; i < expected.size(); ++i) {
            if (!i) selected.add_item(files[0]);
            else {
                pfc::string8 path = files[0]->get_path();
                path << ".heading-group-qa-" << i;
                selected.add_item(metadb::get()->handle_create(playable_location_impl(path, 0)));
                if (selected[i] == files[0]) fail("synthetic handle collision");
            }
        }
        if (lengths.empty()) for (const auto& want : expected) lengths.push_back(want.seconds);
        if (lengths.size() != expected.size()) fail("bad synthetic length oracle");
        std::vector<file_info_impl> expected_info(expected.size());
        auto hints = metadb_hint_list_v3::create();
        for (size_t i = 0; i < expected.size(); ++i) {
            expected_info[i] = original;
            for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                expected_info[i].meta_remove_field(field);
            expected_info[i].set_length(lengths[i]);
            hints->add_hint_forced(selected[i], expected_info[i], stats, true);
        }
        hints->on_done();
        for (size_t i = 0; i < expected.size(); ++i) {
            file_info_impl actual;
            if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(expected_info[i], actual) ||
                selected[i]->get_length() != lengths[i]) fail("synthetic hints not applied");
        }
        TagWriter writer(std::make_shared<file_info_manager>(selected), release);
        writer.match_tracks();
        if (writer.m_match_status != status || writer.m_track_mappings.get_count() != expected.size())
            fail("wrong original matcher result");
        for (size_t i = 0; i < expected.size(); ++i) {
            const auto& mapping = writer.m_track_mappings[i];
            const auto target = positions[reversed ? expected.size() - 1 - i : i];
            if (mapping.enabled != (status != MATCH_FAIL) || mapping.file_index != i ||
                (status != MATCH_FAIL && (mapping.discogs_disc != static_cast<int>(target.first) ||
                 mapping.discogs_track != static_cast<int>(target.second)))) fail("wrong approvals or mapping identity");
        }
        ++cases;
        return release;
    };
    Release_ptr rendered_release;
    try {
        const auto simple = list({head("Heading", "2:00"), track("1.1", "Part-A"),
            track("1.2", "Part-B"), track("2", "Second", "3:00")});
        rendered_release = check(simple, true, {{"Part-A + Part-B",120,1,1},{"Second",180,1,2}}, MATCH_SUCCESS);
        check(simple, true, {{"Part-A + Part-B",120,1,1},{"Second",180,1,2}}, MATCH_SUCCESS, {180,120}, 1, true);
        check(simple, false, {{"Part-A",0,1,1},{"Part-B",0,1,2},{"Second",180,1,3}}, MATCH_FAIL, {60,61,180});
        check(simple, true, {{"Part-A + Part-B",120,1,1},{"Second",180,1,2}}, MATCH_FAIL, {150,180});
        check(list({head("Heading", "bad:00"), track("1.1","Part-A"),track("1.2","Part-B"),track("2","Second","3:00")}),
            true, {{"Part-A + Part-B",-1,1,1},{"Second",180,1,2}}, MATCH_FAIL, {120,180});
        const auto groups = [&](const char* a, const char* b, const char* duration) {
            return list({head(a,"2:00"),track("1.1","Part-A"),track("1.2","Part-B"),
                         head(b,duration),track("1.1","Part-C"),track("1.2","Part-D")});
        };
        check(groups("First","Second","3:00"), true, {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",180,1,2}}, MATCH_SUCCESS);
        check(groups("Repeated","Repeated","3:00"), true, {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",180,1,2}}, MATCH_SUCCESS);
        check(groups("Repeated","Repeated","bad:00"), true, {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",-1,1,2}}, MATCH_FAIL, {120,180});
        check(groups("Repeated","Repeated","2:00"), true, {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",120,1,2}}, MATCH_FAIL, {120,120});
        check(list({head("First","2:00"),track("1.1","Part-A"),track("1.2","Part-B"),
                    head("Second","3:00"),track("2.1","Part-C"),track("2.2","Part-D"),track("3","Third","4:00")}),
            true, {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",180,1,2},{"Third",240,1,3}}, MATCH_SUCCESS);
        check(list({head("Repeated","2:00"),track("1-1.1","Part-A"),track("1-1.2","Part-B"),
                    head("Repeated","3:00"),track("2-1.1","Part-C"),track("2-1.2","Part-D")}),
            true, {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",180,2,1}}, MATCH_SUCCESS, {}, 2);
        check(list({index("Repeated","2:00"),index("Repeated","3:00")}), true,
            {{"Index-A + Index-B",120,1,1},{"Index-A + Index-B",180,1,2}}, MATCH_SUCCESS);
        check(list({index("Repeated","2:00"),index("Repeated","bad:00")}), true,
            {{"Index-A + Index-B",120,1,1},{"Index-A + Index-B",-1,1,2}}, MATCH_FAIL, {120,180});
        check(list({index("Repeated","2:00"),index("Repeated","3:00")}), false,
            {{"Index-A + Index-B",120,1,1},{"Index-A + Index-B",180,1,2}}, MATCH_SUCCESS);
        check(list({head("Repeated", ""),track("1a","Hidden-A","1:00"),track("1b","Hidden-B","1:00"),
                    head("Repeated", ""),track("1a","Hidden-C","1:30"),track("1b","Hidden-D","1:30")}), true,
            {{"Hidden-A + Hidden-B",120,1,1},{"Hidden-C + Hidden-D",180,1,2}}, MATCH_SUCCESS);
        check(list({head("Repeated", ""),track("1a","Hidden-A","1:00"),track("1b","Hidden-B","1:00"),
                    head("Repeated", ""),track("1a","Hidden-C","bad:00"),track("1b","Hidden-D","1:30")}), true,
            {{"Hidden-A + Hidden-B",120,1,1},{"Hidden-C + Hidden-D",-1,1,2}}, MATCH_FAIL, {120,180});
        check(list({track("1.1","Disc-one","2:00"),track("2.1","Disc-two","3:00")}), true,
            {{"Disc-one",120,1,1},{"Disc-two",180,2,1}}, MATCH_SUCCESS, {}, 2);
        check(list({head("Disc one", ""),track("1.1","Disc-one","2:00"),
                    head("Disc two", ""),track("2.1","Disc-two","3:00")}), true,
            {{"Disc-one",120,1,1},{"Disc-two",180,2,1}}, MATCH_SUCCESS, {}, 2);
        check(list({head("Outer", ""),index("Repeated","2:00"),index("Repeated","3:00")}), true,
            {{"Index-A + Index-B",120,1,1},{"Index-A + Index-B",180,1,2}}, MATCH_SUCCESS);
        check(groups("\xE6\x97\xA5\xE6\x9C\xAC","\xE6\x97\xA5\xE6\x9C\xAC","3:00"), true,
            {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",180,1,2}}, MATCH_SUCCESS);
        CONF.assume_tracks_sorted = false;
        check(groups("Repeated","Repeated",""), true,
            {{"Part-A + Part-B",120,1,1},{"Part-C + Part-D",0,1,2}}, MATCH_FAIL, {120,180});
        CONF.assume_tracks_sorted = true;
        check(list({head("Missing", ""),track("1.1","Part-A"),track("1.2","Part-B"),
                    head("Missing", ""),track("1.1","Part-C"),track("1.2","Part-D")}), true,
            {{"Part-A + Part-B",0,1,1},{"Part-C + Part-D",0,1,2}}, MATCH_ASSUME, {120,180});
        check(simple, true, {{"Part-A + Part-B",120,1,1},{"Second",180,1,2}}, MATCH_SUCCESS);
    } catch (...) { restore(); throw; }
    restore();
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored) ||
        files[0]->get_length() != original.get_length()) throw std::runtime_error("Heading QA did not restore source metadata");
    log_msg(PFC_string_formatter() << "DISCOGGER_NATIVE_HEADING_GROUP_QA=PASS cases=" << cases);
    return rendered_release;
}

// Exercise complete replacement and rejected refreshes through the original
// JSON parser, track-position parser and matcher, with SDK-only file hints.
static void runner_qa_tracklist_transaction(metadb_handle_list_cref files) {
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        int flags = CONF.cache_offline_cache_flag;
        bool hidden = CONF.parse_hidden_as_regular;
        bool hidden_titles = CONF.parse_hidden_merge_titles;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
            CONF.cache_offline_cache_flag = flags;
            CONF.parse_hidden_as_regular = hidden;
            CONF.parse_hidden_merge_titles = hidden_titles;
        }
    } settings;
    file_info_impl original;
    if (files.get_count() != 1 || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Tracklist transaction QA requires one synthetic source");
    const auto stats = files[0]->get_filestats();
    auto restore = [&] {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(files[0], original, stats, true);
        hints->on_done();
    };
    CONF.match_tracks_using_duration = true;
    CONF.match_tracks_using_number = false;
    CONF.assume_tracks_sorted = true;
    CONF.cache_offline_cache_flag |= Offline::CacheFlags::MERGE_SUBTRACKS | Offline::CacheFlags::MERGE_TRACKS_TO_HEADER;
    CONF.parse_hidden_as_regular = false;
    CONF.parse_hidden_merge_titles = true;
    size_t cases = 0;
    try {
        metadb_handle_list selected = files;
        pfc::string8 path = files[0]->get_path();
        path << ".tracklist-transaction-qa";
        selected.add_item(metadb::get()->handle_create(playable_location_impl(path, 0)));
        if (selected[1] == files[0]) throw std::runtime_error("Tracklist QA synthetic handle collision");
        auto hints = metadb_hint_list_v3::create();
        std::vector<file_info_impl> expected_info(2, original);
        for (size_t i = 0; i < 2; ++i) {
            for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
                expected_info[i].meta_remove_field(field);
            expected_info[i].set_length(i ? 180 : 120);
            hints->add_hint_forced(selected[i], expected_info[i], stats, true);
        }
        hints->on_done();
        for (size_t i = 0; i < 2; ++i) {
            file_info_impl actual;
            if (!selected[i]->get_info(actual) || !file_info::g_is_meta_equal(expected_info[i], actual) ||
                selected[i]->get_length() != expected_info[i].get_length())
                throw std::runtime_error("Tracklist QA synthetic hints not applied");
        }
        auto release = std::make_shared<Release>("411004");
        release->title = "Synthetic transactional tracklist";
        release->loaded = release->loaded_preview = true;
        JSONParser formats(pfc::string8("[{\"name\":\"CD\",\"qty\":\"1\",\"descriptions\":[]}]"));
        parseReleaseFormats(formats.root, release->formats);
        release->discogs_total_discs = 1;
        const std::string group = R"({"type_":"index","position":"1","title":"OldIndex","duration":"2:00","sub_tracks":[{"type_":"track","position":"1.1","title":"Old-A","duration":""},{"type_":"track","position":"1.2","title":"Old-B","duration":""}]})";
        const std::string heading = R"({"type_":"heading","title":"OldHeading","duration":"2:00"})";
        const std::string second = R"({"type_":"track","position":"2","title":"Old-second","duration":"3:00"})";
        const std::string baseline = "[" + heading + "," + group + "," + second + "]";
        const auto parse = [&](const std::string& raw) {
            JSONParser input{pfc::string8(raw.c_str())};
            parseAllReleaseTracks(input.root, true, release->formats, release.get(), release.get(), release.get());
        };
        // Real JSON parser distinguishes inherited album credits from explicit
        // track credits, and erases provenance for composite rows.
        {
            auto credit_release = std::make_shared<Release>("411005");
            credit_release->formats = release->formats;
            credit_release->discogs_total_discs = 1;
            auto inherited_artist = std::make_shared<Artist>("42003");
            auto inherited_credit = std::make_shared<ReleaseArtist>("42003", inherited_artist);
            inherited_credit->name = "Album Artist";
            credit_release->artists.append_single(inherited_credit);
            const auto parse_credit = [&](const char* json) {
                JSONParser input{pfc::string8(json)};
                parseAllReleaseTracks(input.root, true, credit_release->formats,
                    credit_release.get(), credit_release.get(), credit_release.get());
            };
            parse_credit(R"([{"type_":"track","position":"1","title":"Shared Title","duration":"2:00","artists":[{"id":42001,"name":"Alpha"}]},{"type_":"track","position":"2","title":"Shared Title","duration":"3:00"},{"type_":"track","position":"3","title":"Shared Title","duration":"4:00","artists":[{"id":42002,"name":"Beta"}]}])");
            if (credit_release->discs.get_count() != 1 || credit_release->get_total_track_count() != 3)
                throw std::runtime_error("Native track credit parser topology failed");
            const auto& credit_tracks = credit_release->discs[0]->tracks;
            if (!credit_tracks[0]->has_explicit_track_artists ||
                credit_tracks[1]->has_explicit_track_artists ||
                !credit_tracks[2]->has_explicit_track_artists ||
                credit_tracks[1]->artists.get_count() != 1 ||
                credit_tracks[1]->artists[0] != inherited_credit)
                throw std::runtime_error("Native track credit provenance failed");
            const std::unique_ptr<ReleaseTrack> copied(credit_tracks[0]->clone());
            if (!copied->has_explicit_track_artists)
                throw std::runtime_error("Native cloned track lost explicit credit provenance");
            parse_credit(R"([{"type_":"heading","title":"OldHeading","duration":"2:00"},{"type_":"index","position":"1","title":"OldIndex","duration":"2:00","sub_tracks":[{"type_":"track","position":"1.1","title":"Old-A","duration":"","artists":[{"id":42001,"name":"Alpha"}]},{"type_":"track","position":"1.2","title":"Old-B","duration":"","artists":[{"id":42002,"name":"Beta"}]}]},{"type_":"track","position":"2","title":"Old-second","duration":"3:00"}])");
            if (credit_release->discs.get_count() != 1 || credit_release->get_total_track_count() != 2 ||
                credit_release->discs[0]->tracks[0]->has_explicit_track_artists)
                throw std::runtime_error("Native composite track retained single-credit provenance");
        }
        const auto match = [&](bool populated) {
            TagWriter writer(std::make_shared<file_info_manager>(selected), release);
            writer.match_tracks();
            if (writer.m_match_status != (populated ? MATCH_SUCCESS : MATCH_FAIL) ||
                writer.m_track_mappings.get_count() != (populated ? 2u : 0u))
                throw std::runtime_error("Tracklist QA original matcher accepted a partial model");
            for (size_t i = 0; i < writer.m_track_mappings.get_count(); ++i) {
                const auto& mapping = writer.m_track_mappings[i];
                if (!mapping.enabled || mapping.file_index != i || mapping.discogs_disc != 0 ||
                    mapping.discogs_track != static_cast<int>(i))
                    throw std::runtime_error("Tracklist QA original matcher lost target identity");
            }
        };
        const auto baseline_model = [&] {
            if (release->discs.get_count() != 1 || release->get_total_track_count() != 2 ||
                release->indexes.get_count() != 1 || release->discogs_tracklist_count != 3 ||
                release->total_headings != 1 || !release->discs[0]->tracks[0]->title.equals("Old-A + Old-B") ||
                !release->discs[0]->tracks[1]->title.equals("Old-second"))
                throw std::runtime_error("Tracklist QA lost complete index/heading model");
        };
        const auto reject = [&](const std::string& raw, const char* diagnostic, int context = 0) {
            const pfc::array_t<ReleaseDisc_ptr> old_discs = release->discs;
            const pfc::array_t<ReleaseIndexes_ptr> old_indexes = release->indexes;
            const int count = release->discogs_tracklist_count, headings = release->total_headings;
            const bool populated = release->get_total_track_count() != 0;
            JSONParser input{pfc::string8(raw.c_str())};
            bool rejected = false;
            try {
                pfc::array_t<ReleaseFormat_ptr> empty_formats;
                parseAllReleaseTracks(input.root, true, context == 1 ? empty_formats : release->formats,
                    context == 2 ? nullptr : release.get(), release.get(), context == 3 ? nullptr : release.get());
            } catch (const foo_discogs_exception& e) {
                rejected = std::string(e.what()).find(diagnostic) != std::string::npos;
            }
            if (!rejected || release->discs.get_count() != old_discs.get_count() ||
                release->indexes.get_count() != old_indexes.get_count() || release->discogs_tracklist_count != count ||
                release->total_headings != headings || release->discogs_total_discs != 1 ||
                !release->loaded || !release->loaded_preview || !release->title.equals("Synthetic transactional tracklist"))
                throw std::runtime_error(std::string("Tracklist QA rejected refresh changed model: ") + raw);
            for (size_t i = 0; i < old_discs.get_count(); ++i)
                if (release->discs[i] != old_discs[i]) throw std::runtime_error("Rejected refresh replaced disc identity");
            for (size_t i = 0; i < old_indexes.get_count(); ++i)
                if (release->indexes[i] != old_indexes[i] || !release->indexes[i]->title.equals("OldIndex") ||
                    !release->indexes[i]->dc_track_first.equals("1.1") || !release->indexes[i]->dc_track_last.equals("1.2"))
                    throw std::runtime_error("Rejected refresh changed index identity or member range");
            if (populated) baseline_model();
            match(populated);
            ++cases;
        };
        parse(baseline); baseline_model(); match(true); ++cases;
        const std::string overflow = R"({"type_":"track","position":"2-2147483648","title":"Bad-position","duration":"3:00"})";
        reject("[" + heading + "," + group + "," + overflow + "]", "track positions");
        reject("[" + heading + "," + group + ",null]", "Object assertion failed");
        reject(R"([{"type_":"index","title":"NewIndex","sub_tracks":[null]}])", "Object assertion failed");
        reject("{}", "Array assertion failed");
        reject("[" + second + "]", "release formats", 1);
        reject(baseline, "tracklist context", 2);
        reject(baseline, "tracklist context", 3);
        parse(R"([{"type_":"track","position":"1","title":"New-A","duration":"2:00"},{"type_":"track","position":"2","title":"New-B","duration":"3:00"}])");
        if (release->get_total_track_count() != 2 || release->indexes.get_count() || release->total_headings ||
            release->discogs_tracklist_count != 2 || !release->discs[0]->tracks[0]->title.equals("New-A") ||
            !release->discs[0]->tracks[1]->title.equals("New-B"))
            throw std::runtime_error("Completed refresh retained stale index, heading or track metadata");
        match(true); ++cases;
        parse("[]");
        if (release->discs.get_count() || release->indexes.get_count() || release->total_headings || release->discogs_tracklist_count)
            throw std::runtime_error("Completed empty tracklist retained stale model");
        match(false); ++cases;
        reject("[" + group + "," + overflow + "]", "track positions");
        parse("[" + heading + "]");
        if (release->discs.get_count() || release->indexes.get_count() || release->total_headings != 1 || release->discogs_tracklist_count)
            throw std::runtime_error("Completed heading-only tracklist retained stale tracks");
        match(false); ++cases;
        parse(baseline); baseline_model(); match(true); ++cases;
        parse(baseline); baseline_model(); match(true); ++cases;
    } catch (...) { restore(); throw; }
    restore();
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored) ||
        files[0]->get_length() != original.get_length())
        throw std::runtime_error("Tracklist transaction QA did not restore synthetic metadata");
    log_msg(PFC_string_formatter() << "DISCOGGER_NATIVE_TRACKLIST_TRANSACTION_QA=PASS cases=" << cases);
}

// Qualify edition-format replacement through the complete original release
// parser and matcher. All metadata hints belong to the isolated runner file.
static void runner_qa_format_transaction(metadb_handle_list_cref files) {
    struct restore_settings {
        bool duration = CONF.match_tracks_using_duration;
        bool number = CONF.match_tracks_using_number;
        bool assumption = CONF.assume_tracks_sorted;
        ~restore_settings() {
            CONF.match_tracks_using_duration = duration;
            CONF.match_tracks_using_number = number;
            CONF.assume_tracks_sorted = assumption;
        }
    } settings;
    file_info_impl original;
    if (files.get_count() != 1 || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Format QA requires one synthetic source");
    const auto stats = files[0]->get_filestats();
    auto restore = [&] {
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(files[0], original, stats, true);
        hints->on_done();
    };
    CONF.match_tracks_using_duration = true;
    CONF.match_tracks_using_number = true;
    CONF.assume_tracks_sorted = true;
    size_t cases = 0;
    try {
        file_info_impl info = original;
        info.set_length(120);
        for (const char* field : {"TRACKNUMBER", "DISCNUMBER", "TOTALTRACKS", "TOTALDISCS"})
            info.meta_set(field, "1");
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(files[0], info, stats, true);
        hints->on_done();
        file_info_impl actual;
        if (!files[0]->get_info(actual) || !file_info::g_is_meta_equal(info, actual) || files[0]->get_length() != 120)
            throw std::runtime_error("Format QA synthetic hints not applied");
        auto release = std::make_shared<Release>("411005");
        release->loaded = release->loaded_preview = true;
        const std::string cd = R"({"name":"CD","qty":"1","descriptions":["Album"],"text":"Original"})";
        const std::string file = R"({"name":"File","qty":"12","descriptions":["FLAC"],"text":"\u65e5\u672c"})";
        const std::string box = R"({"name":"Box Set","qty":"1","descriptions":["Limited Edition"]})";
        const auto parse = [&](const std::string& formats, bool empty = false, const char* position = "1", bool missing = false, const char* released = "2026", const char* master = nullptr, const char* artist_json = nullptr, const char* extras_json = nullptr) {
            const std::string raw = std::string(R"({"id":411005,"title":"Synthetic format refresh","country":"ZZ","released":"2026","labels":[],"artists":[{"id":811005,"name":"Synthetic format QA"}],"format_quantity":2,)") +
                (missing ? "" : "\"formats\":" + formats + ",") + "\"tracklist\":" + (empty ? "[]" :
                std::string("[{\"type_\":\"track\",\"position\":\"") + position + "\",\"title\":\"Original track\",\"duration\":\"2:00\"}]") + "}";
            JSONParser input{pfc::string8(raw.c_str())};
            if (released) json_object_set_new(input.root, "released", json_string(released));
            else json_object_del(input.root, "released");
            if (master) json_object_set_new(input.root, "master_id", json_string(master));
            else json_object_del(input.root, "master_id");
            if (artist_json) {
                if (!*artist_json) json_object_del(input.root, "artists");
                else {
                    const std::string wrapped = std::string("{\"artists\":") + artist_json + "}";
                    JSONParser payload{pfc::string8(wrapped.c_str())};
                    json_object_set(input.root, "artists", json_object_get(payload.root, "artists"));
                }
            }
            if (extras_json) {
                JSONParser payload{pfc::string8(extras_json)};
                for (const char* field : {"labels", "companies", "series"}) {
                    json_t* value = json_object_get(payload.root, field);
                    if (value) json_object_set(input.root, field, value);
                    else json_object_del(input.root, field);
                }
            }
            parseRelease(release.get(), input.root);
        };
        const auto match = [&](bool populated) {
            TagWriter writer(std::make_shared<file_info_manager>(files), release);
            writer.match_tracks();
            if (writer.m_match_status != (populated ? MATCH_SUCCESS : MATCH_FAIL) ||
                writer.m_track_mappings.get_count() != (populated ? 1u : 0u))
                throw std::runtime_error("Original matcher lost refreshed edition identity");
            if (populated) {
                const auto& mapping = writer.m_track_mappings[0];
                if (!mapping.enabled || mapping.file_index || mapping.discogs_disc || mapping.discogs_track)
                    throw std::runtime_error("Format QA approved a different native track");
            }
        };
        const auto valid = [&](const std::string& formats, size_t count, const char* position = "1", bool empty = false) {
            parse(formats, empty, position);
            if (release->formats.get_count() != count || release->discogs_total_discs != (empty ? 0 : 1) ||
                release->get_total_track_count() != (empty ? 0u : 1u) || release->discs.get_count() != (empty ? 0u : 1u))
                throw std::runtime_error("Original release parser retained stale formats or volume count");
            match(!empty);
            ++cases;
        };
        const auto reject = [&](const std::string& formats, const char* diagnostic, bool missing = false) {
            const pfc::array_t<ReleaseFormat_ptr> previous = release->formats;
            const pfc::array_t<ReleaseDisc_ptr> discs = release->discs;
            const int volume_count = release->discogs_total_discs;
            const int track_count = release->discogs_tracklist_count;
            std::vector<std::string> fields;
            for (const auto& format : previous)
                fields.push_back(std::string(format->get_name().get_cvalue()) + "|" + format->qty.get_ptr() + "|" + format->text.get_ptr());
            bool rejected = false;
            try { parse(formats, false, "1", missing); }
            catch (const foo_discogs_exception& e) { rejected = std::string(e.what()).find(diagnostic) != std::string::npos; }
            if (!rejected || release->formats.get_count() != previous.get_count() ||
                release->discs.get_count() != discs.get_count() || release->discogs_total_discs != volume_count ||
                release->discogs_tracklist_count != track_count)
                throw std::runtime_error("Rejected format list published partial edition metadata");
            for (size_t i = 0; i < previous.get_count(); ++i)
                if (release->formats[i] != previous[i] || fields[i] != std::string(previous[i]->get_name().get_cvalue()) +
                    "|" + previous[i]->qty.get_ptr() + "|" + previous[i]->text.get_ptr())
                    throw std::runtime_error("Rejected format list changed previous format identity or text");
            for (size_t i = 0; i < discs.get_count(); ++i)
                if (release->discs[i] != discs[i]) throw std::runtime_error("Rejected formats replaced existing tracks");
            match(track_count != 0);
            ++cases;
        };
        valid("[" + cd + "]", 1);
        valid("[" + cd + "]", 1); // Actual full-release retry must not double its format/volume list.
        valid("[" + file + "]", 1);
        if (!release->formats[0]->qty.equals("12") || !release->formats[0]->text.equals("\xE6\x97\xA5\xE6\x9C\xAC") ||
            release->formats[0]->descriptions.get_count() != 1 || !release->formats[0]->descriptions[0].equals("FLAC"))
            throw std::runtime_error("Original format fields or UTF-8 were lost");
        valid("[" + box + "," + cd + "]", 2);
        if (!release->formats[0]->is_box() || !release->formats[1]->get_name().get_value().equals("CD"))
            throw std::runtime_error("Original format order was lost");
        for (const char* invalid : {"{}", "null", "42", "\"CD\""}) reject(invalid, "formats must be an array");
        reject("", "formats must be an array", true);
        for (const char* invalid : {"null", "42", "[]", "\"CD\""})
            reject("[" + cd + "," + invalid + "]", "format must be an object");
        reject("[" + cd + "," + file + ",null]", "format must be an object");
        // Original full-release path: malformed quantities must not reach atoi
        // or publish any prefix, including after a valid format entry.
        for (const char* quantity : {"null", "true", "[]", "{}", "0", "-1", "1.0",
             "2147483648", "\"\"", "\"1x\"", "\"1/2\"", "\"-1\"", "\"0\"", "\"99999999999999999999\""})
            reject("[" + cd + ",{\"name\":\"CD\",\"qty\":" + quantity + "}]", "format quantity");
        reject("[{\"name\":\"CD\"}]", "format quantity");
        reject(R"([{"name":"File","qty":"2147483647"},{"name":"File","qty":"1"}])", "quantity sum");
        valid(R"([{"name":"CD","qty":1}])", 1);
        valid(R"([{"name":"CD","qty":" 001 "}])", 1);
        JSONParser maximum(pfc::string8(R"({"name":"File","qty":"2147483647"})"));
        if (!parseReleaseFormat(maximum.root)->qty.equals("2147483647"))
            throw std::runtime_error("Format quantity upper boundary was lost");
        ++cases;
        valid(R"([{"name":"File","qty":"65535"}])", 1);
        valid(R"([{"name":"Box Set","qty":"1"},{"name":"File","qty":"65535"}])", 2);
        reject(R"([{"name":"File","qty":"65536"}])", "16-bit range");
        reject(R"([{"name":"CD","qty":"1"},{"name":"File","qty":"65535"}])", "16-bit range");
        reject(R"([{"name":"Box Set","qty":"1"},{"name":"File","qty":"65536"}])", "16-bit range");
        reject(R"([{"name":"File","qty":"65535"},{"name":"CD","qty":"1"}])", "16-bit range");
        const auto date_case = [&](const char* raw_date, const char* year, const char* month, const char* day) {
            parse("[" + cd + "]", false, "1", false, raw_date);
            if (!release->release_date_raw.equals(raw_date ? raw_date : "") || !release->release_year.equals(year) ||
                !release->release_month.equals(month) || !release->release_day.equals(day))
                throw std::runtime_error("Original release date refresh retained stale components");
            match(true);
            ++cases;
        };
        date_case("2026-01-02", "2026", "01", "02");
        date_case("2027", "2027", "", "");
        if (!release->release_date.equals("2027")) throw std::runtime_error("Year-only date display was lost");
        date_case("2026-01-02", "2026", "01", "02");
        const pfc::string8 previous_date = release->release_date;
        bool date_rejected = false;
        try { parse("[" + cd + "]", false, "1", false, "2028-99-03"); }
        catch (const foo_discogs_exception& e) { date_rejected = std::string(e.what()).find("Error parsing release date") != std::string::npos; }
        if (!date_rejected || !release->release_date_raw.equals("2026-01-02") || !release->release_year.equals("2026") ||
            !release->release_month.equals("01") || !release->release_day.equals("02") || release->release_date != previous_date)
            throw std::runtime_error("Rejected date parsing published partial date attributes");
        match(true); ++cases;
        date_case("2028-00-00", "2028", "", "");
        date_case("2029-01-00", "2029", "01", "");
        date_case("", "", "", "");
        if (release->release_date.get_length()) throw std::runtime_error("Empty date retained display text");
        date_case("2026-01-02", "2026", "01", "02");
        date_case(nullptr, "", "", "");
        if (release->release_date.get_length()) throw std::runtime_error("Missing date retained display text");
        date_case("2026-01-02", "2026", "01", "02");
        const auto master_case = [&](const char* input, const char* expected) {
            parse("[" + cd + "]", false, "1", false, "2026", input);
            if (!release->master_id.equals(expected) || static_cast<bool>(release->master_release) != (*expected != '\0') ||
                (release->master_release && !release->master_release->id.equals(expected)))
                throw std::runtime_error("Original release refresh retained a stale master relationship");
            match(true);
            ++cases;
        };
        master_case("811010", "811010");
        const auto previous_master = release->master_release;
        master_case("000811010", "811010");
        if (release->master_release != previous_master) throw std::runtime_error("Canonical master refresh lost cached identity");
        master_case("811011", "811011");
        if (release->master_release == previous_master) throw std::runtime_error("Different master reused stale identity");
        for (const char* invalid : {"", "0", "-1", "bad", "811010x", "2147483648"}) {
            master_case("811010", "811010");
            master_case(invalid, "");
        }
        master_case("811010", "811010");
        master_case(nullptr, "");
        master_case("811010", "811010");
        release->set_master_release(nullptr);
        if (release->master_release || release->master_id.get_length())
            throw std::runtime_error("Explicit master clear retained its previous ID");
        ++cases;
        master_case("811011", "811011");
        const char* one_artist = R"([{"id":811005,"name":"Original Artist"}])";
        const char* new_artist = R"([{"id":811006,"name":"New Artist"}])";
        const char* two_artists = R"([{"id":811005,"name":"\u65e5\u672c","role":"Producer","join":","},{"id":811006,"name":"New Artist"}])";
        const auto artist_case = [&](const char* input, size_t count, const char* first_id, const char* first_name) {
            parse("[" + cd + "]", false, "1", false, "2026", nullptr, input);
            if (release->artists.get_count() != count || release->has_multiple_artists() != (count > 1) ||
                !release->artists[0]->id.equals(first_id) || !release->artists[0]->name.equals(first_name))
                throw std::runtime_error("Original full-release refresh retained stale artist credits");
            const auto track = release->discs[0]->tracks[0];
            if (track->artists.get_count() != count) throw std::runtime_error("Original track artist fallback retained stale credits");
            for (size_t i = 0; i < count; ++i)
                if (track->artists[i] != release->artists[i]) throw std::runtime_error("Track artist fallback lost current credit identity");
            match(true); ++cases;
        };
        artist_case(one_artist, 1, "811005", "Original Artist");
        artist_case(one_artist, 1, "811005", "Original Artist");
        artist_case(R"([{"id":811005,"name":"Renamed Artist"}])", 1, "811005", "Renamed Artist");
        artist_case(new_artist, 1, "811006", "New Artist");
        artist_case(two_artists, 2, "811005", "\xE6\x97\xA5\xE6\x9C\xAC");
        if (!release->artists[0]->raw_roles.equals("Producer") || !release->artists[0]->join.equals(",") ||
            !release->artists[1]->id.equals("811006")) throw std::runtime_error("Original credit role, join or ordering was lost");
        const auto reject_artists = [&](const char* input, const char* diagnostic) {
            const pfc::array_t<ReleaseArtist_ptr> previous = release->artists;
            const auto disc = release->discs[0];
            bool rejected = false;
            try { parse("[" + cd + "]", false, "1", false, "2026", nullptr, input); }
            catch (const foo_discogs_exception& e) { rejected = std::string(e.what()).find(diagnostic) != std::string::npos; }
            if (!rejected || release->artists.get_count() != previous.get_count() || release->discs[0] != disc)
                throw std::runtime_error("Rejected artist response published partial artist or track data");
            for (size_t i = 0; i < previous.get_count(); ++i)
                if (release->artists[i] != previous[i] || disc->tracks[0]->artists[i] != previous[i])
                    throw std::runtime_error("Rejected artist response replaced previous credit identity");
            if (!release->artists[0]->name.equals("\xE6\x97\xA5\xE6\x9C\xAC") || !release->has_multiple_artists())
                throw std::runtime_error("Rejected artist response changed previous artist metadata");
            match(true); ++cases;
        };
        for (const char* input : {"", "null", "{}", "42", "\"Artist\""}) reject_artists(input, "Array assertion failed");
        reject_artists("[]", "Release has no artists");
        for (const char* member : {"null", "42", "[]", "\"Artist\""}) {
            const std::string partial = std::string(R"([{"id":811005,"name":"Poison"},)") + member + "]";
            reject_artists(partial.c_str(), "Object assertion failed");
        }
        artist_case(new_artist, 1, "811006", "New Artist");
        artist_case(new_artist, 1, "811006", "New Artist");
        const std::string object_one = R"({"id":901001,"name":"\u65e5\u672c","catno":"CAT-1","entity_type_name":"Manufactured By","resource_url":"https://api.discogs.com/series/901001"})";
        const std::string object_two = R"({"id":901002,"name":"Second","catno":"CAT-2"})";
        const std::string replacement = R"({"id":901003,"name":"Replacement","catno":"CAT-3"})";
        const auto qualify_objects = [&](const char* field, auto& values, auto check_fields) {
            const auto update = [&](const std::string& list, size_t count) {
                const std::string extras = list.empty() ? "{}" : std::string("{\"") + field + "\":" + list + "}";
                parse("[" + cd + "]", false, "1", false, "2026", nullptr, nullptr, extras.c_str());
                if (values.get_count() != count) throw std::runtime_error(std::string("Original object-list refresh retained stale rows: ") + field);
                if (count && !values[0]) throw std::runtime_error("Missing original object-list row");
                match(true); ++cases;
            };
            const auto first_fields = [&] {
                if (!values[0]->id.equals("901001") || !values[0]->name.equals("\xE6\x97\xA5\xE6\x9C\xAC"))
                    throw std::runtime_error("Original object-list ID or UTF-8 name lost");
                check_fields();
            };
            update("[" + object_one + "]", 1); first_fields();
            update("[" + object_one + "]", 1); first_fields();
            update("[" + object_one + "," + object_two + "]", 2); first_fields();
            if (!values[1]->id.equals("901002")) throw std::runtime_error("Original object-list order lost");
            update("[" + replacement + "]", 1);
            if (!values[0]->id.equals("901003") || !values[0]->name.equals("Replacement")) throw std::runtime_error("Original object-list replacement lost");
            update("[" + object_one + "," + object_two + "]", 2);
            const auto reject = [&](const std::string& list, const char* diagnostic) {
                const auto previous = values;
                const std::string extras = std::string("{\"") + field + "\":" + list + "}";
                bool rejected = false;
                try { parse("[" + cd + "]", false, "1", false, "2026", nullptr, nullptr, extras.c_str()); }
                catch (const foo_discogs_exception& e) { rejected = std::string(e.what()).find(diagnostic) != std::string::npos; }
                if (!rejected || values.get_count() != previous.get_count()) throw std::runtime_error("Rejected object list published partial rows");
                for (size_t i = 0; i < previous.get_count(); ++i)
                    if (values[i] != previous[i]) throw std::runtime_error("Rejected object list changed previous row identity");
                first_fields(); match(true); ++cases;
            };
            for (const char* bad : {"{}", "42", "true", "\"bad\""}) reject(bad, "Array assertion failed");
            for (const char* bad : {"null", "42", "[]", "\"bad\""}) reject("[" + object_one + "," + bad + "]", "Object assertion failed");
            update("[]", 0);
            update("[" + object_one + "," + object_two + "]", 2);
            update("null", 0);
            update("[" + object_one + "," + object_two + "]", 2);
            update("", 0);
            update("[" + object_one + "]", 1); first_fields();
            update("[" + object_one + "]", 1); first_fields();
        };
        qualify_objects("labels", release->labels, [&] {
            if (!release->labels[0]->catalog.equals("CAT-1")) throw std::runtime_error("Original label catalog lost");
        });
        qualify_objects("companies", release->companies, [&] {
            if (!release->companies[0]->catalog.equals("CAT-1") || !release->companies[0]->entity_type_name.equals("Manufactured By"))
                throw std::runtime_error("Original company metadata lost");
        });
        qualify_objects("series", release->series, [&] {
            if (!release->series[0]->number.equals("CAT-1") || !release->series[0]->api_url.equals("https://api.discogs.com/series/901001"))
                throw std::runtime_error("Original series metadata lost");
        });
        valid("[]", 0, "1", true);
        reject("[" + cd + ",null]", "format must be an object");
        valid("[" + cd + "]", 1);
        valid("[" + cd + "]", 1);
        // The public single-format parser has the same object contract.
        JSONParser invalid_single(pfc::string8("[null]"));
        bool rejected = false;
        try { parseReleaseFormat(json_array_get(invalid_single.root, 0)); }
        catch (const foo_discogs_exception& e) { rejected = std::string(e.what()).find("format must be an object") != std::string::npos; }
        if (!rejected) throw std::runtime_error("Single-format parser accepted null metadata");
        ++cases;
    } catch (...) { restore(); throw; }
    restore();
    file_info_impl restored;
    if (!files[0]->get_info(restored) || !file_info::g_is_meta_equal(original, restored) ||
        files[0]->get_length() != original.get_length())
        throw std::runtime_error("Format QA did not restore synthetic metadata");
    log_msg(PFC_string_formatter() << "DISCOGGER_NATIVE_FORMAT_TRANSACTION_QA=PASS cases=" << cases);
}

void CTrackMatchingDialog::test_selection_recovery(HWND owner, metadb_handle_list_cref files) {
    if (g_discogs->track_matching_dialog || files.get_count() != 1)
        throw std::runtime_error("Expected one synthetic file and no active matching dialog");
    runner_qa_numbered_track_matching(files);
    runner_qa_partial_disc_matching(files);
    runner_qa_release_totals_matching(files);
    runner_qa_duration_domain_matching(files);
    runner_qa_duration_text_matching(files);
    runner_qa_tracklist_transaction(files);
    runner_qa_format_transaction(files);
    const auto grouped_heading_release = runner_qa_heading_groups(files);
    {
        struct restore_format {
            pfc::string8 value = CONF.release_discogs_format_string.get_ptr();
            ~restore_format() { CONF.release_discogs_format_string = value; }
        } format;
        CONF.release_discogs_format_string = "%TRACK_TITLE%";
        file_info_impl original_info;
        if (!files[0]->get_info(original_info)) throw std::runtime_error("Missing grouped UI source metadata");
        pfc::string8 path = files[0]->get_path();
        path << ".heading-group-ui-qa";
        const auto second = metadb::get()->handle_create(playable_location_impl(path, 0));
        if (second == files[0]) throw std::runtime_error("Grouped UI synthetic handle collision");
        file_info_impl second_info = original_info;
        second_info.set_length(120);
        auto hints = metadb_hint_list_v3::create();
        hints->add_hint_forced(second, second_info, files[0]->get_filestats(), true);
        hints->on_done();
        metadb_handle_list selected = files;
        selected.add_item(second);
        auto manager = std::make_shared<file_info_manager>(selected);
        for (size_t i = 0; i < selected.get_count(); ++i)
            if (!selected[i]->get_info(manager->get_item(i)))
                throw std::runtime_error("Missing grouped UI synthetic metadata");
        auto writer = std::make_shared<TagWriter>(manager, grouped_heading_release);
        track_mapping manual;
        manual.enabled = true;
        manual.discogs_track = 1;
        writer->m_track_mappings.append_single(manual);
        track_mapping remaining;
        remaining.enabled = true;
        remaining.discogs_disc = 0;
        remaining.discogs_track = 0;
        remaining.file_index = 1;
        writer->m_track_mappings.append_single(remaining);
        CTrackMatchingDialog grouped(owner, writer);
        grouped.m_test_selection_only = true;
        if (!grouped.Create(owner)) throw std::runtime_error("Grouped heading dialog creation failed");
        try {
            // A failed refresh of this same model must not change actual rows
            // or the two already-approved, manually reversed mappings.
            JSONParser malformed(pfc::string8(R"([{"type_":"track","position":"1","title":"Poison","duration":"4:00"},{"type_":"track","position":"2-2147483648","title":"Bad","duration":"3:00"}])"));
            bool rejected = false;
            try {
                parseAllReleaseTracks(malformed.root, true, grouped_heading_release->formats,
                    grouped_heading_release.get(), grouped_heading_release.get(), grouped_heading_release.get());
            } catch (const foo_discogs_exception& e) {
                rejected = std::string(e.what()).find("track positions") != std::string::npos;
            }
            if (!rejected) throw std::runtime_error("Original matching dialog accepted partial refresh");
            for (int repeat = 0; repeat < 2; ++repeat) {
                grouped.m_coord.Show();
                pfc::string8 first, merged, duration;
                grouped.m_idc_list.GetSubItemText(0, 0, first);
                grouped.m_idc_list.GetSubItemText(1, 0, merged);
                grouped.m_idc_list.GetSubItemText(1, 1, duration);
                if (grouped.m_idc_list.GetItemCount() != 2 || grouped.m_ifile_list.GetItemCount() != 2 ||
                    !first.equals("Second") || !merged.equals("Part-A + Part-B") || !duration.equals("2:00") ||
                    writer->m_track_mappings[0] != manual || writer->m_track_mappings[1] != remaining)
                    throw std::runtime_error(std::string("Original heading controls lost grouped text, duration or manual mapping: first=[") +
                        first.get_ptr() + "] merged=[" + merged.get_ptr() + "] duration=[" + duration.get_ptr() +
                        "] rows=" + std::to_string(grouped.m_idc_list.GetItemCount()) +
                        " files=" + std::to_string(grouped.m_ifile_list.GetItemCount()));
            }
            log_msg("DISCOGGER_NATIVE_HEADING_GROUP_RENDER_QA=PASS");
            log_msg("DISCOGGER_NATIVE_TRACKLIST_TRANSACTION_RENDER_QA=PASS");
        } catch (...) { grouped.DestroyWindow(); throw; }
        grouped.DestroyWindow();
    }
    // The original OnInitDialog populates rows before InitUiList. A redraw
    // request without a bound control must be harmless for both presenters.
    {
        discogs_track_libui_presenter unbound_tracks;
        file_track_libui_presenter unbound_files;
        unbound_tracks.ListInvalidate();
        unbound_files.ListInvalidate();
    }
    // Discogs-only tags must remain usable when both conventional artist
    // fields are absent. Check priority and recovery through the real helper.
    auto check_artist = [&](const char* key, const char* expected) {
        file_info_impl info;
        info.meta_set(key, expected);
        if (!file_info_get_artist_name(info, files[0]).equals(expected))
            throw std::runtime_error("Native artist tag fallback or UTF-8 value lost");
    };
    check_artist("DISCOGS_ARTISTS", "Discogs collaboration");
    check_artist("DISCOGS_ALBUM_ARTISTS", "Discogs album collaboration");
    check_artist("Album Artist", "Album collaborator");
    check_artist("Artist", "Primary collaborator");
    {
        file_info_impl info;
        info.meta_set("Artist", "Primary collaborator");
        info.meta_set("Album Artist", "Album collaborator");
        info.meta_set("DISCOGS_ARTISTS", "Discogs collaboration");
        if (!file_info_get_artist_name(info, files[0]).equals("Primary collaborator"))
            throw std::runtime_error("Native artist precedence changed");
    }
    if (!discogs_artwork_presenter::runner_qa_visible_artwork())
        throw std::runtime_error("Native reordered/cropped artwork identity failed.");
    auto release = std::make_shared<Release>("410997");
    release->title = "Synthetic matching release";
    release->loaded = true;
    release->loaded_preview = true;
    auto disc = std::make_shared<ReleaseDisc>();
    disc->disc_number = 1;
    for (const char* title : {"First synthetic track", "Second synthetic track"}) {
        auto track = std::make_shared<ReleaseTrack>();
        track->title = title;
        disc->tracks.append_single(track);
    }
    release->discs.append_single(disc);
    auto second_disc = std::make_shared<ReleaseDisc>();
    second_disc->disc_number = 2;
    auto second_disc_track = std::make_shared<ReleaseTrack>();
    second_disc_track->title = "Second disc synthetic remix";
    second_disc->tracks.append_single(second_disc_track);
    release->discs.append_single(second_disc);
    auto manager = std::make_shared<file_info_manager>(files);
    files[0]->get_info(manager->get_item(0));
    auto writer = std::make_shared<TagWriter>(manager, release);
    // The physical file is manually matched to the second release track.
    track_mapping manual;
    manual.enabled = true;
    manual.discogs_track = 1;
    writer->m_track_mappings.append_single(manual);
    track_mapping middle;
    middle.enabled = false;
    middle.discogs_disc = 0;
    middle.discogs_track = 1;
    middle.file_index = -1;
    writer->m_track_mappings.append_single(middle);
    // Unresolved mapping for the third release track must use the resolved
    // second-disc coordinates in the actual native presenter row.
    track_mapping fallback;
    fallback.enabled = false;
    fallback.discogs_disc = -1;
    fallback.discogs_track = -1;
    fallback.file_index = -1;
    writer->m_track_mappings.append_single(fallback);
    CTrackMatchingDialog dialog(owner, writer);
    dialog.m_test_selection_only = true;
    if (!dialog.Create(owner)) throw std::runtime_error("Matching dialog creation failed");
    try {
        auto& rows = dialog.m_coord;
        const HWND label = dialog.GetDlgItem(IDC_STATIC_MATCH_TRACKING_REL_NAME);
        auto check = [&](bool populated) {
            if (!label || dialog.m_ifile_list.GetItemCount() != (populated ? 1u : 0u) ||
                dialog.m_idc_list.GetItemCount() != 3)
                throw std::runtime_error("Native matching row counts did not follow selection");
            track_it track;
            if (rows.GetDiscogsTrackUiAtLvPos(0, track) != 0 ||
                track->second.disc != 0 || track->second.track != 1 ||
                writer->m_track_mappings[0] != manual)
                throw std::runtime_error("Manual Discogs track identity changed");
            track_it remix;
            if (rows.GetDiscogsTrackUiAtLvPos(2, remix) != 2 ||
                remix->second.disc != 1 || remix->second.track != 0 ||
                writer->m_track_mappings[2].discogs_disc != -1 ||
                writer->m_track_mappings[2].discogs_track != -1)
                throw std::runtime_error("Second-disc fallback row lost resolved remix identity");
        };
        check(true);
        // Exercise the real mapping builder against the real presenter rows.
        // Temporarily substitute the opposite variant without changing row
        // counts. Restore the exact variant before any further GUI operation.
        {
            track_mappings_list_type rebuilt;
            const auto verify_complete = [&] {
                if (!dialog.generate_track_mappings(rebuilt) || rebuilt.get_count() != 3 ||
                    !rebuilt[0].enabled || rebuilt[0].file_index != 0 ||
                    rebuilt[0].discogs_disc != 0 || rebuilt[0].discogs_track != 1 ||
                    rebuilt[1].enabled || rebuilt[2].enabled ||
                    rebuilt[1].file_index != pfc_infinite ||
                    rebuilt[2].file_index != pfc_infinite)
                    throw std::runtime_error("Native mapping rebuild lost manual or deliberately unmatched rows");
            };
            verify_complete();
            const auto reject_variant = [&](var_it_t destination, var_it_t replacement) {
                const V saved = *destination;
                *destination = *replacement;
                bool accepted = false;
                try {
                    accepted = dialog.generate_track_mappings(rebuilt);
                } catch (...) {
                    *destination = saved;
                    throw;
                }
                *destination = saved;
                if (accepted || rebuilt.get_count() != 0)
                    throw std::runtime_error("Native mapping rebuild published stale or partial rows");
                verify_complete();
            };
            var_it_t local;
            if (rows.Get_V_LvRow(lsmode::tracks_ui, false, 0, local) == pfc_infinite)
                throw std::runtime_error("Native mapping fixture lost its local row");
            for (size_t row = 0; row < 3; ++row) {
                var_it_t remote;
                if (rows.Get_V_LvRow(lsmode::tracks_ui, true, row, remote) == pfc_infinite)
                    throw std::runtime_error("Native mapping fixture lost a Discogs row");
                reject_variant(remote, local);
            }
            var_it_t remote;
            if (rows.Get_V_LvRow(lsmode::tracks_ui, true, 0, remote) == pfc_infinite)
                throw std::runtime_error("Native mapping fixture lost its first Discogs row");
            reject_variant(local, remote);
            log_msg("DISCOGGER_NATIVE_MAPPING_ROW_TRANSACTION_QA=PASS");
        }
        // Use the original visible row coordinates rather than the stored
        // ordinal; this fixture deliberately maps row zero to track two.
        {
            const std::string review(dialog.review_pair_message(0).c_str());
            if (!::IsWindow(dialog.GetDlgItem(IDC_BTN_MATCH_REVIEW)) ||
                review.find("No recorded automatic evidence for this pair") == std::string::npos ||
                review.find("Second synthetic track") == std::string::npos ||
                !dialog.review_pair_message(1).equals("Select one row with both a Discogs track and a local file."))
                throw std::runtime_error("Native visible match review lost manual or unavailable pair identity");
            const auto overview = std::string(dialog.review_all_message(false).c_str());
            if (overview.find("Paired visible rows: 1") == std::string::npos ||
                overview.find("No local file: 2") == std::string::npos ||
                overview.find("Disc 1, track 2") == std::string::npos ||
                overview.find("No recorded automatic evidence") == std::string::npos ||
                writer->m_track_mappings[0] != manual)
                throw std::runtime_error("Native whole-list matching overview lost visible pair or mutated mapping");
            // Instantiate the exact production dialog class with real HWNDs.
            const pfc::string8 snapshot = dialog.review_pair_message(0);
            for (int attempt = 0; attempt < 2; ++attempt) {
                CMatchReviewDialog modal(snapshot);
                modal.qa_cancel_on_open = true;
                if (modal.DoModal(dialog.m_hWnd) != IDCANCEL ||
                    !dialog.review_pair_message(0).equals(snapshot) ||
                    writer->m_track_mappings[0] != manual)
                    throw std::runtime_error("R92 review cancellation changed the manual pair");
            }
            pfc::string8 unicode_review(snapshot);
            unicode_review << "\r\nBj\xc3\xb6rk / \xe6\x9d\xb1\xe4\xba\xac";
            CMatchReviewDialog view(unicode_review);
            if (!view.Create(dialog.m_hWnd))
                throw std::runtime_error("Native match review dialog creation failed");
            try {
                const HWND edit = view.GetDlgItem(IDC_EDIT_MATCH_REVIEW);
                const LONG_PTR style = ::GetWindowLongPtrW(edit, GWL_STYLE);
                pfc::string8 rendered;
                uGetDlgItemText(view.m_hWnd, IDC_EDIT_MATCH_REVIEW, rendered);
                if (!::IsWindow(edit) || !::IsWindow(view.GetDlgItem(IDOK)) ||
                    (style & (ES_READONLY | ES_MULTILINE | WS_VSCROLL | WS_TABSTOP)) !=
                        (ES_READONLY | ES_MULTILINE | WS_VSCROLL | WS_TABSTOP) ||
                    !rendered.equals(unicode_review.c_str()))
                    throw std::runtime_error("Native match review snapshot or read-only control mismatch");
                const HWND copy_all = view.GetDlgItem(IDC_BTN_REVIEW_COPY_ALL);
                RECT prior{}, expanded{}, copy_box{}, close_box{};
                if (!::IsWindow(copy_all) || !::GetWindowRect(edit, &prior) ||
                    !::GetWindowRect(view.m_hWnd, &expanded))
                    throw std::runtime_error("R94 review controls unavailable");
                ::SetWindowPos(view.m_hWnd, nullptr, 0, 0, expanded.right - expanded.left + 100,
                    expanded.bottom - expanded.top + 60, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                if (!::GetWindowRect(edit, &expanded) || !::GetWindowRect(copy_all, &copy_box) ||
                    !::GetWindowRect(view.GetDlgItem(IDOK), &close_box) ||
                    expanded.right - expanded.left <= prior.right - prior.left ||
                    expanded.bottom - expanded.top <= prior.bottom - prior.top ||
                    copy_box.left >= copy_box.right || copy_box.right >= close_box.left ||
                    copy_box.top < expanded.bottom)
                    throw std::runtime_error("R94 review resize layout failed");
                ::SendMessageW(edit, EM_SETSEL, 1, 4);
                // Simulate another desktop application holding the clipboard.
                std::promise<bool> locked;
                std::promise<void> release_lock;
                auto unlocked = release_lock.get_future();
                std::thread holder([&] {
                    const bool acquired = ::OpenClipboard(nullptr) != FALSE;
                    locked.set_value(acquired);
                    if (acquired) {
                        unlocked.wait_for(std::chrono::seconds(3));
                        ::CloseClipboard();
                    }
                });
                const bool acquired = locked.get_future().get();
                ::SendMessageW(view.m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_BTN_REVIEW_COPY_ALL, BN_CLICKED),
                    reinterpret_cast<LPARAM>(copy_all));
                release_lock.set_value();
                holder.join();
                pfc::string8 feedback;
                uGetDlgItemText(view.m_hWnd, IDC_STATIC_REVIEW_FOOTER, feedback);
                if (!acquired || feedback.find_first("Copy failed") != 0)
                    throw std::runtime_error("Busy clipboard not reported");
                ::SendMessageW(view.m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_BTN_REVIEW_COPY_ALL, BN_CLICKED),
                    reinterpret_cast<LPARAM>(copy_all));
                DWORD begin_sel = 0, end_sel = 0;
                ::SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&begin_sel),
                    reinterpret_cast<LPARAM>(&end_sel));
                const pfc::stringcvt::string_wide_from_utf8 expected_text(unicode_review.c_str());
                if (begin_sel != 1 || end_sel != 4 || !::OpenClipboard(view.m_hWnd))
                    throw std::runtime_error("R94 copy lost selection or clipboard access");
                const HANDLE text_data = ::GetClipboardData(CF_UNICODETEXT);
                const auto* copied_text = text_data ? static_cast<const wchar_t*>(::GlobalLock(text_data)) : nullptr;
                const bool equal_text = copied_text && wcscmp(copied_text, expected_text) == 0;
                if (copied_text) ::GlobalUnlock(text_data);
                ::CloseClipboard();
                if (!equal_text) throw std::runtime_error("R94 review copy did not preserve the full snapshot");
                const HWND select_all = view.GetDlgItem(IDC_BTN_REVIEW_SELECT_ALL);
                if (!::IsWindow(select_all))
                    throw std::runtime_error("Native match review select-all control missing");
                ::SendMessageW(view.m_hWnd, WM_COMMAND,
                    MAKEWPARAM(IDC_BTN_REVIEW_SELECT_ALL, BN_CLICKED),
                    reinterpret_cast<LPARAM>(select_all));
                DWORD first = 0, last = 0;
                ::SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&first),
                    reinterpret_cast<LPARAM>(&last));
                const int length = ::GetWindowTextLengthW(edit);
                if (length <= 0 || first != 0 || last != static_cast<DWORD>(length))
                    throw std::runtime_error("Native match review select-all command failed");
                uGetDlgItemText(view.m_hWnd, IDC_EDIT_MATCH_REVIEW, rendered);
                if (!rendered.equals(unicode_review.c_str()))
                    throw std::runtime_error("Native match review selection changed snapshot");
            } catch (...) { view.DestroyWindow(); throw; }
            view.DestroyWindow();
        }
        // Exercise the real status HWND, not a duplicate caption renderer.
        {
            using discogger_match_policy::review_reason;
            const auto prior_status = writer->m_match_status;
            const auto prior_reason = writer->m_match_review_reason;
            writer->m_match_status = MATCH_FAIL;
            const auto verify_reason = [&](review_reason reason, const char* expected) {
                writer->m_match_review_reason = reason;
                dialog.match_message_update();
                pfc::string8 caption;
                uGetDlgItemText(dialog.m_hWnd, IDC_STATIC_MATCH_TRACKS_MSG, caption);
                if (std::string(caption.c_str()).find(expected) == std::string::npos)
                    throw std::runtime_error("Native matching status reason not rendered");
            };
            verify_reason(review_reason::numbering, "CHECK NUMBERS");
            verify_reason(review_reason::duration, "CHECK LENGTHS");
            verify_reason(review_reason::insufficient, "NO EVIDENCE");
            verify_reason(review_reason::version, "MIX CONFLICT");
            verify_reason(review_reason::release_id, "CHECK RELEASE ID");
            verify_reason(review_reason::edition, "CHECK EDITION");
            verify_reason(review_reason::title, "CHECK TITLES");
            // Manual override must hide stale automatic veto reasons.
            dialog.match_message_update(match_manual);
            pfc::string8 caption;
            uGetDlgItemText(dialog.m_hWnd, IDC_STATIC_MATCH_TRACKS_MSG, caption);
            if (!caption.equals(match_manual))
                throw std::runtime_error("Native manual status retained automatic conflict");
            writer->m_match_status = MATCH_SUCCESS;
            dialog.match_message_update();
            uGetDlgItemText(dialog.m_hWnd, IDC_STATIC_MATCH_TRACKS_MSG, caption);
            if (std::string(caption.c_str()).find("CHECK RELEASE ID") != std::string::npos ||
                std::string(caption.c_str()).find("CHECK EDITION") != std::string::npos)
                throw std::runtime_error("Native successful status retained automatic conflict");
            writer->m_match_status = prior_status;
            writer->m_match_review_reason = prior_reason;
            dialog.match_message_update();
            log_msg("DISCOGGER_NATIVE_MATCH_REVIEW_REASON_QA=PASS");
        }
        // Inspect the actual HMENU built by the production keyboard/context
        // handler without entering its modal popup loop or executing commands.
        {
            const auto saved_artists = release->artists;
            const auto saved_master = release->master_id;
            const auto saved_items = manager->items;
            auto restore_menu_source = [&] {
                dialog.m_test_context_menu_inspect = {};
                release->artists = saved_artists;
                release->master_id = saved_master;
                manager->items = saved_items;
            };
            auto menu_check = [&](bool empty, bool master, bool primary, size_t children) {
                size_t inspected = 0;
                dialog.m_test_context_menu_inspect = [&](HMENU menu) {
                    ++inspected;
                    const auto enabled = [&](UINT id) {
                        const UINT flags = GetMenuState(menu, id, MF_BYCOMMAND);
                        if (flags == static_cast<UINT>(-1))
                            throw std::runtime_error("Native matching menu command missing");
                        return !(flags & (MF_DISABLED | MF_GRAYED));
                    };
                    wchar_t caption[256] = {};
                    if (!GetMenuStringW(menu, ID_URL_LC_INFO, caption, 256, MF_BYCOMMAND) ||
                        enabled(ID_URL_LC_INFO) ||
                        (empty && std::wstring(caption) != L"Files Release Id: no files") ||
                        !enabled(ID_URL_RELEASE) ||
                        enabled(ID_URL_MASTER_RELEASE) != master ||
                        enabled(ID_URL_ARTIST) != primary)
                        throw std::runtime_error("Native matching menu identity or enabled state wrong");
                    MENUITEMINFO item = {};
                    item.cbSize = sizeof(item);
                    item.fMask = MIIM_SUBMENU;
                    if (children) {
                        if (!GetMenuItemInfo(menu, ID_URL_ARTISTS_HEADER, FALSE, &item) ||
                            !item.hSubMenu || GetMenuItemCount(item.hSubMenu) != static_cast<int>(children) ||
                            GetMenuItemID(item.hSubMenu, 0) != ID_URL_ARTISTS ||
                            GetMenuItemID(item.hSubMenu, static_cast<int>(children - 1)) >= ID_URL_MB_REL)
                            throw std::runtime_error("Native matching artist submenu ID partition wrong");
                    } else if (GetMenuItemInfo(menu, ID_URL_ARTISTS_HEADER, FALSE, &item)) {
                        throw std::runtime_error("Native matching menu offered unexpected artists");
                    }
                };
                BOOL handled = FALSE;
                dialog.OnContextMenu(WM_CONTEXTMENU, reinterpret_cast<WPARAM>(dialog.m_hWnd), -1, handled);
                dialog.m_test_context_menu_inspect = {};
                if (!handled || inspected != 1)
                    throw std::runtime_error("Native keyboard matching menu was not built");
            };
            try {
                release->artists.force_reset();
                release->master_id = "0";
                manager->items.remove_all();
                menu_check(true, false, false, 0);
                manager->items = saved_items;
                release->master_id = "000123";
                auto artist = std::make_shared<Artist>("000456");
                artist->name = "Synthetic artist";
                auto credit = std::make_shared<ReleaseArtist>("456", artist);
                release->artists.append_single(credit);
                release->artists.append_single(credit); // deduplicated
                menu_check(false, true, true, 0);
                release->artists.force_reset();
                Artist_ptr absent;
                release->artists.append_single(std::make_shared<ReleaseArtist>("0", absent));
                release->artists.append_single(credit);
                menu_check(false, true, false, 1);
                for (size_t i = 0; i < matching_artist_menu_limit + 5; ++i) {
                    const auto id = std::to_string(10000 + i);
                    auto extra = std::make_shared<Artist>(id.c_str());
                    extra->name = "Synthetic compilation artist";
                    release->artists.append_single(std::make_shared<ReleaseArtist>(id.c_str(), extra));
                }
                menu_check(false, true, false, matching_artist_menu_limit);
            } catch (...) {
                restore_menu_source();
                throw;
            }
            restore_menu_source();
            log_msg("DISCOGGER_NATIVE_MATCH_CONTEXT_MENU_QA=PASS");
        }
        // A changed active manual mapping must refresh the original presenter
        // even when the physical file selection is unchanged.
        writer->m_track_mappings[0].discogs_disc = 0;
        writer->m_track_mappings[0].discogs_track = 0;
        rows.Show();
        track_it updated_manual;
        if (rows.GetDiscogsTrackUiAtLvPos(0, updated_manual) != 0 ||
            updated_manual->second.disc != 0 || updated_manual->second.track != 0)
            throw std::runtime_error("Same-selection manual mapping retained stale preview");
        writer->m_track_mappings[0] = manual;
        rows.Show();
        check(true);
        const pfc::string8 caption = uGetWindowText(label);
        file_it row;
        if (caption.is_empty() || rows.GetFileTrackUiAtLvPos(0,row) != 0)
            throw std::runtime_error("Initial release caption or file row missing");
        const auto original = *row;
        // Read the actual owner-data control text, not just cached presenter
        // fields. Keep the same physical handle and explicit manual mapping.
        {
            struct format_restore {
                pfc::string8 track = CONF.release_discogs_format_string.get_ptr();
                pfc::string8 file = CONF.release_file_format_string.get_ptr();
                pfc::string8 caption = CONF.release_status_bar_info_format_string.get_ptr();
                ~format_restore() {
                    CONF.release_discogs_format_string = track;
                    CONF.release_file_format_string = file;
                    CONF.release_status_bar_info_format_string = caption;
                }
            } formats;
            const pfc::string8 saved_year = release->release_year;
            const pfc::string8 saved_country = release->country;
            const file_info_impl saved_info = manager->get_item(0);
            auto displayed = [&](bool local, size_t position) {
                pfc::string8 text;
                if (local) dialog.m_ifile_list.GetSubItemText(position, 0, text);
                else dialog.m_idc_list.GetSubItemText(position, 0, text);
                return text;
            };
            auto contains = [&](const pfc::string8& text, const char* expected) {
                if (std::string(text.get_ptr()).find(expected) == std::string::npos)
                    throw std::runtime_error(std::string("Native matching control retained stale rendered metadata/format: expected [") +
                        expected + "] in [" + text.get_ptr() + "]");
            };
            CONF.release_discogs_format_string = "%TRACK_TITLE%|%RELEASE_YEAR%|%RELEASE_COUNTRY%";
            // Local rows retain the original filename extraction semantics:
            // a pipe is a Windows path separator, not a visible text marker.
            CONF.release_file_format_string = "Local - %TITLE%";
            CONF.release_status_bar_info_format_string = "%RELEASE_TITLE%|%RELEASE_YEAR%|%RELEASE_COUNTRY%";
            release->release_year = "2026";
            release->country = "QA-Initial";
            manager->get_item(0).meta_set("TITLE", "Synthetic local metadata");
            rows.Show();
            check(true);
            contains(displayed(false, 0), "Second synthetic track|2026|QA-Initial");
            contains(displayed(true, 0), "Local - Synthetic local metadata");
            contains(uGetWindowText(label), "2026|QA-Initial");
            release->release_year = "2031";
            rows.Show();
            check(true);
            contains(displayed(false, 0), "2031|QA-Initial");
            contains(uGetWindowText(label), "2031|QA-Initial");
            release->country = "QA-\xE6\x97\xA5\xE6\x9C\xAC";
            rows.Show();
            check(true);
            contains(displayed(false, 0), release->country.get_ptr());
            contains(uGetWindowText(label), release->country.get_ptr());

            CONF.release_discogs_format_string = "Format-B|%TRACK_TITLE%|%RELEASE_YEAR%|%RELEASE_COUNTRY%";
            rows.Show();
            contains(displayed(false, 0), "Format-B|Second synthetic track|2031|");
            CONF.release_status_bar_info_format_string = "Caption-B|%RELEASE_TITLE%|%RELEASE_YEAR%|%RELEASE_COUNTRY%";
            rows.Show();
            contains(uGetWindowText(label), "Caption-B|Synthetic matching release|2031|");
            CONF.release_file_format_string = "File-B - %TITLE%";
            rows.Show();
            contains(displayed(true, 0), "File-B - Synthetic local metadata");
            manager->get_item(0).meta_set("TITLE", "Changed local metadata");
            rows.Show();
            contains(displayed(true, 0), "File-B - Changed local metadata");
            check(true);

            // Text-only changes must not undo a user's reordered/cropped
            // review, even when the next Show has identical metadata.
            const size_t order[] = {2, 0, 1};
            // Invalid owner-data requests cannot change visible identity or
            // claim a successful manual reorder.
            track_it original_row;
            const auto original_index = rows.GetDiscogsTrackUiAtLvPos(0, original_row);
            const size_t duplicate_order[] = {0, 0, 2};
            const size_t outside_order[] = {0, 1, 3};
            if (rows.reorder_map_elements(dialog.m_idc_list.m_hWnd, nullptr, 3, lsmode::tracks_ui) ||
                rows.reorder_map_elements(dialog.m_idc_list.m_hWnd, order, 2, lsmode::tracks_ui) ||
                rows.reorder_map_elements(dialog.m_idc_list.m_hWnd, order, 4, lsmode::tracks_ui) ||
                rows.reorder_map_elements(dialog.m_idc_list.m_hWnd, duplicate_order, 3, lsmode::tracks_ui) ||
                rows.reorder_map_elements(dialog.m_idc_list.m_hWnd, outside_order, 3, lsmode::tracks_ui) ||
                rows.reorder_map_elements(dialog.m_idc_list.m_hWnd, order, 3, lsmode::art) ||
                rows.reorder_map_elements(nullptr, order, 3, lsmode::tracks_ui) ||
                rows.GetDiscogsTrackUiLvSize() != 3 ||
                rows.GetDiscogsTrackUiAtLvPos(0, original_row) != original_index ||
                !rows.reorder_map_elements(dialog.m_idc_list.m_hWnd, order, 3, lsmode::tracks_ui))
                throw std::runtime_error("Native matching reorder accepted an invalid permutation or lost row identity.");
            release->country = "QA-Reordered";
            rows.Show();
            track_it reordered;
            if (rows.GetDiscogsTrackUiAtLvPos(0, reordered) != 2 ||
                reordered->second.disc != 1 || reordered->second.track != 0)
                throw std::runtime_error("Rendered matching refresh reset manual row order");
            contains(displayed(false, 0), "Second disc synthetic remix|2031|QA-Reordered");
            bit_array_bittable stale_removed(4);
            stale_removed.set(3, true);
            rows.ListUserCmd(dialog.m_idc_list.m_hWnd, lsmode::tracks_ui, ID_REMOVE,
                stale_removed, bit_array_bittable(), pfc::array_t<size_t>(), false);
            if (rows.GetDiscogsTrackUiLvSize()!=3)
                throw std::runtime_error("Native stale removal mask changed visible rows.");
            bit_array_bittable removed(3);
            removed.set(1, true);
            rows.ListUserCmd(dialog.m_idc_list.m_hWnd, lsmode::tracks_ui, ID_REMOVE,
                removed, bit_array_bittable(), pfc::array_t<size_t>(), false);
            release->release_year = "2032";
            rows.Show();
            const pfc::string8 no_op_text = displayed(false, 0);
            rows.Show();
            if (rows.GetDiscogsTrackUiLvSize() != 2 ||
                rows.GetDiscogsTrackUiAtLvPos(0, reordered) != 2 ||
                !no_op_text.equals(displayed(false, 0)) ||
                writer->m_track_mappings[0] != manual || manager->items[0] != files[0])
                throw std::runtime_error("Rendered matching refresh lost cropped/no-op/manual review state");
            contains(displayed(false, 0), "Second disc synthetic remix|2032|QA-Reordered");

            CONF.release_discogs_format_string = formats.track;
            CONF.release_file_format_string = formats.file;
            CONF.release_status_bar_info_format_string = formats.caption;
            release->release_year = saved_year;
            release->country = saved_country;
            manager->get_item(0) = saved_info;
            rows.Reset(dialog.m_idc_list.m_hWnd, lsmode::tracks_ui);
            check(true);
            if (!caption.equals(uGetWindowText(label)) ||
                rows.GetFileTrackUiAtLvPos(0, row) != 0 ||
                !original.first.first.equals(row->first.first))
                throw std::runtime_error("Restored matching formatting lost original control text");
            log_msg("DISCOGGER_NATIVE_MATCHING_RENDER_REFRESH_QA=PASS");
        }
        // Mutate the same track object, keeping the file and mapping identity.
        const auto mutable_track = disc->tracks[1];
        track_it text_row;
        if (rows.GetDiscogsTrackUiAtLvPos(0, text_row) != 0)
            throw std::runtime_error("Initial mutable track row missing");
        const pfc::string8 old_track_text = text_row->first.first;
        const pfc::string8 old_track_time = text_row->first.second;
        const pfc::string8 old_title = mutable_track->title;
        const pfc::string8 old_duration = mutable_track->discogs_duration_raw;
        const int old_seconds = mutable_track->discogs_duration_seconds;
        const int old_hidden = mutable_track->discogs_hidden_duration_seconds;
        const int old_index_seconds = mutable_track->discogs_indextrack_duration_seconds;
        const int invalid_durations[][3] = {{-1, 0, 0}, {0, -1, 0},
            {(std::numeric_limits<int>::max)(), 1, 0}, {120, 0, -1}};
        for (const auto& invalid : invalid_durations) {
            mutable_track->discogs_duration_seconds = invalid[0];
            mutable_track->discogs_hidden_duration_seconds = invalid[1];
            mutable_track->discogs_indextrack_duration_seconds = invalid[2];
            rows.Show();
            check(true);
            pfc::string8 displayed_time;
            dialog.m_idc_list.GetSubItemText(0, 1, displayed_time);
            auto numeric = mutable_track->get_discogs_duration_seconds();
            if (!displayed_time.equals("?") || !numeric.get_cvalue().is_empty())
                throw std::runtime_error("Native matching control exposed invalid duration as numeric evidence");
            if (invalid[2] < 0) {
                auto index_numeric = mutable_track->get_discogs_indextrack_duration_seconds();
                if (!index_numeric.get_cvalue().is_empty())
                    throw std::runtime_error("Invalid index duration escaped numeric formatting");
            }
        }
        mutable_track->discogs_duration_seconds = old_seconds;
        mutable_track->discogs_hidden_duration_seconds = old_hidden;
        mutable_track->discogs_indextrack_duration_seconds = old_index_seconds;
        mutable_track->discogs_duration_raw = "7:41";
        rows.Show();
        check(true);
        if (rows.GetDiscogsTrackUiAtLvPos(0, text_row) != 0 ||
            !text_row->first.second.equals("7:41"))
            throw std::runtime_error("In-place duration change retained stale native row");
        pfc::string8 restored_time;
        dialog.m_idc_list.GetSubItemText(0, 1, restored_time);
        if (!restored_time.equals("7:41"))
            throw std::runtime_error("Native duration control failed to recover after invalid evidence");
        log_msg("DISCOGGER_NATIVE_DURATION_RENDER_QA=PASS");
        mutable_track->title = "Updated synthetic matching title";
        rows.Show();
        check(true);
        if (rows.GetDiscogsTrackUiAtLvPos(0, text_row) != 0 ||
            old_track_text.equals(text_row->first.first))
            throw std::runtime_error("In-place track title change retained stale native row");
        const pfc::string8 old_release_title = release->title;
        release->title = "Updated synthetic release caption";
        rows.Show();
        check(true);
        if (caption.equals(uGetWindowText(label)))
            throw std::runtime_error("In-place release title change retained stale caption");
        mutable_track->title = old_title;
        mutable_track->discogs_duration_raw = old_duration;
        release->title = old_release_title;
        rows.Show();
        rows.Show(); // unchanged input must preserve the restored manual review
        check(true);
        if (rows.GetDiscogsTrackUiAtLvPos(0, text_row) != 0 ||
            !old_track_text.equals(text_row->first.first) ||
            !old_track_time.equals(text_row->first.second) ||
            !caption.equals(uGetWindowText(label)))
            throw std::runtime_error("Restoring in-place metadata lost original matching state");
        // A release may lose its resolvable tracks without a file or mapping
        // count change. The original HWND must not retain the old rows/caption.
        release->discs.set_size(0);
        rows.Show();
        if (dialog.m_ifile_list.GetItemCount() != 1 ||
            dialog.m_idc_list.GetItemCount() != 0 ||
            !uGetWindowText(label).is_empty() || writer->m_track_mappings[0] != manual)
            throw std::runtime_error("Unresolvable release retained stale native matching state");
        release->discs.append_single(disc);
        release->discs.append_single(second_disc);
        rows.Show();
        check(true);
        if (!caption.equals(uGetWindowText(label)) || rows.GetFileTrackUiAtLvPos(0, row) != 0 ||
            !original.first.first.equals(row->first.first) || original.second != row->second)
            throw std::runtime_error("Restored release topology lost matching state");
        manager->items.remove_all();
        rows.Show();
        check(false);
        if (!uGetWindowText(label).is_empty())
            throw std::runtime_error("Empty file selection retained release caption");
        manager->items = files;
        rows.Show();
        check(true);
        if (!caption.equals(uGetWindowText(label)) || rows.GetFileTrackUiAtLvPos(0,row) != 0 ||
            !original.first.first.equals(row->first.first) || original.second != row->second)
            throw std::runtime_error("Restored release caption or file identity changed");
        // A stale explicit edition coordinate must not index outside the
        // current release. Rebuild through an empty selection to exercise the
        // original presenter and verify the resolved second-disc identity.
        writer->m_track_mappings[2].discogs_disc = 99;
        writer->m_track_mappings[2].discogs_track = 0;
        manager->items.remove_all();
        rows.Show();
        manager->items = files;
        rows.Show();
        track_it stale_edition;
        if (rows.GetDiscogsTrackUiAtLvPos(2, stale_edition) != 2 ||
            stale_edition->second.disc != 1 || stale_edition->second.track != 0 ||
            writer->m_track_mappings[2].discogs_disc != 99)
            throw std::runtime_error("Stale edition coordinate did not resolve safely");
        // An edition may preserve a disc number but shorten its track list.
        // Both negative and out-of-range coordinates must resolve from the
        // current ordinal without mutating the stored manual review state.
        for (const auto invalid_disc : {-1, 1}) {
            writer->m_track_mappings[2].discogs_disc = invalid_disc;
            writer->m_track_mappings[2].discogs_track = invalid_disc < 0 ? 0 : 99;
            manager->items.remove_all();
            rows.Show();
            manager->items = files;
            rows.Show();
            track_it recovered;
            if (rows.GetDiscogsTrackUiAtLvPos(2, recovered) != 2 ||
                recovered->second.disc != 1 || recovered->second.track != 0 ||
                writer->m_track_mappings[2].discogs_disc != invalid_disc ||
                writer->m_track_mappings[2].discogs_track != (invalid_disc < 0 ? 0 : 99))
                throw std::runtime_error("Invalid edition track coordinate escaped fallback");
        }
        // A disabled mapping can carry coordinates valid in the old edition
        // but pointing at a different track in the current edition. The
        // preview must use the current ordinal, not that stale coordinate.
        writer->m_track_mappings[2].discogs_disc = 0;
        writer->m_track_mappings[2].discogs_track = 1;
        manager->items.remove_all();
        rows.Show();
        manager->items = files;
        rows.Show();
        track_it valid_but_stale;
        if (rows.GetDiscogsTrackUiAtLvPos(2, valid_but_stale) != 2 ||
            valid_but_stale->second.disc != 1 || valid_but_stale->second.track != 0 ||
            writer->m_track_mappings[2].discogs_disc != 0 ||
            writer->m_track_mappings[2].discogs_track != 1)
            throw std::runtime_error("Disabled stale edition coordinate redirected preview");
        writer->m_track_mappings[2].discogs_disc = -1;
        writer->m_track_mappings[2].discogs_track = -1;
        manager->items.remove_all();
        rows.Show();
        manager->items = files;
        rows.Show();
        check(true);
        // A different physical file at the same count must rebuild the native
        // file presenter, not reuse the old row simply because count is one.
        const auto replacement_handle = metadb::get()->handle_create(
            playable_location_impl("file://discogger-selection-replacement.wav", 0));
        if (replacement_handle == files[0])
            throw std::runtime_error("Synthetic replacement did not change file identity");
        manager->items.remove_all();
        manager->items.add_item(replacement_handle);
        rows.Show();
        if (dialog.m_ifile_list.GetItemCount() != 1 ||
            dialog.m_idc_list.GetItemCount() != 3 ||
            rows.GetFileTrackUiAtLvPos(0, row) != 0 ||
            original.first.first.equals(row->first.first))
            throw std::runtime_error("Same-count replacement retained stale native file row");
        if (uGetWindowText(label).is_empty())
            throw std::runtime_error("Same-count replacement lost release caption");
        if (writer->m_track_mappings[0].enabled ||
            writer->m_track_mappings[0].file_index != -1)
            throw std::runtime_error("Replacement inherited stale manual file mapping");

        // A repeated refresh of the same selection must be stable.
        const auto replacement_row = *row;
        rows.Show();
        if (rows.GetFileTrackUiAtLvPos(0, row) != 0 ||
            !replacement_row.first.first.equals(row->first.first))
            throw std::runtime_error("Unchanged replacement selection was not stable");
        // Switching back to the original file after a different physical
        // selection must not resurrect the old manually enabled file index.
        manager->items.remove_all();
        rows.Show();
        if (!uGetWindowText(label).is_empty())
            throw std::runtime_error("Second empty selection retained release caption");
        manager->items = files;
        rows.Show();
        if (dialog.m_ifile_list.GetItemCount() != 1 ||
            rows.GetFileTrackUiAtLvPos(0, row) != 0 ||
            !original.first.first.equals(row->first.first) ||
            writer->m_track_mappings[0].enabled ||
            writer->m_track_mappings[0].file_index != -1)
            throw std::runtime_error("Returning to original file resurrected stale mapping");
        if (!caption.equals(uGetWindowText(label)))
            throw std::runtime_error("Returning to original file lost release caption");
        // Deliver original callback methods without network or process scheduling.
        // Success with a deliberately obsolete slot version exercises the
        // live-owner terminal path without altering the existing artwork cache.
        dialog.m_pending_previews = 12;
        service_ptr_t<process_artwork_preview_callback> normal_remote =
            new service_impl_t<process_artwork_preview_callback>(&dialog, release, 0, false, true, false, 0);
        service_ptr_t<process_file_artwork_preview_callback> normal_local =
            new service_impl_t<process_file_artwork_preview_callback>(&dialog, release, files, 0, false, 0);
        normal_remote->on_success(nullptr);
        normal_remote->on_error(nullptr);
        normal_local->on_success(nullptr);
        normal_local->on_abort(nullptr);
        if (dialog.m_pending_previews != 10)
            throw std::runtime_error("Native preview completion was not single-shot.");
        // Test actual owned GDI objects, not a 1x1 monochrome sentinel.
        // Disable batching only on this QA thread and restore its previous limit.
        struct preview_qa_gdi_batch {
            DWORD previous = GdiSetBatchLimit(1);
            ~preview_qa_gdi_batch() { if (previous) GdiSetBatchLimit(previous); }
        } preview_batch;
        if (!preview_batch.previous || !GdiFlush())
            throw std::runtime_error("Native preview QA could not synchronize GDI.");
        auto make_qa_bitmap = []() -> HBITMAP {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = 17;
            info.bmiHeader.biHeight = 19;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            void* pixels = nullptr;
            auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
            if (!bitmap || !pixels) {
                if (bitmap) DeleteObject(bitmap);
                throw std::runtime_error("Native preview QA DIB creation failed.");
            }
            return bitmap;
        };
        auto bitmap_is_live = [](HBITMAP bitmap) {
            BITMAP info{};
            return GetObjectW(bitmap, sizeof(info), &info) != 0;
        };
        // Negative and positive controls on the same thread and allocation kind.
        // If Windows cannot prove deletion, fail this gate rather than waive it.
        const auto control_bitmap = make_qa_bitmap();
        const bool control_live = bitmap_is_live(control_bitmap);
        const bool control_deleted = DeleteObject(control_bitmap) != FALSE;
        if (!GdiFlush() || !control_live || !control_deleted || bitmap_is_live(control_bitmap))
            throw std::runtime_error("Native preview QA direct GDI deletion control failed.");
        // Six distinct delayed completions, one success/error/abort each.
        std::vector<service_ptr_t<process_artwork_preview_callback>> remote;
        std::vector<service_ptr_t<process_file_artwork_preview_callback>> local;
        for (size_t i = 0; i < 3; ++i) {
            remote.emplace_back(new service_impl_t<process_artwork_preview_callback>(&dialog, release, 0, false, true, false, 0));
            local.emplace_back(new service_impl_t<process_file_artwork_preview_callback>(&dialog, release, files, 0, false, 0));
            local.back()->m_small_art.first.first = CopyIcon(LoadIcon(nullptr, IDI_APPLICATION));
            local.back()->m_small_art.first.second = make_qa_bitmap();
            if (!local.back()->m_small_art.first.first || !bitmap_is_live(local.back()->m_small_art.first.second))
                throw std::runtime_error("Native preview QA icon/bitmap creation failed.");
            for (size_t j = 0; j < i; ++j)
                if (local[j]->m_small_art.first.second == local.back()->m_small_art.first.second)
                    throw std::runtime_error("Native preview QA bitmaps are not distinct.");
        }
        // Exercise the real generation callback's owner and exclusive gate
        // without scheduling a worker or dispatching a physical write.
        service_ptr_t<generate_tags_task> old_generation =
            new service_impl_t<generate_tags_task>(&dialog, writer, false);
        service_ptr_t<generate_tags_task> busy_generation =
            new service_impl_t<generate_tags_task>(&dialog, writer, false);
        if (!old_generation->origin_is_current() || !old_generation->reserve_for_preparation() ||
            busy_generation->reserve_for_preparation())
            throw std::runtime_error("Native generation preparation admission did not preserve exclusive ownership.");
        busy_generation->cancel_preparation();
        busy_generation->on_error(nullptr);
        if (!g_discogs->locked_tag_generation)
            throw std::runtime_error("Unadmitted generation released the active generation gate.");
        const auto previous_owner = dialog.preview_owner_ticket();
        dialog.DestroyWindow();
        if (!previous_owner.expired())
            throw std::runtime_error("Native preview owner survived WM_DESTROY.");
        CTrackMatchingDialog reopened(owner, writer);
        reopened.m_test_selection_only = true;
        if (!reopened.Create(owner)) throw std::runtime_error("Preview owner reopen failed.");
        try {
            reopened.m_pending_previews = 7;
            if (old_generation->origin_is_current())
                throw std::runtime_error("Native generation retained a closed owner.");
            old_generation->on_success(nullptr);
            if (g_discogs->locked_tag_generation || old_generation->m_generation_active)
                throw std::runtime_error("Stale native generation did not release its own gate.");
            service_ptr_t<generate_tags_task> new_generation =
                new service_impl_t<generate_tags_task>(&reopened, writer, false);
            if (!new_generation->origin_is_current() || !new_generation->reserve_for_preparation())
                throw std::runtime_error("Replacement native generation admission failed.");
            old_generation->on_error(nullptr);
            old_generation->on_abort(nullptr);
            old_generation->on_success(nullptr);
            if (!g_discogs->locked_tag_generation || !new_generation->m_generation_active ||
                reopened.m_pending_previews != 7)
                throw std::runtime_error("Stale duplicate generation completion touched the replacement owner.");
            new_generation->cancel_preparation();
            if (g_discogs->locked_tag_generation)
                throw std::runtime_error("Unused preparation reservation retained generation gate.");
            log_msg("DISCOGGER_NATIVE_TAG_GENERATION_OWNER_QA=PASS");
            remote[0]->on_success(nullptr); remote[1]->on_error(nullptr); remote[2]->on_abort(nullptr);
            for (size_t i = 0; i < local.size(); ++i) {
                const auto icon = local[i]->m_small_art.first.first;
                const auto bitmap = local[i]->m_small_art.first.second;
                if (i == 0) local[i]->on_success(nullptr);
                else if (i == 1) local[i]->on_error(nullptr);
                else local[i]->on_abort(nullptr);
                // Check the bitmap before GetIconInfo can allocate other GDI handles.
                if (!GdiFlush() || bitmap_is_live(bitmap))
                    throw std::runtime_error("Delayed native preview leaked a real bitmap, callback=" + std::to_string(i) +
                        ", type=" + std::to_string(GetObjectType(bitmap)));
                ICONINFO info{};
                if (GetIconInfo(icon, &info)) {
                    if (info.hbmMask) DeleteObject(info.hbmMask);
                    if (info.hbmColor) DeleteObject(info.hbmColor);
                    throw std::runtime_error("Delayed native preview leaked a real icon.");
                }
            }
            if (reopened.m_pending_previews != 7 || dialog.m_pending_previews != 10)
                throw std::runtime_error("Delayed native preview touched closed or replacement owner.");
            for (const auto& callback : local)
                if (callback->m_small_art.first.first || callback->m_small_art.first.second ||
                    callback->m_small_art.second.first || callback->m_small_art.second.second)
                    throw std::runtime_error("Delayed native preview retained bitmap ownership.");
            // Test the same transfer helper and actual presenter destructor.
            imgpairs transfer{};
            scoped_preview_images transfer_owner{transfer};
            transfer.first.first = CopyIcon(LoadIcon(nullptr, IDI_APPLICATION));
            if (!transfer.first.first)
                throw std::runtime_error("Native preview transfer icon creation failed.");
            const auto transferred = transfer.first.first;
            {
                files_artwork_presenter retained_presenter;
                retained_presenter.m_vicons.resize(1);
                take_preview_icons(retained_presenter.m_vicons.at(0), transfer);
                release_preview_images(transfer);
                ICONINFO retained{};
                const bool valid = GetIconInfo(transferred, &retained) != FALSE;
                if (retained.hbmMask) DeleteObject(retained.hbmMask);
                if (retained.hbmColor) DeleteObject(retained.hbmColor);
                if (transfer.first.first || !valid)
                    throw std::runtime_error("Presenter lost transferred preview icon.");
            }
            ICONINFO retired{};
            if (GetIconInfo(transferred, &retired)) {
                if (retired.hbmMask) DeleteObject(retired.hbmMask);
                if (retired.hbmColor) DeleteObject(retired.hbmColor);
                throw std::runtime_error("Presenter retained icon after destruction.");
            }
            // Exercise the real mode handler and both list controls, without
            // starting download workers, accepting changes or writing tags.
            for (int pass = 0; pass < 30; ++pass) {
                const auto start = discogger_timing::clock_type::now();
                for (bool art : {true, false}) {
                    reopened.CheckDlgButton(IDC_CHK_MNG_ARTWORK, art ? BST_CHECKED : BST_UNCHECKED);
                    BOOL handled = FALSE;
                    reopened.OnCheckManageArtwork(BN_CLICKED, IDC_CHK_MNG_ARTWORK, nullptr, handled);
                    const auto visible = [&](int id) {
                        return (::GetWindowLongPtr(reopened.GetDlgItem(id), GWL_STYLE) & WS_VISIBLE) != 0;
                    };
                    if (visible(IDC_UI_DC_ARTWORK_LIST) != art || visible(IDC_UI_LIST_DISCOGS) == art ||
                        visible(IDC_BTN_WRITE_ARTWORK) != art || visible(IDC_BTN_WRITE_TAGS) == art)
                        throw std::runtime_error("Artwork mode controls out of sync");
                }
                discogger_timing::toggle.record(start);
            }
            log_msg("DISCOGGER_NATIVE_PREVIEW_OWNER_LIFETIME_QA=PASS");
        } catch (...) { reopened.DestroyWindow(); throw; }
        reopened.DestroyWindow();
    } catch (...) { if (::IsWindow(dialog.m_hWnd)) dialog.DestroyWindow(); throw; }
    if (::IsWindow(dialog.m_hWnd)) dialog.DestroyWindow();
}
#endif

void CTrackMatchingDialog::add_pending_previews(size_t n) {
	std::lock_guard<std::mutex> guard(m_mx_pending_previews_mod);
	m_pending_previews += n;
}
bool CTrackMatchingDialog::preview_window_current(
    const discogger_ui::preview_owner_ticket& owner, HWND window) const noexcept {
    return !owner.expired() && g_discogs && g_discogs->track_matching_dialog == this &&
        ::IsWindow(window) && m_hWnd == window;
}

//public
void CTrackMatchingDialog::pending_previews_done(size_t n) {
    PFC_ASSERT(core_api::is_main_thread());
	bool completed = false, reveal = false;
	{
		std::lock_guard<std::mutex> guard(m_mx_pending_previews_mod);
		completed = discogger_ui::complete_preview_jobs(m_pending_previews, n);
        if (completed) {
            reveal = m_initial_preview_reveal_pending;
            m_initial_preview_reveal_pending = false;
        }
	}
	if (completed) {
        const auto owner = preview_owner_ticket();
        const HWND window = m_hWnd;
        if (!preview_window_current(owner, window)) return;
        // Initial readiness may show the hidden matching dialog. A later
        // artwork-only refresh (including after navigating into Preview)
        // must never reopen it. Explicit hide/show consumes initial reveal.
        if (reveal) ShowWindow(SW_SHOW);
        if (!owner.expired() && preview_window_current(owner, window))
            m_coord.Invalidate();
	}
}

LRESULT CTrackMatchingDialog::OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    discogger_help::install(m_hWnd, IDD_DIALOG_MATCH_TRACKS);

	showtitle();
	SetIcon(g_discogs->icon);
	DlgResize_Init(mygripp.enabled, true);

	::ShowWindow(uGetDlgItem(IDC_BTN_WRITE_TAGS), true);
	if (!m_tag_writer->GetRelease()) {
		::EnableWindow(uGetDlgItem(IDC_BTN_WRITE_TAGS), false);
	}
	::ShowWindow(uGetDlgItem(IDC_BTN_PREVIEW_TAGS), true);
	::ShowWindow(uGetDlgItem(IDC_BTN_PREVIOUS), false);
	::ShowWindow(uGetDlgItem(IDC_BTN_NEXT), false);
	::ShowWindow(uGetDlgItem(IDC_BTN_SKIP), false);
	::ShowWindow(uGetDlgItem(IDCANCEL), true);
	::ShowWindow(uGetDlgItem(IDC_BTN_BACK), true);
	::ShowWindow(uGetDlgItem(IDC_SPLIT_BTN_TAG_CAT_CREDIT), false);
	HWND hwndControl = GetDlgItem(IDC_BTN_PREVIEW_TAGS);
	SendMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)hwndControl, TRUE);

	HWND discogs_track_list = uGetDlgItem(IDC_UI_DC_ARTWORK_LIST);
	HWND file_list = uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST);
	if (IsWine()) {
		HWND hwndWriteTags = GetDlgItem(IDC_BTN_WRITE_TAGS);
		TCHAR outBuffer[MAX_PATH + 1] = {};
		::GetWindowText(hwndWriteTags, outBuffer, MAX_PATH);
		std::wstring ws(L"\x2630  "); ws.append(outBuffer);//u8"☰"
		::SetWindowText(hwndWriteTags, ws.c_str());
	}
	else {
		HWND hwndWriteTags = GetDlgItem(IDC_BTN_WRITE_TAGS);
		::SendMessageW(hwndWriteTags, BM_SETIMAGE, IMAGE_BITMAP, (LPARAM)g_hIcon_rec);
	}

	if (m_tag_writer) {

		CONF_MULTI_ARTWORK = multi_uartwork(m_conf, m_tag_writer->GetRelease());

		match_message_update();

		m_idc_list.CreateInDialog(*this, IDC_UI_LIST_DISCOGS);
		m_idc_list.InitializeHeaderCtrl(HDS_DRAGDROP);
		m_idc_list.SetRowStyle(m_conf.list_style);

		m_ifile_list.CreateInDialog(*this, IDC_UI_LIST_FILES);
		m_ifile_list.InitializeHeaderCtrl(HDS_DRAGDROP);
		m_ifile_list.SetRowStyle(m_conf.list_style);

		m_ida_list.CreateInDialog(*this, IDC_UI_DC_ARTWORK_LIST);
		m_ida_list.InitializeHeaderCtrl(HDS_DRAGDROP);
		m_ida_list.SetRowStyle(m_conf.list_style);

		m_ifa_list.CreateInDialog(*this, IDC_UI_FILE_ARTWORK_LIST);
		m_ifa_list.InitializeHeaderCtrl(HDS_DRAGDROP);
		m_ifa_list.SetRowStyle(m_conf.list_style);

		m_coord.Initialize(m_hWnd, m_conf);
		m_coord.SetTagWriter(m_tag_writer);

		m_coord.InitFormMode(lsmode::tracks_ui, IDC_UI_LIST_DISCOGS, IDC_UI_LIST_FILES);
		m_coord.InitFormMode(lsmode::art, IDC_UI_DC_ARTWORK_LIST, IDC_UI_FILE_ARTWORK_LIST);

		m_coord.SetMode(lsmode::tracks_ui);
		m_coord.Show();

		//default view (tracks, files)
		m_coord.InitUiList(m_idc_list.m_hWnd, lsmode::tracks_ui, true, &m_idc_list);
		m_coord.InitUiList(m_ifile_list.m_hWnd, lsmode::tracks_ui, false, &m_ifile_list);
		m_coord.InitUiList(m_ida_list.m_hWnd, lsmode::art, true, &m_ida_list);
		m_coord.InitUiList(m_ifa_list.m_hWnd, lsmode::art, false, &m_ifa_list);

		cfg_dialog_position_track_matching_dlg.AddWindow(m_hWnd);

		LibUIAsTrackList(true);

		::ShowWindow(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), SW_HIDE);
		::ShowWindow(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), SW_HIDE);

		::ShowWindow(uGetDlgItem(IDC_UI_LIST_DISCOGS), SW_SHOW);
		::ShowWindow(uGetDlgItem(IDC_UI_LIST_FILES), SW_SHOW);

		init_track_matching_dialog();

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
        // The original controls and track presenters are initialized. The
        // selection test does not need artwork downloads or tag generation.
        if (m_test_selection_only) return FALSE;
#endif
		//darkmode
		m_dark.AddDialog(m_hWnd);
		m_dark.AddControls(m_hWnd);

		CustomFont(m_hWnd, HIWORD(m_conf.custom_font));

        // Keep the normal search -> matching page in the same visual
        // workspace before any automatic preview staging or initial show.
        const auto workspace_owner = preview_owner_ticket();
        const auto workspace_window = m_hWnd;
        const auto workspace_origin = m_release_origin;
        const auto workspace_live = [&] {
            return !workspace_owner.expired() && g_discogs &&
                g_discogs->track_matching_dialog == this && ::IsWindow(workspace_window) &&
                m_hWnd == workspace_window;
        };
        const auto workspace_current = [&] {
            return workspace_live() && !workspace_origin.ticket.expired() &&
                workspace_origin.dialog && g_discogs->find_release_dialog == workspace_origin.dialog &&
                ::IsWindow(workspace_origin.window) && workspace_origin.dialog->m_hWnd == workspace_origin.window &&
                workspace_origin.dialog->IDD == IDD_DIALOG_FIND_RELEASE &&
                workspace_origin.dialog->is_current_search_request(workspace_origin.search_request);
        };
        if (workspace_current())
            discogger_ui::align_workspace_page(workspace_origin.window, workspace_window, workspace_current);
        if (!workspace_live()) return FALSE;

		int user_wants_skip = (int)HIWORD(m_conf.album_art_skip_default_cust);

		bool buser_skip_artwork = (user_wants_skip & ARTSAVE_SKIP_USER_FLAG) != 0;
		bool save_artwork = m_conf.save_album_art || m_conf.save_artist_art || m_conf.embed_album_art || m_conf.embed_artist_art;

		m_tristate.Init(buser_skip_artwork ? BST_CHECKED : BST_UNCHECKED, save_artwork);
#ifdef SIM_VA_MA_BETA
		enable_VA_AS_MA(m_conf.find_release_dlg_flags & CFindReleaseDialog::FLG_VA_AS_MA);
#endif

		if (!buser_skip_artwork && save_artwork) {
			//;
		}
		if (m_tag_writer->m_match_status == MATCH_SUCCESS &&
			(m_conf.skip_mng_flag & SkipMng::RELEASE_DLG_MATCHED) &&
            !(m_conf.skip_mng_flag & SkipMng::PREVIEW_DLG)) {
            const bool show_preview = true; // Automatic navigation is never a write command.
            try {
                service_ptr_t<generate_tags_task> task = new service_impl_t<generate_tags_task>(this, m_tag_writer, show_preview);
                if (!task->reserve_for_preparation()) {
                    log_msg("Tag generation is busy or this matching window is no longer current. Review and retry.");
                } else if (generate_track_mappings(m_tag_writer->m_track_mappings)) {
                    task->start();
                    return FALSE;
                } else {
                    // Release an unused reservation before showing a modal warning.
                    task->cancel_preparation();
                    uMessageBox(m_hWnd, "A track row is no longer available. Review or reopen the track lists before continuing.", "Track matching", MB_OK | MB_ICONWARNING);
                }
            } catch (locked_task_exception e) {
                log_msg(e.what());
            }
		}

		HWND hwndControl = GetDlgItem(IDC_BTN_PREVIEW_TAGS);
		SendMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)hwndControl, TRUE);

        size_t cartist_art = 0;
        for (auto wra : m_tag_writer->GetArtists())
            cartist_art += discogger_ui::artist_artwork_count(wra);
        if (CONF_MULTI_ARTWORK.isEmpty() || m_tag_writer->GetArtCount(art_src::alb) > kMax_Artwork ||
            cartist_art > kMax_Artwork) {
            ::EnableWindow(uGetDlgItem(IDC_CHK_MNG_ARTWORK), FALSE);
            m_tristate.Init(m_tristate.GetState(), FALSE);
        }
        // Track matching and direct Write Tags do not require any artwork
        // download/cache decode or MusicBrainz query. The selected edition
        // is already loaded; publish controls immediately.
        m_initial_preview_reveal_pending = false;
        ShowWindow(SW_SHOW);
	}
	return FALSE;
}

LRESULT CTrackMatchingDialog::OnCheckSkipArtwork(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	m_tristate.SetBistate();
	return FALSE;
}

LRESULT CTrackMatchingDialog::OnCheckArtworkFileMatch(WORD wNotifyCode, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	bool bfile_match = (uButton_GetCheck(m_hWnd, IDC_CHK_ARTWORK_FILEMATCH) == TRUE);
	CONF_MULTI_ARTWORK.file_match = bfile_match;
	::EnableWindow(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), bfile_match);
	return FALSE;
}

LRESULT CTrackMatchingDialog::OnCheckManageArtwork(WORD wNotifyCode, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	WPARAM wParam = MAKEWPARAM(0, wNotifyCode);

	if (wID == IDC_CHK_MNG_ARTWORK) {

		if (HIWORD(wParam) == BN_CLICKED) {

			bool bmanaged = (uButton_GetCheck(m_hWnd, IDC_CHK_MNG_ARTWORK) == TRUE);
			bool bfile_match = CONF_MULTI_ARTWORK.file_match;
			if (bmanaged) {

				LibUIAsTrackList(false);

				auto ida_cols = m_ida_list.GetColumnCount();

				::ShowWindow(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), SW_SHOW);
				::ShowWindow(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), SW_SHOW);

				::EnableWindow(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), true);
				::EnableWindow(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), bfile_match);

				::ShowWindow(uGetDlgItem(IDC_BTN_WRITE_ARTWORK), SW_SHOW);
				::ShowWindow(uGetDlgItem(IDC_CHK_ARTWORK_FILEMATCH), SW_SHOW);
				::ShowWindow(uGetDlgItem(IDC_BTN_WRITE_TAGS), SW_HIDE);
				::ShowWindow(uGetDlgItem(IDC_UI_LIST_DISCOGS), SW_HIDE);
				::ShowWindow(uGetDlgItem(IDC_UI_LIST_FILES), SW_HIDE);

				::EnableWindow(uGetDlgItem(IDC_UI_LIST_DISCOGS), false);
				::EnableWindow(uGetDlgItem(IDC_UI_LIST_FILES), false);
			}
			else {

				LibUIAsTrackList(true);
				::ShowWindow(uGetDlgItem(IDC_UI_LIST_DISCOGS), SW_SHOW);
				::ShowWindow(uGetDlgItem(IDC_UI_LIST_FILES), SW_SHOW);
				::EnableWindow(uGetDlgItem(IDC_UI_LIST_DISCOGS), true);
				::EnableWindow(uGetDlgItem(IDC_UI_LIST_FILES), true);

				::ShowWindow(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), SW_HIDE);
				::ShowWindow(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), SW_HIDE);

				::EnableWindow(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), false);
				::EnableWindow(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), false);

				::ShowWindow(uGetDlgItem(IDC_BTN_WRITE_ARTWORK), SW_HIDE);
				::ShowWindow(uGetDlgItem(IDC_CHK_ARTWORK_FILEMATCH), SW_HIDE);
				::ShowWindow(uGetDlgItem(IDC_BTN_WRITE_TAGS), SW_SHOW);
			}

			m_coord.SetMode(bmanaged ? lsmode::art : lsmode::tracks_ui);
            ::EnableWindow(uGetDlgItem(IDC_BTN_MATCH_REVIEW), !bmanaged && is_enabled());

			bool bfirstrun = m_coord.Show();

			::ShowScrollBar(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), SB_HORZ, FALSE);
            ::PostMessageW(m_hWnd, WM_APP + 159, 0, 0);
            if (bmanaged) start_artwork_previews();
            else m_lazy_previews.close_artwork();
		}
	}
	return FALSE;
}

void CTrackMatchingDialog::match_message_update(pfc::string8 local_msg) {

	HWND ctrl_match_msg = uGetDlgItem(IDC_STATIC_MATCH_TRACKS_MSG);
	pfc::string8 newmessage;

	int local_status;
	const int local_override = -100;
	bool count_mismatch = false;
	if (local_msg.length() > 0)
		local_status = local_override;
	else {
		local_status = m_tag_writer->m_match_status;
		count_mismatch = m_tag_writer->m_finfo_manager->get_item_count() !=
			(m_tag_writer->GetRelease() ? m_tag_writer->GetRelease()->get_total_track_count() : 0);
	}

	switch (local_status) {
	case local_override:
		newmessage.set_string(match_manual);
		goto showwindow;
	case MATCH_FAIL:
		if (!count_mismatch && m_tag_writer->m_finfo_manager->get_item_count() == 1 &&
            m_tag_writer->m_match_review_reason == discogger_match_policy::review_reason::insufficient) {
            newmessage.set_string("Unconfirmed 1:1 pair - NO EVIDENCE. Review before writing.");
            goto showwindow;
        }
        newmessage.set_string(match_failed);
        newmessage << discogger_match_policy::review_suffix(m_tag_writer->m_match_review_reason);
		goto showwindow;
	case MATCH_ASSUME:
		newmessage.set_string(match_assumed);
		goto showwindow;
	case MATCH_SUCCESS:
		newmessage.set_string(match_success);
		goto showwindow;
	case MATCH_NA:
		newmessage.set_string("NA");
		goto showwindow;
	default:
		newmessage.set_string("UNKNOWN");
	showwindow:
		if (count_mismatch) {
			newmessage << ", COUNT MISMATCH";
		}
		uSetDlgItemText(m_hWnd, IDC_STATIC_MATCH_TRACKS_MSG, newmessage);
		::ShowWindow(ctrl_match_msg, newmessage.length() > 0);
	}
}

LRESULT CTrackMatchingDialog::OnCoverStatus(UINT, WPARAM, LPARAM, BOOL&) {
    // Read the latest state here. A posted notification never carries a stale owner or image.
    pfc::string8 text;
    if (get_mode() == lsmode::art && m_cover_state != cover_state::idle) {
        if (m_cover_state == cover_state::available) text = "Cover loaded";
        else if (m_cover_state == cover_state::loading) text = "Loading cover...";
        else text = "Cover unavailable. Reopen artwork to retry.";
        if (m_cover_attempts > 1) text << " (" << m_cover_attempts << ")";
    }
    uSetDlgItemText(m_hWnd, IDC_ART_COVER_STATUS, text.get_ptr());
    return 0;
}

void CTrackMatchingDialog::start_artwork_previews() {
    if (!m_tag_writer || !m_tag_writer->GetRelease() || get_mode()!=lsmode::art ||
        !::IsWindowEnabled(uGetDlgItem(IDC_CHK_MNG_ARTWORK))) return;
    m_lazy_previews.open_artwork();
    size_t artist_images=0;
    for(const auto& artist : m_tag_writer->GetArtists())
        artist_images+=discogger_ui::artist_artwork_count(artist);
    const auto jobs=discogger_ui::artwork_pane_jobs(m_tag_writer->GetArtCount(art_src::alb),
        artist_images,album_art_ids::num_types());
    const auto owner=preview_owner_ticket();
    const HWND window=m_hWnd;
    for(const auto& job:jobs){
        if(owner.expired()||!preview_window_current(owner,window)||get_mode()!=lsmode::art) break;
        if(job.slot.kind==discogger_ui::preview_job_kind::local)
            request_file_preview(job.slot.index,job.slot.artist);
        else request_preview(job.slot.index,job.slot.artist,!job.network);
    }
}
void CTrackMatchingDialog::request_preview(size_t img_ndx, bool artist_art, bool onlycache,
    bool explicit_request, bool preview_cover) {
    using namespace discogger_ui;
    const preview_slot slot{preview_job_kind::remote,img_ndx,artist_art};
    const auto owner=preview_owner_ticket();
    const HWND window=m_hWnd;
    preview_cancel_token token;
    try {
        token=m_lazy_previews.begin(slot,!onlycache,explicit_request,preview_cover);
        if(!token)return;
        if (!img_ndx && !artist_art) {
            ++m_cover_attempts;
            m_cover_state = cover_state::loading;
            ::PostMessageW(window, WM_APP + 159, 0, 0);
        }
        service_ptr_t<process_artwork_preview_callback> task=
            new service_impl_t<process_artwork_preview_callback>(this,m_tag_writer->GetRelease(),
                img_ndx,artist_art,onlycache,false,m_remote_preview_versions.next(img_ndx,artist_art),token);
        add_pending_previews(1);
        task->start(window); // worker settles once even if launch throws
    } catch(...) {
        if(token&&!owner.expired()&&preview_window_current(owner,window)) settle_artwork_request(slot,token,false);
        log_msg("Artwork preview could not be launched; use Fetch artwork to retry.");
    }
}
void CTrackMatchingDialog::request_file_preview(size_t img_ndx, bool artist_art, bool explicit_refresh) {
    using namespace discogger_ui;
    const preview_slot slot{preview_job_kind::local,img_ndx,artist_art};
    const auto owner=preview_owner_ticket();
    const HWND window=m_hWnd;
    preview_cancel_token token;
    try {
        token=m_lazy_previews.begin(slot,false,explicit_refresh);
        if(!token)return;
        service_ptr_t<process_file_artwork_preview_callback> task=
            new service_impl_t<process_file_artwork_preview_callback>(this,m_tag_writer->GetRelease(),
                m_tag_writer->m_finfo_manager->items,img_ndx,artist_art,
                m_file_preview_versions.next(img_ndx,artist_art),token);
        add_pending_previews(1);
        task->start(window);
    } catch(...) {
        if(token&&!owner.expired()&&preview_window_current(owner,window))m_lazy_previews.complete(slot,token,false);
        log_msg("Local artwork preview could not be launched.");
    }
}
void CTrackMatchingDialog::request_preview_cover() {
    if(m_tag_writer&&m_tag_writer->GetRelease()&&m_tag_writer->GetArtCount(art_src::alb))
        request_preview(0,false,false,false,true);
}
void CTrackMatchingDialog::request_musicbrainz_links() {
    using namespace discogger_ui;
    if(!m_tag_writer||!m_tag_writer->GetRelease()||
        (CONF.skip_mng_flag & SkipMng::BRAINZ_ID_FETCH))return;
    const preview_slot slot{preview_job_kind::links,0,false};
    const auto owner=preview_owner_ticket();
    const HWND window=m_hWnd;
    preview_cancel_token token;
    try {
        token=m_lazy_previews.begin(slot,true,true);
        if(!token)return;
        service_ptr_t<process_artwork_preview_callback> task=
            new service_impl_t<process_artwork_preview_callback>(this,m_tag_writer->GetRelease(),
                0,false,true,true,0,token,true);
        add_pending_previews(1);
        task->start(window);
    } catch(...) {
        if(token&&!owner.expired()&&preview_window_current(owner,window))m_lazy_previews.complete(slot,token,false);
        log_msg("MusicBrainz link lookup could not be launched.");
    }
}
void CTrackMatchingDialog::process_musicbrainz_links_done(const Release_ptr& requested_release,musicbrainz_info mibs) {
    if(m_tag_writer&&requested_release&&requested_release==m_tag_writer->GetRelease())
        m_musicbrainz_mibs=mibs;
}
void CTrackMatchingDialog::process_artwork_preview_done(const Release_ptr& requested_release, size_t img_ndx, bool artist_art, std::uint64_t request_version, const MemoryBlock& callback_small_art, musicbrainz_info musicbrainz_mibs) {
	// A completed worker may belong to a release that is no longer selected.
	if (!m_remote_preview_versions.matches(img_ndx, artist_art, request_version) ||
		!discogger_ui::preview_source_matches(requested_release, m_tag_writer->GetRelease(), static_cast<const metadb_handle_list*>(nullptr), static_cast<const metadb_handle_list*>(nullptr))) {
		return;
	}
	if (!musicbrainz_mibs.empty()) {
		m_musicbrainz_mibs = musicbrainz_mibs;
	}

	HWND lvlist = uGetDlgItem(IDC_UI_DC_ARTWORK_LIST);
	art_src art_source = artist_art ? art_src::art : art_src::alb;
    const auto owner=preview_owner_ticket();
    const HWND window=m_hWnd;
    const auto writer=m_tag_writer;
    m_coord.show_artwork_preview(img_ndx,art_source,callback_small_art);
    if(artist_art||img_ndx!=0||owner.expired()||!preview_window_current(owner,window)||
        m_tag_writer!=writer)return;
    auto* preview=g_discogs->preview_tags_dialog;
    if(preview&&::IsWindow(preview->m_hWnd)&&preview->IsForWriter(writer)&&
        preview->IsForMatchingOrigin(this,window,owner))
        preview->refresh_cover_from_cache();
}

void CTrackMatchingDialog::process_file_artwork_preview_done(const Release_ptr& requested_release, const metadb_handle_list& requested_items, size_t img_ndx, bool artist_art, std::uint64_t request_version, imgpairs& callback_pair_hbitmaps, std::pair<pfc::string8, pfc::string8> temp_file_names) {
	// A file swap with the same row count must not receive the old artwork.
	if (!m_file_preview_versions.matches(img_ndx, artist_art, request_version) ||
		!discogger_ui::preview_source_matches(requested_release, m_tag_writer->GetRelease(), &requested_items, &m_tag_writer->m_finfo_manager->items)) {
		return;
	}
	HWND lvlist = uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST);
	art_src art_source = artist_art ? art_src::art : art_src::alb;

	bool res = m_coord.add_file_artwork_preview(img_ndx, art_source, callback_pair_hbitmaps, temp_file_names);
}

void CTrackMatchingDialog::process_download_art_paths_done(pfc::string8 callback_release_id,
	std::shared_ptr<std::vector<std::pair<pfc::string8, bit_array_bittable>>> vres,
	pfc::array_t<GUID> my_album_art_ids) {
	if (m_tag_writer->GetRelease()->id != callback_release_id || get_mode() != lsmode::art) {
		return;
	}

	bit_array_bittable saved_mask(my_album_art_ids.get_count());

	for (const auto& done_walk : *vres) {
		bit_array_bittable saved_mask_walk = done_walk.second;
		size_t true_pos = saved_mask_walk.find_first(true, 0, saved_mask_walk.size());
		while (true_pos < saved_mask_walk.size()) {
			saved_mask.set(true_pos, true);
			true_pos = saved_mask_walk.find_first(true, true_pos + 1, saved_mask_walk.size());
		}
	}

	bit_array_bittable refresh_mask(album_art_ids::num_types());
	bit_array_bittable refresh_mask_types(album_art_ids::num_types());

	size_t img_lv_ndx;
	size_t img_type;

	for (size_t i = 0; i < saved_mask.size(); i++) {

		if (!saved_mask.get(i))
			continue;

		size_t dc_art_ids_size = m_coord.GetDiscogsArtRowLvSize();

		for (size_t walk = 0; walk < dc_art_ids_size; walk++) {
			var_it_t out;
			size_t ndx_v = m_coord.Get_V_LvRow(lsmode::art, true, walk, out);
			getimages_it img_it = std::get<2>(*out).second;

			ndx_image_t ndx_image_file = img_it->first;
			img_type = ndx_image_file.first;
			if (ndx_v == i) {

				img_lv_ndx = walk;

				getimages_file_it file_it;
				size_t ndx_vfile = m_coord.GetLvFileArtRow(img_lv_ndx, file_it);
				if (ndx_vfile != pfc_infinite) {
					ndx_image_file_t ndx_image_file = file_it->first;
					size_t img_ndx = ndx_image_file.first;
					// One request is dispatched per distinct file-art index.
					// Count only its first occurrence or duplicate rows leave
					// unmatched pending completions and hide the dialog.
					if (!refresh_mask.get(img_ndx)) {
						refresh_mask.set(img_ndx, true);
						refresh_mask_types.set(img_ndx, img_type == 2);
					}
				}
			}
		}
	}

    // Each admitted local slot owns one completion reservation.
    const auto owner = preview_owner_ticket();
    const HWND window = m_hWnd;

	size_t true_pos = refresh_mask.find_first(true, 0, refresh_mask.size());
	while (true_pos < refresh_mask.size()) {
        if (owner.expired() || !preview_window_current(owner, window)) break;

		//note: dlg owns these processes
		request_file_preview(true_pos, refresh_mask_types.get(true_pos), true);
		true_pos = refresh_mask.find_first(true, true_pos + 1, refresh_mask.size());
	}
}

LRESULT CTrackMatchingDialog::OnColorStatic(UINT /*uMsg*/, WPARAM wParam, LPARAM lParam, BOOL& /*bHandled*/) {

	if ((HWND)lParam == uGetDlgItem(IDC_STATIC_MATCH_TRACKS_MSG)) {

		pfc::string8 match_msg;
		uGetDlgItemText(m_hWnd, IDC_STATIC_MATCH_TRACKS_MSG, match_msg);

		if (!(stricmp_utf8_partial(match_msg, match_failed) 
			&& stricmp_utf8_partial(match_msg, match_assumed)
			&& stricmp_utf8_partial(match_msg, match_manual))) {

			SetBkMode((HDC)wParam, GetSysColor(COLOR_3DFACE));
			SetTextColor((HDC)wParam, RGB(255, 0, 0));
			return (LRESULT)GetSysColorBrush(COLOR_3DFACE);
		}
		else {
			return FALSE;
		}
	}
	else {
		return FALSE;
	}
}
pfc::string8 CTrackMatchingDialog::review_pair_message(size_t row) {
    if (!m_tag_writer || row >= m_coord.GetDiscogsTrackUiLvSize() ||
        row >= m_coord.GetFileTrackUiLvSize())
        return "Select one row with both a Discogs track and a local file.";
    track_it remote;
    file_it local;
    const size_t remote_index = m_coord.GetDiscogsTrackUiAtLvPos(row, remote);
    const size_t file_index = m_coord.GetFileTrackUiAtLvPos(row, local);
    if (remote_index == pfc_infinite || file_index == pfc_infinite)
        return "The displayed pair is no longer available. Review the current track lists.";
    return m_tag_writer->describe_match_review(file_index, remote->second.disc, remote->second.track);
}

pfc::string8 CTrackMatchingDialog::review_all_message(bool ambiguous) {
    using namespace discogger_match_review;
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->track_matching_dialog == this &&
            ::IsWindow(m_hWnd) && m_tag_writer == writer;
    };
    if (!live() || !writer || !writer->m_finfo_manager)
        return "Track matching overview unavailable. Review the current track lists.";
    const auto release = writer->GetRelease();
    if (!release) return "Track matching overview unavailable. Review the current release.";
    const size_t remote = m_coord.GetDiscogsTrackUiLvSize();
    const size_t local = m_coord.GetFileTrackUiLvSize();
    if ((std::max)(remote, local) > row_limit) return too_large(remote, local).c_str();
    std::vector<Row> visible;
    visible.reserve((std::max)(remote, local));
    for (size_t i = 0; i < (std::max)(remote, local); ++i) {
        if (!live()) return "Track matching overview unavailable. The displayed rows changed.";
        Row row;
        bool remote_valid = i >= remote, local_valid = i >= local;
        if (i < remote) {
            track_it found;
            const size_t r = m_coord.GetDiscogsTrackUiAtLvPos(i, found);
            if (!live()) return "Track matching overview unavailable. The displayed rows changed.";
            if (discogger_matching::valid_presenter_row(r)) {
                const int disc = found->second.disc, track = found->second.track;
                if (disc >= 0 && track >= 0 && static_cast<size_t>(disc) < release->discs.get_count() &&
                    release->discs[disc] && static_cast<size_t>(track) < release->discs[disc]->tracks.get_count() &&
                    release->discs[disc]->tracks[track]) {
                    row.disc = disc;row.track = track;remote_valid = true;
                }
            }
        }
        if (i < local) {
            file_it found;
            const size_t f = m_coord.GetFileTrackUiAtLvPos(i, found);
            if (!live()) return "Track matching overview unavailable. The displayed rows changed.";
            if (discogger_matching::valid_presenter_row(f) &&
                f < writer->m_finfo_manager->items.get_count() && writer->m_finfo_manager->items[f]) {
                row.file = f;local_valid = true;
            }
        }
        if (remote_valid && local_valid) {
            if (i >= remote) row.kind = Kind::missing_remote;
            else if (i >= local) row.kind = Kind::missing_local;
            else {
                row.kind = Kind::paired;
                row.basis = writer->review_basis_for_pair(row.file, static_cast<int>(row.disc), static_cast<int>(row.track));
            }
        }
        visible.push_back(row);
    }
    if (!live() || m_coord.GetDiscogsTrackUiLvSize() != remote || m_coord.GetFileTrackUiLvSize() != local)
        return "Track matching overview unavailable. The displayed rows changed.";
    return overview(remote, local, visible, ambiguous).c_str();
}

LRESULT CTrackMatchingDialog::OnButtonMatchReview(WORD, WORD, HWND, BOOL&) {
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const HWND window = m_hWnd;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->track_matching_dialog == this &&
            ::IsWindow(window) && m_hWnd == window && m_tag_writer == writer;
    };
    if (!live() || get_mode() != lsmode::tracks_ui || !is_enabled()) return TRUE;
    const size_t remote = m_idc_list.GetSingleSel();
    const size_t local = m_ifile_list.GetSingleSel();
    const auto scope = discogger_match_review::review_scope(m_idc_list.GetSelectedCount(),
        m_ifile_list.GetSelectedCount(), remote, local, pfc_infinite);
    if (!live()) return TRUE;
    const auto message = scope.pair ? review_pair_message(scope.row) : review_all_message(scope.ambiguous_selection);
    if (!live()) return TRUE;
    CMatchReviewDialog view(message);
    // Fallback preserves readable evidence only for the original live owner.
    if (view.DoModal(window) == -1 && live())
        uMessageBox(window, message.c_str(), "Review track match", MB_OK | MB_ICONINFORMATION);
    return TRUE;
}

bool CTrackMatchingDialog::generate_track_mappings(track_mappings_list_type &track_mappings) {
	// Never leave previously approved or partially constructed mappings after
	// a failed visible-row lookup. A deliberately shorter local list is valid.
	track_mappings.force_reset();
	track_mappings_list_type planned;
	const size_t count_d = m_coord.GetDiscogsTrackUiLvSize();
	const size_t count_f = m_coord.GetFileTrackUiLvSize();

	for (size_t i = 0; i < count_d; i++) {
		track_it track_match;
		const size_t res = m_coord.GetDiscogsTrackUiAtLvPos(i, track_match);
		if (!discogger_matching::valid_presenter_row(res)) return false;
		const file_match_nfo match_nfo = track_match->second;
		int file_index = -1;
		int dc_track_index = match_nfo.track;
		int dc_disc_index = match_nfo.disc;
		if (i >= count_f) {
			dc_track_index = -1;
			dc_disc_index = -1;
		} else {
			file_it file_match;
			const size_t orig_file_index = m_coord.GetFileTrackUiAtLvPos(i, file_match);
			if (!discogger_matching::valid_presenter_row(orig_file_index)) return false;
			file_index = discogger_matching::mapping_file_index(i, count_f, orig_file_index, pfc_infinite);
			if (file_index == -1) return false;
		}
		track_mapping track;
		track.enabled = (file_index != -1 && dc_track_index != -1 && dc_disc_index != -1);
		track.discogs_disc = dc_disc_index;
		track.discogs_track = dc_track_index;
		track.file_index = file_index;
		planned.append_single(track);
	}
	track_mappings = std::move(planned);
	return true;
}
LRESULT CTrackMatchingDialog::OnButtonBack(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
    if (discogger_ui::workspace_transition_active()) return TRUE;
    const auto owner = preview_owner_ticket();
    const auto window = m_hWnd;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->track_matching_dialog == this &&
            ::IsWindow(window) && m_hWnd == window;
    };
    if (!live()) return TRUE;
    m_idc_list.TooltipRemove();
    if (!live()) return TRUE;
    m_ifile_list.TooltipRemove();
    if (!live()) return TRUE;
    m_ida_list.TooltipRemove();
    if (!live()) return TRUE;
    m_ifa_list.TooltipRemove();
    if (!live()) return TRUE;
    cfg_dialog_position_track_matching_dlg.RemoveWindow(window);
    if (live()) go_back();
    return TRUE;
}

bool CTrackMatchingDialog::generate_artwork_guids(pfc::array_t<GUID> &my_album_art_ids, bool want_file_match) {

	//conf

	if (m_coord.GetDiscogsArtRowLvSize() && m_coord.GetFileArtRowLvSize()) {

		bool bfile_match = CONF_MULTI_ARTWORK.file_match;
		CONF_MULTI_ARTWORK = *m_coord.GetUartwork();
		CONF_MULTI_ARTWORK.file_match = bfile_match;
	}
	else {

		if (want_file_match) return false;

		bool bfile_match = CONF_MULTI_ARTWORK.file_match;
		CONF_MULTI_ARTWORK = multi_uartwork(CONF, m_tag_writer->GetRelease());
		CONF_MULTI_ARTWORK.file_match = bfile_match;
	}

	//guids

	if (want_file_match) {

		if (m_coord.GetDiscogsArtRowLvSize() && m_coord.GetFileArtRowLvSize()) {

			CONF_ARTWORK_GUIDS = *m_coord.GetUartwork_GUIDS();

			my_album_art_ids = pfc::array_t<GUID>();
			my_album_art_ids.resize(m_tag_writer->GetArtCount());

			GUID last_guid = { 0,0,0,0 };
			pfc::fill_array_t(my_album_art_ids, last_guid);

			getimages_file_it getimgfile_it;
			getimages_it getimg_it;

			size_t walk_file = 0;
			size_t dc_skipped = 0;

			auto csrcfiles = m_coord.GetDiscogsArtRowLvSize();
			auto ctargetfiles = m_coord.GetFileArtRowLvSize();
			for (size_t walk = 0; walk < ctargetfiles && walk < csrcfiles; walk++) {

				var_it_t out;
				size_t ndx_discogs_img = m_coord.Get_V_LvRow(lsmode::art, true, walk, out);

				if (ndx_discogs_img == pfc_infinite) break;

				getimg_it = std::get<2>(*out).second;
				art_src art_source = (art_src)getimg_it->first.first;
				lv_art_param this_lv_param(ndx_discogs_img, art_source);
				bool dc_isalbum = this_lv_param.is_album();
				size_t att_pos = dc_isalbum ? ndx_discogs_img : ndx_discogs_img - m_tag_writer->GetArtCount(art_src::alb);
				af att = dc_isalbum ? af::alb_sd : af::art_sd;
				bool b_woe_flag = CONF_MULTI_ARTWORK.getflag(att, att_pos);
				att = dc_isalbum ? af::alb_ovr : af::art_ovr;
				b_woe_flag |= CONF_MULTI_ARTWORK.getflag(att, att_pos);
				att = dc_isalbum ? af::alb_emb : af::art_emb;
				b_woe_flag |= CONF_MULTI_ARTWORK.getflag(att, att_pos);

				if (!b_woe_flag) {
					++dc_skipped;
					continue;
				}

				size_t ndx_file_img = m_coord.Get_V_LvRow(lsmode::art, false, walk_file + dc_skipped, out);

				if (ndx_file_img != pfc_infinite) {

					getimgfile_it = std::get<3>(*out).second;

					GUID imgfileguid = getimgfile_it->first.second;
					bool btype = false;
					for (size_t i = 0; i < album_art_ids::num_types(); i++) {
						if (album_art_ids::query_type(i) == imgfileguid) {
							btype = true;
							break;
						}
					}

					if (!btype) {
						for (size_t i = 0; i < template_art_ids::num_types(); i++) {
							if (template_art_ids::query_type(i) == imgfileguid) {
								btype = true;
								break;
							}
						}
					}
					if (btype) {
						my_album_art_ids[ndx_discogs_img] = imgfileguid;
						last_guid = imgfileguid;
					}
				}
				else {
					if (last_guid != GUID({ 0,0,0,0 }))
						my_album_art_ids[ndx_discogs_img] = last_guid;
					else
						my_album_art_ids[ndx_discogs_img] = dc_isalbum ? album_art_ids::cover_front : album_art_ids::artist;
				}
				++walk_file;
			}
		}
		else {
			return false;
		}
	}
	else {

		size_t calbum_art = m_tag_writer->GetArtCount(art_src::alb);
		size_t cartist_art = 0;

		for (auto wra : m_tag_writer->GetRelease()->artists) {
			cartist_art += discogger_ui::artist_artwork_count(wra);
		}
		if ((calbum_art + cartist_art) > 0) {
			my_album_art_ids.resize(m_tag_writer->GetArtCount());
		}

		static const GUID undef_guid = { 0xCDCDCDCD, 0xCDCD, 0xCDCD, { 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD } };

		pfc::fill_array_t(my_album_art_ids, undef_guid);

		if (calbum_art) {
			my_album_art_ids[0] = album_art_ids::cover_front;
		}

		if (cartist_art) {
			my_album_art_ids[calbum_art] = album_art_ids::artist; //may be 0 for no album artwork releases
		}
	}
	return true;
}
LRESULT CTrackMatchingDialog::OnButtonWriteArtwork(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	bool b_user_skip_artwork = IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK);
	if (CONF_MULTI_ARTWORK.isEmpty()) return TRUE;

	pfc::array_t<GUID> my_album_art_ids;
	bool bfile_match = CONF_MULTI_ARTWORK.file_match;

	if (!generate_artwork_guids(my_album_art_ids, bfile_match)) {
		return false;
	}

	//write art
	service_ptr_t<download_art_paths_task> task_ids =
		new service_impl_t<download_art_paths_task>(this, m_tag_writer->GetRelease()->id,
			m_tag_writer->m_finfo_manager->items,	my_album_art_ids, false, bfile_match);

	task_ids->start();

	init_track_matching_dialog();

	return TRUE;
}

LRESULT CTrackMatchingDialog::OnButtonPreviewTags(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
#ifdef SIM_VA_MA_BETA
	if (m_conf.find_release_dlg_flags & CFindReleaseDialog::FLG_VA_AS_MA) {
		log_msg("Preview tags is disabled while option 'Config->Artwork->Include all artists credited' is enabled");
		return TRUE;
	}
#endif
    if (!is_enabled() || !m_tag_writer || !m_tag_writer->GetRelease()) return TRUE;
    service_ptr_t<generate_tags_task> task = new service_impl_t<generate_tags_task>(this, m_tag_writer, true);
    if (!task->reserve_for_preparation()) {
        log_msg("Tag generation is busy or this matching window is no longer current. Review and retry.");
        return TRUE;
    }
	auto user_wants_skip = HIWORD(m_conf.album_art_skip_default_cust);

	bool b_user_skip_artwork = IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK) == BST_CHECKED;
	if (b_user_skip_artwork)  user_wants_skip |= ARTSAVE_SKIP_USER_FLAG;
	else user_wants_skip &= ~(ARTSAVE_SKIP_USER_FLAG);

	m_conf.album_art_skip_default_cust = MAKELPARAM(LOWORD(m_conf.album_art_skip_default_cust), user_wants_skip);
	bool save_artwork = m_conf.save_album_art || m_conf.save_artist_art || m_conf.embed_album_art || m_conf.embed_artist_art;
	if (!b_user_skip_artwork && save_artwork) {
		bool bfile_match = CONF_MULTI_ARTWORK.file_match;

		if (!generate_artwork_guids(CONF_ARTWORK_GUIDS, bfile_match)) {
			return FALSE;
		}
	}
	if (!generate_track_mappings(m_tag_writer->m_track_mappings)) {
        task->cancel_preparation();
		uMessageBox(m_hWnd, "A track row is no longer available. Review or reopen the track lists before continuing.", "Track matching", MB_OK | MB_ICONWARNING);
		return TRUE;
	}
	pushcfg();

	try {
		task->start();
	}
	catch (locked_task_exception e)
	{
		log_msg(e.what());
	}
	return TRUE;
}

LRESULT CTrackMatchingDialog::OnButtonWriteTags(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
    // Only this explicit command may request a direct submission.
    if (!is_enabled() || !m_tag_writer || !m_tag_writer->GetRelease()) return TRUE;
    if (m_tag_writer->PreviewReloadRequired()) {
        uSetDlgItemText(m_hWnd, IDC_STATIC_MATCH_TRACKS_MSG, "Review required - use Preview to reload physical tags.");
        return TRUE;
    }
#ifdef SIM_VA_MA_BETA
	if (m_conf.find_release_dlg_flags & CFindReleaseDialog::FLG_VA_AS_MA) {
		//log
		log_msg("Write tags is disabled while option 'Config->Artwork->Include all artists credited' is enabled");
		return TRUE;
	}
#endif
    if (!is_enabled() || !m_tag_writer || !m_tag_writer->GetRelease()) return TRUE;
    service_ptr_t<generate_tags_task> task = new service_impl_t<generate_tags_task>(this, m_tag_writer, false);
    if (!task->reserve_for_preparation()) {
        log_msg("Tag generation is busy or this matching window is no longer current. Review and retry.");
        return TRUE;
    }
	bool save_artwork = m_conf.save_album_art || m_conf.save_artist_art || m_conf.embed_album_art || m_conf.embed_artist_art;

	auto user_wants_skip = HIWORD(m_conf.album_art_skip_default_cust);

	bool b_user_skip_artwork = IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK) == BST_CHECKED;
	if (b_user_skip_artwork)  user_wants_skip |= ARTSAVE_SKIP_USER_FLAG;
	else user_wants_skip &= ~(ARTSAVE_SKIP_USER_FLAG);

	m_conf.album_art_skip_default_cust = MAKELPARAM(LOWORD(m_conf.album_art_skip_default_cust), user_wants_skip);

	if (!b_user_skip_artwork && save_artwork) {
		bool bfile_match = CONF_MULTI_ARTWORK.file_match;
		if (!generate_artwork_guids(CONF_ARTWORK_GUIDS, bfile_match)) {
			return FALSE;
		}
	}

	if (!generate_track_mappings(m_tag_writer->m_track_mappings)) {
        task->cancel_preparation();
		uMessageBox(m_hWnd, "A track row is no longer available. Review or reopen the track lists before continuing.", "Track matching", MB_OK | MB_ICONWARNING);
		return TRUE;
	}

    // Bind the command to the living dialog, complete visible pairing and
    // saved rules. Re-read all of them after generation and modal callbacks.
    const auto owner = preview_owner_ticket();
    const auto window = m_hWnd;
    const auto writer = m_tag_writer;
    const auto live = [this, owner, window, writer]() {
        return !owner.expired() && g_discogs && g_discogs->track_matching_dialog == this &&
            ::IsWindow(window) && m_hWnd == window && m_tag_writer == writer;
    };
    const auto rules = []() {
        std::vector<std::string> values{
            std::to_string(CONF.tag_save_flags), std::to_string(CONF.remove_other_tags),
            CONF.raw_remove_exclude_tags.c_str(), CONF.multivalue_fields.c_str(),
            std::to_string(CONF.awt_get_alt_mode()), std::to_string(CONF.replace_ANVs),
            std::to_string(CONF.save_album_art), std::to_string(CONF.save_artist_art),
            std::to_string(CONF.embed_album_art), std::to_string(CONF.embed_artist_art),
            std::to_string(CONF.album_art_overwrite), std::to_string(CONF.artist_art_overwrite),
            CONF.album_art_directory_string.get_ptr(), CONF.album_art_filename_string.get_ptr(),
            CONF.artist_art_directory_string.get_ptr(), CONF.artist_art_filename_string.get_ptr(),
            std::to_string(CONF.album_art_fetch_all), std::to_string(CONF.artist_art_fetch_all)
        };
        for (const auto& entry : TAGS.get()) {
            values.emplace_back(entry.tag_name.c_str());
            values.emplace_back(static_cast<const char*>(entry.formatting_script));
            values.push_back(std::to_string(entry.enable_write));
            values.push_back(std::to_string(entry.enable_update));
        }
        return values;
    };
    // Commit the checkbox and other local preferences before capturing
    // their approval identity; reentry during save must not bind a new owner.
    const auto before_save_rules = rules();
    const auto before_save_skip = IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK);
    pushcfg();
    if (!live() || rules() != before_save_rules ||
        IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK) != before_save_skip) {
        task->cancel_preparation();
        return TRUE;
    }
    const auto saved = rules();
    const auto saved_artwork = capture_artwork_request();
    const auto saved_release = writer->GetRelease();
    const auto skip = IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK);
    task->direct_current = [this, live, writer, rules, saved, saved_artwork, saved_release, skip]() {
        if (!live() || writer->m_match_status != MATCH_SUCCESS || !saved_release ||
            writer->GetRelease() != saved_release ||
            !writer->m_finfo_manager || rules() != saved ||
            !same_artwork_request(*saved_artwork, *capture_artwork_request()) ||
            IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK) != skip) return false;
        const auto count = writer->m_finfo_manager->get_item_count();
        if (!count || count != m_coord.GetFileTrackUiLvSize() ||
            count != writer->GetRelease()->get_total_track_count() ||
            count != writer->m_track_mappings.get_count()) return false;
        track_mappings_list_type visible;
        if (!generate_track_mappings(visible) || visible.get_count() != count) return false;
        std::vector<bool> used(count);
        for (size_t i = 0; i < count; ++i) {
            const auto& a = visible[i];
            const auto& b = writer->m_track_mappings[i];
            if (!a.enabled || !b.enabled || a.file_index < 0 ||
                static_cast<size_t>(a.file_index) >= count || used[a.file_index] ||
                a.file_index != b.file_index || a.discogs_disc != b.discogs_disc ||
                a.discogs_track != b.discogs_track) return false;
            used[a.file_index] = true;
            const auto basis = writer->review_basis_for_pair(a.file_index,a.discogs_disc,a.discogs_track);
            if (basis == discogger_match_policy::match_basis::none ||
                basis == discogger_match_policy::match_basis::assumed_order) return false;
        }
        return live();
    };
    task->direct_status = [this, live, window](const std::string& text) {
        if (!live()) return;
        enable(true);
        if (live()) uSetDlgItemText(window, IDC_STATIC_MATCH_TRACKS_MSG, text.c_str());
    };
    // A verified physical write does not authorize closing a newly edited
    // draft in the same still-live matching window.
    const auto completion_current = task->direct_current;
    task->workflow_complete = [this, live, completion_current]() {
        if (live() && completion_current && completion_current() && live()) destroy_all();
    };
    if (!task->direct_current()) {
        task->cancel_preparation();
        task->direct_status("Direct write blocked - check the edition and track matches in Preview.");
        return TRUE;
    }
    writer->ResetMask();

	try {
		task->start();
	}
	catch (locked_task_exception e)
	{
		log_msg(e.what());
	}

	return TRUE;
}

void CTrackMatchingDialog::pushcfg() {
	bool CONF_diff_m_conf = build_current_cfg();
	if (CONF_diff_m_conf) {
		CONF.save(CConf::cfgFilter::TRACK, m_conf);
		CONF.save(CConf::cfgFilter::TRACK, m_conf, CFG_ALBUM_ART_SKIP_DEFAULT_CUST);
		CONF.load();
	}
}

inline bool CTrackMatchingDialog::build_current_cfg() {

	bool bres = false;
	const foo_conf * cfg_coord = &CONF;

	//track match columns
	if (cfg_coord->match_tracks_discogs_col1_width != m_conf.match_tracks_discogs_col1_width ||
		cfg_coord->match_tracks_discogs_col2_width != m_conf.match_tracks_discogs_col2_width ||
		//track match columns
		cfg_coord->match_tracks_files_col1_width != m_conf.match_tracks_files_col1_width ||
		cfg_coord->match_tracks_files_col2_width != m_conf.match_tracks_files_col2_width ||
		//styles
		cfg_coord->match_tracks_discogs_style != m_conf.match_tracks_discogs_style ||
		cfg_coord->match_tracks_files_style != m_conf.match_tracks_files_style) {

		bres |= true;
	}

	//artwork image columns
	if (cfg_coord->match_discogs_artwork_ra_width != m_conf.match_discogs_artwork_ra_width ||
		cfg_coord->match_discogs_artwork_type_width != m_conf.match_discogs_artwork_type_width ||
		cfg_coord->match_discogs_artwork_dim_width != m_conf.match_discogs_artwork_dim_width ||
		cfg_coord->match_discogs_artwork_save_width != m_conf.match_discogs_artwork_save_width ||
		cfg_coord->match_discogs_artwork_ovr_width != m_conf.match_discogs_artwork_ovr_width ||
		cfg_coord->match_discogs_artwork_embed_width != m_conf.match_discogs_artwork_embed_width ||
		cfg_coord->match_discogs_artwork_index_width != m_conf.match_discogs_artwork_index_width ||
		//artwork file columns
		cfg_coord->match_file_artwork_name_width != m_conf.match_file_artwork_name_width ||
		cfg_coord->match_file_artwork_dim_width != m_conf.match_file_artwork_dim_width ||
		cfg_coord->match_file_artwork_size_width != m_conf.match_file_artwork_size_width ||
		cfg_coord->match_file_artwork_index_width != m_conf.match_file_artwork_index_width ||
		//styles
		//todo: depri
		cfg_coord->match_discogs_artwork_art_style != m_conf.match_discogs_artwork_art_style ||
		cfg_coord->match_file_artworks_art_style != m_conf.match_file_artworks_art_style) {
		//..
		bres |= true;
	}

	//skip artwork
	int skip_art = 0;

	//IDC_CHK_SKIP_ARTWORK
	auto checkstate = m_tristate.GetState();
	if (checkstate == BST_INDETERMINATE)
	{
		skip_art |= BST_INDETERMINATE;
	}
	else if (checkstate == BST_CHECKED) {

		skip_art |= ARTSAVE_SKIP_USER_FLAG;
	}
	m_conf.album_art_skip_default_cust = (int)MAKELPARAM(LOWORD(m_conf.album_art_skip_default_cust), skip_art);

	if (cfg_coord->album_art_skip_default_cust != m_conf.album_art_skip_default_cust) {
		bres |= true;
	}

	return bres;
}

void CTrackMatchingDialog::set_tristate(bool btri, UINT state, bool enabled) {
	if (btri) m_tristate.SetTristate(BST_INDETERMINATE, BST_INDETERMINATE);
	m_tristate.Init(state, enabled);
}

void CTrackMatchingDialog::LibUIAsTrackList(bool toTrackFile) {

	// match control size, libUI control into match owner data control view

	CRect rc_dcList;
	CRect rc_fileList;
	CRect rc_UI_dcList;
	CRect rc_UI_fileList;

	if (toTrackFile) {

		::GetWindowRect(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), &rc_dcList);
		::GetWindowRect(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), &rc_fileList);

		ScreenToClient(&rc_dcList);
		::SetWindowPos(uGetDlgItem(IDC_UI_LIST_DISCOGS), HWND_TOP, rc_dcList.left, rc_dcList.top,
			rc_dcList.Width(), rc_dcList.Height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
		ScreenToClient(&rc_fileList);
		::SetWindowPos(uGetDlgItem(IDC_UI_LIST_FILES), HWND_TOP, rc_fileList.left, rc_fileList.top,
			rc_fileList.Width(), rc_fileList.Height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
	}
	else {
		int art_app_flag = LOWORD(m_conf.album_art_skip_default_cust);
		::GetWindowRect(uGetDlgItem(IDC_UI_LIST_DISCOGS), &rc_UI_dcList);
		::GetWindowRect(uGetDlgItem(IDC_UI_LIST_FILES), &rc_UI_fileList);

		CRect rc_dcList;
		::GetWindowRect(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), &rc_dcList);
		CRect rc_fileList;
		::GetWindowRect(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), &rc_fileList);

		ScreenToClient(&rc_UI_dcList);
		::SetWindowPos(uGetDlgItem(IDC_UI_DC_ARTWORK_LIST), HWND_TOP, rc_UI_dcList.left, rc_UI_dcList.top,
			rc_UI_dcList.Width(), rc_UI_dcList.Height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
		ScreenToClient(&rc_UI_fileList);
		::SetWindowPos(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), HWND_TOP, rc_UI_fileList.left, rc_UI_fileList.top,
			rc_UI_fileList.Width(), rc_UI_fileList.Height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
	}
}

#ifdef SIM_VA_MA_BETA
void CTrackMatchingDialog::GlobalReset_VA_AS_MA() {
	CONF.find_release_dlg_flags &= ~CFindReleaseDialog::FLG_VA_AS_MA;
	CONF.save(CConf::cfgFilter::CONF, CONF, CFG_FIND_RELEASE_DIALOG_FLAG);
	g_clear_va_ma_releases();
	if (g_discogs->configuration_dialog) {
		SendMessage(g_discogs->configuration_dialog->m_hWnd, WM_CUSTOM_VA_AS_MA_RESET, 0, FALSE/*state*/);
	}
}

void CTrackMatchingDialog::enable_VA_AS_MA(bool is_enabled) {

	if (!is_enabled) {
		return;
	}

	HWND hwnd = GetDlgItem(IDC_BTN_PREVIEW_TAGS);
	::uEnableWindow(hwnd, !is_enabled);
	hwnd = GetDlgItem(IDC_BTN_WRITE_TAGS);
	::uEnableWindow(hwnd, !is_enabled);
	hwnd = GetDlgItem(IDC_CHK_SKIP_ARTWORK);
	::uEnableWindow(hwnd, !is_enabled);
}
#endif

size_t CTrackMatchingDialog::get_art_perm_selection(HWND hwndList, bool flagselected, const size_t max_items, pfc::array_t<t_uint8>& outmask, bit_array_bittable& are_albums) {

	auto p_uilist = GetUIListByWnd(hwndList);
	size_t selcount = 0;
	pfc::array_t<t_uint8> perm_selection;
	perm_selection.resize(outmask.size());

	for (size_t i = 0; i < outmask.size(); i++) {

		lv_art_param lv_param(i, m_coord.GetSourceTypeAtPos(i));
		are_albums.set(i, lv_param.is_album());

		getimages_it imginfo;

		var_it_t out;
		size_t ndxpos = m_coord.Get_V_LvRow(lsmode::art, true, i, out);
		imginfo = std::get<2>(*out).second;
		if (p_uilist->IsItemSelected(i)) {
			perm_selection[i] = static_cast<t_uint8>(ndxpos);
			selcount++;
		}
		else {
			if (flagselected) perm_selection[i] = static_cast<t_uint8>(max_items);
		}
	}
	for (size_t i = 0; i < outmask.size(); i++) {
		outmask[i] = perm_selection[i];
	}
	return selcount;
}

void CTrackMatchingDialog::context_menu_art_attrib_switch(HWND wnd, af att_album, af att_art, UINT att_id, bool mixattr) {

	multi_uartwork* multi_uart = m_coord.GetUartwork();
	auto uilist = GetUIListByWnd(wnd);
	size_t citems = uilist->GetItemCount();
	pfc::array_t<t_uint8> perm_selection;
	perm_selection.resize(citems);
	bit_array_bittable are_albums(citems);

	const size_t max_items = m_tag_writer->GetArtCount();
	const t_uint8 cAlbumArt = static_cast<t_uint8>(m_tag_writer->GetArtCount(art_src::alb));

	size_t perm_csel = get_art_perm_selection(wnd, true, max_items, perm_selection, are_albums);

	for (size_t i = 0; i < citems && perm_csel; i++) {

		//selected items are flagged with citems value
		bool bselected = perm_selection[i] != max_items; 

		if (bselected) {

			t_uint8 dc_ndx = perm_selection[i];

			af att = are_albums.get(i) ? att_album : att_art;
			dc_ndx = are_albums.get(i) ? dc_ndx : dc_ndx - cAlbumArt;

			bool val = mixattr ? false : !multi_uart->getflag(att, dc_ndx);
			multi_uart->setflag(att, dc_ndx, val);

			perm_csel--;

			uilist->ReloadItem(i);
		}
	}
	init_track_matching_dialog();
}

bool CTrackMatchingDialog::context_menu_form(HWND wnd, LPARAM lParamPos) {

	bool bvk_apps = lParamPos == -1;

	CListControlOwnerData* p_uilist = GetUIListByWnd(wnd);
	CPoint point;
	if (p_uilist) {
		point = p_uilist->GetContextMenuPoint(lParamPos);
	}
	else {
		if (bvk_apps) {
			CRect rect;
			CWindow(wnd).GetWindowRect(&rect);
			point = rect.CenterPoint();
		}
		else {
			point.x = GET_X_LPARAM(lParamPos);
			point.y = GET_Y_LPARAM(lParamPos);
		}
	}

    if (!m_tag_writer || !m_tag_writer->m_finfo_manager) return false;
    const auto tw_release = m_tag_writer->GetRelease();
    if (!tw_release) return false;
    const auto summary = matching_local_release_summary(m_tag_writer->m_finfo_manager->items);
    const auto release_key = discogger_search::canonical_release_id(tw_release->id.c_str());
    const auto master_key = discogger_search::canonical_release_id(tw_release->master_id.c_str());
    pfc::string8 discogs_release_id(release_key.c_str());
    pfc::string8 master_release_id(master_key.c_str());
    pfc::string8 artist_id;
    std::vector<std::pair<std::string, std::string>> vartists;
    // Do not dereference a missing artist or offer a malformed/zero ID.
    // The primary link remains the first credited artist, if valid.
    for (size_t i = 0; i < tw_release->artists.get_count(); ++i) {
        const auto& credit = tw_release->artists[i];
        if (!credit || !credit->full_artist) continue;
        const auto id = discogger_search::canonical_release_id(credit->full_artist->id.c_str());
        if (id.empty()) continue;
        if (!i) artist_id = id.c_str();
        if (vartists.size() < matching_artist_menu_limit &&
            std::none_of(vartists.begin(), vartists.end(), [&](const auto& entry) { return entry.first == id; }))
            vartists.emplace_back(id, credit->full_artist->name.c_str());
    }
    const bool is_multiartist = vartists.size() > 1 ||
        (artist_id.is_empty() && !vartists.empty());

#ifdef SIM_VA_MA_BETA
	bool bva_as_ma = m_conf.find_release_dlg_flags & CFindReleaseDialog::FLG_VA_AS_MA;
#else
	bool bva_as_ma = false;
#endif

	bool hasRelease = discogs_release_id.get_length();
	bool hasMasterRelease = master_release_id.get_length();
	bool hasArtist = artist_id.get_length();

    pfc::string8 discogs_release_info("Discogs Release Id: ");
    discogs_release_info << (hasRelease ? discogs_release_id.c_str() : "unknown");
    const pfc::string8 local_release_info(summary.caption().c_str());

	bit_array_bittable mixedvals;

	try {

        matching_menu_owner menu_owner{CreatePopupMenu()};
        HMENU menu = menu_owner.value;
        if (!menu) return false;

		uAppendMenu(menu, MF_STRING | (!is_enabled() ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_BACK, "&Back");
		uAppendMenu(menu, MF_STRING | (!is_enabled() || bva_as_ma ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_PREVIEW, "&Preview");
		uAppendMenu(menu, MF_SEPARATOR, 0, 0);

		uAppendMenu(menu, MF_STRING | (!is_enabled() ? MF_DISABLED | MF_GRAYED : 0) | (get_mode() == lsmode::default_mode ? MF_UNCHECKED : MF_CHECKED),
			ID_ART_TOOGLE_TRACK_ART_MODES, "&manage artwork");

		uAppendMenu(menu, MF_SEPARATOR, 0, 0);

		uAppendMenu(menu, MF_STRING | MF_DISABLED | MF_GRAYED, ID_URL_DC_INFO , discogs_release_info);

        uAppendMenu(menu, MF_STRING | MF_DISABLED | MF_GRAYED, ID_URL_LC_INFO, local_release_info);

		uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		uAppendMenu(menu, MF_STRING | (!hasRelease ? MF_DISABLED | MF_GRAYED : 0), ID_URL_RELEASE , "Web &release page");
		uAppendMenu(menu, MF_STRING | (!hasMasterRelease ? MF_DISABLED | MF_GRAYED : 0), ID_URL_MASTER_RELEASE , "Web mas&ter release page");
		uAppendMenu(menu, MF_STRING | (!hasArtist ? MF_DISABLED | MF_GRAYED | MF_GRAYED : 0), ID_URL_ARTIST , "Web &artist page");
		if (is_multiartist) {
            matching_menu_owner submenu{CreatePopupMenu()};
            if (!submenu.value) return false;
            for (size_t i = 0; i < vartists.size(); ++i)
                uAppendMenu(submenu.value, MF_STRING, ID_URL_ARTISTS + i, vartists[i].second.c_str());
            MENUITEMINFO info = {};
            TCHAR title[] = _T("Web release artist&s page");
            info.cbSize = sizeof(info);
            info.fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
            info.hSubMenu = submenu.value;
            info.dwTypeData = title;
            info.wID = ID_URL_ARTISTS_HEADER;
            if (!InsertMenuItem(menu, static_cast<UINT>(GetMenuItemCount(menu)), TRUE, &info))
                return false;
            submenu.value = nullptr; // Ownership transferred to the parent.
		}
		if (!(CONF.skip_mng_flag & SkipMng::BRAINZ_ID_FETCH)) {
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			bool hasMib_Release = m_musicbrainz_mibs.release.get_length();
			bool hasMib_ReleaseGroup = m_musicbrainz_mibs.release_group.get_length();
			bool hasMib_CoverArt = m_musicbrainz_mibs.coverart;
			bool hasMib_Artist = m_musicbrainz_mibs.artist.get_length();
            uAppendMenu(menu, MF_STRING, ID_URL_MB_LOAD, "Load MusicBrainz links");
			uAppendMenu(menu, MF_STRING | (!hasMib_Release ? MF_DISABLED | MF_GRAYED : 0), ID_URL_MB_REL, "Web MusicBrainz re&lease page");
			uAppendMenu(menu, MF_STRING | (!hasMib_ReleaseGroup ? MF_DISABLED | MF_GRAYED : 0), ID_URL_MB_RELGRP, "Web MusicBrainz release-&group page");
			uAppendMenu(menu, MF_STRING | (!hasMib_CoverArt ? MF_DISABLED | MF_GRAYED : 0), ID_URL_MB_COVERS, "Web MusicBrainz co&verart page");
			uAppendMenu(menu, MF_STRING | (!hasMib_Artist ? MF_DISABLED | MF_GRAYED : 0), ID_URL_MB_ARTIST, "Web MusicBrainz &artist page");
		}

		uAppendMenu(menu, MF_SEPARATOR, 0, 0);

		if (get_mode() != lsmode::default_mode) {

			uAppendMenu(menu, MF_STRING | (!is_enabled() ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_WRITE_ARTWORK, "Save artw&ork");
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		}

		uAppendMenu(menu, MF_STRING | (!is_enabled() || bva_as_ma ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_WRITE_TAGS, "&Write tags");

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
        if (m_test_context_menu_inspect) {
            m_test_context_menu_inspect(menu);
            return true; // Never dispatch commands or open a browser in QA.
        }
#endif
        int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, point.x, point.y, 0, m_hWnd, 0);
        DestroyMenu(menu);
        menu_owner.value = nullptr;
		pfc::string8 url;

		switch (cmd)
		{
		case ID_URL_RELEASE:
		{
            if (hasRelease) url << "https://www.discogs.com/release/" << discogs_release_id;
			break;
		}
		case ID_URL_MASTER_RELEASE: {
            if (hasMasterRelease) url << "https://www.discogs.com/master/" << master_release_id;
			break;
		}
		case ID_URL_ARTIST: {
            if (hasArtist) url << "https://www.discogs.com/artist/" << artist_id;
			break;
		}
        case ID_URL_MB_LOAD: {
            request_musicbrainz_links();
            break;
        }
		case ID_URL_MB_REL: {
			url << "https://musicbrainz.org/release/" << m_musicbrainz_mibs.release;
			break;
		}
		case ID_URL_MB_RELGRP: {
			url << "https://musicbrainz.org/release-group/" << m_musicbrainz_mibs.release_group;
			break;
		}
		case ID_URL_MB_COVERS: {
			url << "https://musicbrainz.org/release/" << m_musicbrainz_mibs.release << "/cover-art";
			break;
		}
		case ID_URL_MB_ARTIST: {
			url << "https://musicbrainz.org/artist/" << m_musicbrainz_mibs.artist;
			break;
		}
		case ID_ART_TOOGLE_TRACK_ART_MODES:
			[[fallthrough]];
		case ID_PREVIEW_CMD_BACK:
			[[fallthrough]];
		case ID_PREVIEW_CMD_PREVIEW:
			[[fallthrough]];
		case ID_PREVIEW_CMD_WRITE_TAGS:
			[[fallthrough]];
		case ID_PREVIEW_CMD_WRITE_ARTWORK:
			context_menu_track_switch(NULL, point, false, cmd, pfc::bit_array_bittable(), mixedvals);
			break;
		default: {
			if (cmd >= ID_URL_ARTISTS && cmd < ID_URL_MB_REL &&
                static_cast<size_t>(cmd - ID_URL_ARTISTS) < vartists.size()) {
				pfc::string8 artist_id = vartists.at(cmd - ID_URL_ARTISTS).first.c_str();
				url << "https://www.discogs.com/artist/" << artist_id;
			}
			break;
		}
		}

		if (url.get_length()) display_url(url);
	}
    catch (...) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
        if (m_test_context_menu_inspect) throw;
#endif
        return false;
    }

	return true;
}

bool CTrackMatchingDialog::context_menu_track_show(HWND wnd, int idFrom, LPARAM lParamPos) {
	CListControlOwnerData* p_uilist = GetUIListByWnd(wnd);
    if (!p_uilist) return false;

	CPoint point = p_uilist->GetContextMenuPoint(lParamPos);

	if (lParamPos == -1) {
		if (p_uilist) {

			::ClientToScreen(wnd, &point);
		}
	}

	bool is_uilist = p_uilist;
	bool is_files = ::GetWindowLong(wnd, GWL_ID) == IDC_UI_FILE_ARTWORK_LIST ||
		::GetWindowLong(wnd, GWL_ID) == IDC_UI_LIST_FILES;
	try {
		HMENU menu = CreatePopupMenu();

		HMENU _childmenuAlign = CreatePopupMenu();
		HMENU _childmenuTemplate = CreatePopupMenu();
		MENUITEMINFO mi_align = { 0 };
		MENUITEMINFO mi_template = { 0 };
		TCHAR align_title[] = _T("Column alignment");
		TCHAR template_title[] = _T("Templates");

		mi_align.cbSize = sizeof(MENUITEMINFO);
		mi_align.fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
		mi_align.wID = ID_SUBMENU_SELECTOR_ALIGN;
		mi_align.hSubMenu = _childmenuAlign;
		mi_align.dwTypeData = align_title;

		mi_template.cbSize = sizeof(MENUITEMINFO);
		mi_template.fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
		mi_template.wID = ID_SUBMENU_SELECTOR_TEMPLATES;
		mi_template.hSubMenu = _childmenuTemplate;
		mi_template.dwTypeData = template_title;

		bool bver = core_version_info_v2::get()->test_version(1, 6, 2, 0);

		size_t csel = is_uilist ? p_uilist->GetSelectedCount() : 0;
		size_t citems = is_uilist ? p_uilist->GetItemCount() : 0;
		bit_array_bittable selmask = is_uilist ? p_uilist->GetSelectionMask() : bit_array_bittable();
		bool bsel = selmask.find_first(true, 0, selmask.size()) != selmask.size();
#ifdef SIM_VA_MA_BETA
		bool bva_as_ma = m_conf.find_release_dlg_flags & CFindReleaseDialog::FLG_VA_AS_MA;
#else
		bool bva_as_ma = false;
#endif

		bit_array_bittable mixedvals;

		uAppendMenu(menu, MF_STRING | (!is_enabled() ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_BACK, "&Back");
		uAppendMenu(menu, MF_STRING | (!is_enabled() || bva_as_ma ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_PREVIEW, "&Preview");
		if (is_files) {
			uAppendMenu(menu, MF_STRING | (bsel && get_mode() == lsmode::art && bver? 0 : MF_DISABLED | MF_GRAYED), ID_ART_IMAGE_VIEWER, "Image Viewer\tDouble Click");
		}
		uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		uAppendMenu(menu, MF_STRING | (!is_enabled() ? MF_DISABLED | MF_GRAYED : 0) | (get_mode() == lsmode::default_mode ? MF_UNCHECKED : MF_CHECKED),
			ID_ART_TOOGLE_TRACK_ART_MODES, "&manage artwork");

		if (get_mode() == lsmode::art) {
			if (!is_files) {
				if (csel) {
					uAppendMenu(menu, MF_SEPARATOR, 0, 0);
					uAppendMenu(menu, MF_STRING, ID_ART_PREVIEW, "Thumbnail preview");
					bool check_template_requirement = m_coord.template_artwork_mode(template_art_ids::inlay_card, 0, p_uilist->GetFirstSelected(), true);
					if (csel && check_template_requirement) {
						uAppendMenu(menu, MF_SEPARATOR, 0, 0);
						// display submenu
						for (size_t walk_ids = 0; walk_ids < template_art_ids::num_types(); walk_ids++) {
							uAppendMenu(_childmenuTemplate, MF_STRING, ID_ART_TEMPLATE1 + walk_ids, template_art_ids::query_capitalized_name(walk_ids));
						}
						InsertMenuItem(menu, ID_SUBMENU_SELECTOR_TEMPLATES, true, &mi_template);
					}
				}
				//attribs

				context_menu_art_attrib_show(wnd, &menu, mixedvals);

			}
			else {
				uAppendMenu(menu, MF_SEPARATOR, 0, 0);
				uAppendMenu(menu, MF_STRING, ID_ART_RESET, "Reset");
			}
		}

		uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		uAppendMenu(menu, MF_STRING | (citems? 0 : MF_DISABLED | MF_GRAYED), ID_SELECT_ALL, "Select all");
		uAppendMenu(menu, MF_STRING | (csel? 0 : MF_DISABLED | MF_GRAYED), ID_INVERT_SELECTION, "Invert selection");
		uAppendMenu(menu, MF_STRING | (csel? 0 : MF_DISABLED | MF_GRAYED), ID_REMOVE, "Remove");
		uAppendMenu(menu, MF_STRING | (csel? 0 : MF_DISABLED | MF_GRAYED), ID_CROP, "Crop");

		if (is_uilist) {
			if ((get_mode() == lsmode::tracks_ui)) {
				uAppendMenu(menu, MF_SEPARATOR, 0, 0);
				uAppendMenu(menu, MF_STRING, ID_ROW_NUMBERS, "Show row number");
				uAppendMenu(menu, MF_STRING | (csel == 1 ? 0 : MF_DISABLED | MF_GRAYED), ID_CLIPBOARD_COPY, "Copy");
			}
			std::pair<size_t, presenter*> icol_hit = m_coord.columnHitTest(point, get_mode());
			if (icol_hit.first != pfc_infinite) {

				size_t fmt = m_coord.GetUiColumnFormat(icol_hit.first, icol_hit.second);
				// display submenu
				uAppendMenu(_childmenuAlign, MF_STRING | (fmt == HDF_LEFT ? MF_CHECKED | MF_DISABLED | MF_GRAYED : 0), ID_LEFT_ALIGN, "Left");
				uAppendMenu(_childmenuAlign, MF_STRING | (fmt == HDF_CENTER ? MF_CHECKED | MF_DISABLED | MF_GRAYED : 0), ID_CENTER_ALIGN, "Center");
				uAppendMenu(_childmenuAlign, MF_STRING | (fmt == HDF_RIGHT ? MF_CHECKED | MF_DISABLED | MF_GRAYED : 0), ID_RIGHT_ALIGN, "Right");
				InsertMenuItem(menu, ID_SUBMENU_SELECTOR_ALIGN, true, &mi_align);
			}
		}

		uAppendMenu(menu, MF_SEPARATOR, 0, 0);

		if (get_mode() != lsmode::default_mode) {

			uAppendMenu(menu, MF_STRING | (citems ? 0 : MF_DISABLED | MF_GRAYED), ID_PREVIEW_CMD_WRITE_ARTWORK, "Save &artwork");
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		}

		uAppendMenu(menu, MF_STRING | (!is_enabled() || bva_as_ma ? MF_DISABLED | MF_GRAYED : citems ? 0 : MF_DISABLED | MF_GRAYED), ID_PREVIEW_CMD_WRITE_TAGS, "&Write tags");

		int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, point.x, point.y, 0, wnd, 0);
		DestroyMenu(menu);

		context_menu_track_switch(wnd, point, is_files, cmd, selmask, mixedvals);
	}
	catch (...) {}
	return FALSE;
}

bool CTrackMatchingDialog::context_menu_track_switch(HWND wnd, POINT point, bool is_files, size_t cmd,
	bit_array_bittable selmask, bit_array_bittable mixedvals) {

	auto p_uilist = GetUIListByWnd(wnd);

	UINT att_id = 0;
	af att_album;
	af att_art;

	lsmode mode = get_mode();

	switch (cmd)
	{
	case ID_ART_TOOGLE_TRACK_ART_MODES: {
		uButton_SetCheck(m_hWnd, IDC_CHK_MNG_ARTWORK, get_mode() == lsmode::default_mode);
		::SendMessage(m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_CHK_MNG_ARTWORK, BN_CLICKED), 0);
		return true;
	}
	case ID_SELECT_ALL:
	{
		if (p_uilist)
			p_uilist->SelectAll();

		return true;
	}
	case ID_INVERT_SELECTION:
	{
		if (p_uilist) {
			for (size_t i = 0; i < selmask.size(); i++) selmask.set(i, !selmask.get(i));
			p_uilist->SetSelection(bit_array_true(), selmask);
		}

		return true;
	}
	case ID_REMOVE:
	{
		//process attribs

		bool bcrop = false;
		const size_t count = selmask.size();
		bit_array_bittable delmask(count);
		for (size_t i = 0; i < count; i++) {
			if (bcrop)
				delmask.set(i, !selmask.get(i));
			else
				delmask.set(i, selmask.get(i));
		}

		//are albums

		pfc::array_t<t_uint8> perm_selection;
		bit_array_bittable are_albums;
		if (get_mode() == lsmode::art && !is_files) {
			perm_selection.resize(count);
			are_albums.resize(count);
			const size_t max_items = m_tag_writer->GetArtCount();
			size_t csel = get_art_perm_selection(wnd, true, max_items, perm_selection, are_albums);
		}

		size_t nextfocus = ~0;
		if (p_uilist->m_hWnd) {
			//list user command...
			nextfocus = m_coord.ListUserCmd(wnd, get_mode(), ID_REMOVE, delmask, are_albums, {}, false);
			match_message_update(match_manual);
		}
		selmask.resize(0);
		if (nextfocus != 0) {
			selmask.resize(count - perm_selection.size());
			selmask.set(nextfocus, true);
		}
		p_uilist->OnItemsRemoved(selmask, selmask.size());

		if (get_mode() == lsmode::art && !is_files) {
			//refresh tristate
			init_track_matching_dialog();
		}
		return true;
	}

	case ID_CROP:
	{
		for (size_t i = 0; i < selmask.size(); i++) {
			selmask.set(i, !selmask.get(i));
		}

		bit_array_bittable are_albums;
		if (get_mode() == lsmode::art && !is_files) {
			//not a valid selection on crop, need are_albums
			pfc::array_t<t_uint8> x_selection;
			x_selection.resize(selmask.size());
			are_albums.resize(selmask.size());
			const size_t max_items = m_tag_writer->GetArtCount();
			size_t csel = get_art_perm_selection(p_uilist->m_hWnd/*wnd*/, true, max_items, x_selection, are_albums);
		}

		if (p_uilist) {
			m_coord.ListUserCmd(p_uilist->m_hWnd, get_mode(), ID_REMOVE, selmask, are_albums, {}, true);
			match_message_update(match_manual);
			p_uilist->OnItemsRemoved(selmask, selmask.size());
		}

		if (get_mode() == lsmode::art && !is_files) {
			//refresh tristate
			init_track_matching_dialog();
			}
		return true; // found;
	}
	case ID_CLIPBOARD_COPY: {
		auto isel = p_uilist->GetSingleSel();
		if (isel != ~0) {
			pfc::string8 out;
			p_uilist->GetSubItemText(isel, 0, out);

			//
			bool res = sanitaze_track_title(out);
			//

			ClipboardHelper::OpenScope scope;
			scope.Open(core_api::get_main_window());
			ClipboardHelper::SetString(out);
			scope.Close();
		}
		return true;
	}
	case ID_ROW_NUMBERS:
		m_coord.ColumnRowToggle();
		return true;
	case ID_LEFT_ALIGN: {
		std::pair<size_t, presenter*> icol_hit = m_coord.columnHitTest(point, get_mode());
		m_coord.SetUiColumnFormat(icol_hit.first, icol_hit.second, HDF_LEFT);
		return true;
	}
	case ID_CENTER_ALIGN:	{
		std::pair<size_t, presenter*> icol_hit = m_coord.columnHitTest(point, get_mode());
		m_coord.SetUiColumnFormat(icol_hit.first, icol_hit.second, HDF_CENTER);
		return true;
	}
	case ID_RIGHT_ALIGN: {
		std::pair<size_t, presenter*> icol_hit = m_coord.columnHitTest(point, get_mode());
		m_coord.SetUiColumnFormat(icol_hit.first, icol_hit.second, HDF_RIGHT);
		return true;
	}
	case ID_ART_PREVIEW: {
		HWND wndlist = wnd;
		bool is_files = wnd == uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST);
		size_t citems = p_uilist->GetItemCount();

		if (is_files || !citems) return true;

		pfc::array_t<t_uint8> perm_selection;
		perm_selection.resize(citems);
		bit_array_bittable are_albums(citems);

		const size_t max_items = m_tag_writer->GetArtCount();
		size_t csel = get_art_perm_selection(wndlist, true, max_items, perm_selection, are_albums);

		size_t chk = perm_selection[0];

		size_t added = 0;
        std::vector<preview_job> selected_jobs;

		for (size_t i = 0; i < citems; i++) {

			if (perm_selection[i] != max_items) {
				size_t album_artist_ndx = perm_selection[i];

				if (!are_albums.get(i)) {
					album_artist_ndx -= m_tag_writer->GetArtCount(art_src::alb);
				}
				preview_job pj(false, album_artist_ndx, !are_albums.get(i), false, false);
				selected_jobs.emplace_back(std::move(pj));
				++added;
			}
		}

		if (added)
		{
            // Each admitted selected slot owns one completion reservation.
            const auto owner = preview_owner_ticket();
            const HWND window = m_hWnd;

            // Preserve previous reverse dispatch order without appending
            // every refresh to persistent native window state.
			for (auto it = selected_jobs.rbegin(); it != selected_jobs.rend(); ++it) {
                if (owner.expired() || !preview_window_current(owner, window)) break;
				request_preview(it->index_art, it->artist_art, false, true);
			}
		}

		return true;
	}
	case ID_ART_IMAGE_VIEWER: {

		bool bsel = selmask.find_first(true, 0, selmask.size()) != selmask.size();

		//image viewer req >= 1.6.2
		bool has_viewer = core_version_info_v2::get()->test_version(1, 6, 2, 0);
		if (has_viewer) {
			size_t first_sel = selmask.find_first(true, 0, selmask.size());
			getimages_file_it out_art_file_it;
			m_coord.GetFileArtAtLvPos(first_sel, out_art_file_it);
			if (bsel) {
				ndx_image_file_t ndx_img = out_art_file_it->first;
				service_ptr_t<fb2k::imageViewer> img_viewer = fb2k::imageViewer::get();
				const GUID aaType = ndx_img.second;
				img_viewer->load_and_show(m_hWnd,
					m_tag_writer->m_finfo_manager->items,
					aaType, 0);
			}
		}
		break;
	}
	// artwork
	case ID_ART_OVR:
		att_album = af::alb_ovr;
		att_art = af::art_ovr;
		att_id = ID_ART_OVR;
		context_menu_art_attrib_switch(wnd, att_album, att_art,
			att_id, mixedvals.get(1));
		break;
	case ID_ART_EMBED:
		att_album = af::alb_emb;
		att_art = af::art_emb;
		att_id = ID_ART_EMBED;
		context_menu_art_attrib_switch(wnd, att_album, att_art,
			att_id, mixedvals.get(2));
		break;
	case ID_ART_WRITE:
		att_album = af::alb_sd;
		att_art = af::art_sd;
		att_id = ID_ART_WRITE;
		context_menu_art_attrib_switch(wnd, att_album, att_art,
			att_id, mixedvals.get(0));
		break;
	case ID_ART_TILE:
		m_coord.SetModeTile(!m_coord.isTile());
		break;
	case ID_ART_DETAIL:
		m_coord.SetModeTile(!m_coord.isTile());
		break;
	case ID_ART_RESET: {
		if (p_uilist && get_mode() == lsmode::art) {
			bool bfile_match = false;
			CONF_MULTI_ARTWORK = multi_uartwork(CONF);
			CONF_MULTI_ARTWORK.file_match = bfile_match;
			uButton_SetCheck(m_hWnd, IDC_CHK_ARTWORK_FILEMATCH, bfile_match);
			::EnableWindow(uGetDlgItem(IDC_UI_FILE_ARTWORK_LIST), bfile_match);
			//..

			m_coord.Reset(wnd, get_mode());
			m_coord.Show(!is_files, is_files);

			if (get_mode() == lsmode::art && !is_files) {
				//refresh tristate
				init_track_matching_dialog();
			}
		}
		return true;
	}
	case ID_PREVIEW_CMD_BACK: {

		HWND hwndButton = uGetDlgItem(IDC_BTN_BACK);
		uSendMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)(HWND)hwndButton, TRUE);
		auto retval = ::PostMessage(hwndButton, BM_CLICK, (WPARAM)(HWND)hwndButton, 0);
		break;
	}
	case ID_PREVIEW_CMD_PREVIEW: {
		BOOL bDummy;
		OnButtonPreviewTags(0, 0, NULL, bDummy);
		break;
	}
	case ID_PREVIEW_CMD_WRITE_TAGS: {

		HWND hwndButton = uGetDlgItem(IDC_BTN_WRITE_TAGS);
		uSendMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)(HWND)hwndButton, TRUE);
		auto retval = ::PostMessage(hwndButton, BM_CLICK, (WPARAM)(HWND)hwndButton, 0);
		break;
	}
	case ID_PREVIEW_CMD_WRITE_ARTWORK: {
		BOOL bDummy;
		OnButtonWriteArtwork(0, 0, NULL, bDummy);
		break;
	}
	default: {
		if (cmd == 0) return false;
		size_t iTempl = cmd - ID_ART_TEMPLATE1;
		if (iTempl >= 0 && iTempl < template_art_ids::num_types() && p_uilist->GetSelectedCount() > 0) {
			bool check_template_requirement = m_coord.template_artwork_mode(template_art_ids::query_type(iTempl), p_uilist->GetSelectedCount(), p_uilist->GetFirstSelected(), false);
			auto p_dest_uilist = GetUIListById(IDC_UI_FILE_ARTWORK_LIST);
			p_dest_uilist->ReloadItems(bit_array_true());
			return true;
		}
	}
	}
	return false;
}

bool CTrackMatchingDialog::context_menu_art_attrib_show(HWND wndlist, HMENU* menu, bit_array_bittable &mixedvals) {

	lsmode mode = get_mode();

	if (mode != lsmode::art)
		return false;

	auto p_uilist = GetUIListByWnd(wndlist);
	size_t citems = p_uilist->GetItemCount();
	bool bselection = p_uilist->GetSelectedCount();
	bool is_files = ::GetWindowLong(wndlist, GWL_ID) == IDC_UI_FILE_ARTWORK_LIST;
	bool is_tile = m_coord.isTile();

	try {
		multi_uartwork* uartw = m_coord.GetUartwork();

		pfc::array_t<t_uint8> perm_selection;
		perm_selection.resize(citems);
		bit_array_bittable are_albums(citems);

		const size_t max_items = citems;
		const size_t cAlbumArt = m_tag_writer->GetArtCount(art_src::alb);

		size_t csel = get_art_perm_selection(wndlist, true, max_items, perm_selection, are_albums);

		bool mixedwrite = false, write = false;

		for (size_t i = 0; !mixedwrite && i < citems; i++) {
			if (perm_selection[i] != max_items) {
				size_t dc_ndx = perm_selection[i];
				af att = are_albums.get(i) ? af::alb_sd : af::art_sd;
				dc_ndx = are_albums.get(i) ? dc_ndx : dc_ndx - cAlbumArt;
				bool val = uartw->getflag(att, dc_ndx);
				if (!i) write = val;
				else if (write != val) mixedwrite = true;
			}
		}
		bool mixedovr = false, ovr = false;
		for (size_t i = 0; !mixedovr && i < citems; i++) {
			if (perm_selection[i] != citems) {
				size_t dc_ndx = perm_selection[i];
				af att = are_albums.get(i) ? af::alb_ovr : af::art_ovr;
				dc_ndx = are_albums.get(i) ? dc_ndx : dc_ndx - cAlbumArt;
				bool val = uartw->getflag(att, dc_ndx);
				if (!i) ovr = val;
				else if (ovr != val) mixedovr = true;
			}
		}
		bool mixedembed = false, embed = false;
		for (size_t i = 0; !mixedembed && i < citems; i++) {
			if (perm_selection[i] != citems) {
				size_t dc_ndx = perm_selection[i];
				af att = are_albums.get(i) ? af::alb_emb : af::art_emb;
				dc_ndx = are_albums.get(i) ? dc_ndx : dc_ndx - cAlbumArt;
				bool val = uartw->getflag(att, dc_ndx);
				if (!i) embed = val;
				else if (embed != val) mixedembed = true;
			}
		}

		mixedvals.resize(3);
		mixedvals.set(0, mixedwrite);
		mixedvals.set(1, mixedovr);
		mixedvals.set(2, mixedembed);

		bool bitems = p_uilist->GetItemCount();
		uAppendMenu(*menu, MF_SEPARATOR, (bselection ? 0 : MF_DISABLED | MF_GRAYED), 0);
		uAppendMenu(*menu, MF_STRING | (bselection ? 0 : MF_DISABLED | MF_GRAYED) | (write || mixedwrite? MF_CHECKED | MF_UNCHECKED : 0), ID_ART_WRITE, "Write");
		uAppendMenu(*menu, MF_STRING | (bselection ? 0 : MF_DISABLED | MF_GRAYED) | (ovr || mixedovr? MF_CHECKED | MF_UNCHECKED : 0), ID_ART_OVR, "Overwrite");
		uAppendMenu(*menu, MF_STRING | (bselection ? 0 : MF_DISABLED | MF_GRAYED) | (embed || mixedembed? MF_CHECKED | MF_UNCHECKED : 0), ID_ART_EMBED, "Embed");
		uAppendMenu(*menu, MF_STRING, ID_ART_RESET, "Reset");

		uAppendMenu(*menu, MF_SEPARATOR, (bitems ? 0 : MF_DISABLED | MF_GRAYED), 0);
		uAppendMenu(*menu, MF_STRING | (is_tile ? MF_CHECKED : 0) | (bitems && !is_tile ? 0 : MF_DISABLED | MF_GRAYED), ID_ART_TILE, "Tile");
		uAppendMenu(*menu, MF_STRING | (!is_tile ? MF_CHECKED : 0) | (bitems && is_tile ? 0 : MF_DISABLED | MF_GRAYED), ID_ART_DETAIL, "Detail");
	}
	catch (...) {}
	return false;
}

LRESULT CTrackMatchingDialog::OnContextMenu(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled) {

	bHandled = TRUE;
	HWND hwnd = (HWND)wParam;
	UINT id = ::GetWindowLong(hwnd, GWL_ID);

	if (m_coord.GetCtrIDMode(id) != lsmode::unknown) {

		context_menu_track_show(hwnd, id, lParam);
	}
	else {

		context_menu_form(m_hWnd, lParam);
	}
	return FALSE;
};

void CTrackMatchingDialog::enable(bool is_enabled) {
	::uEnableWindow(GetDlgItem(IDC_BTN_WRITE_TAGS), is_enabled);
	::uEnableWindow(GetDlgItem(IDCANCEL), is_enabled);
	::uEnableWindow(GetDlgItem(IDC_BTN_BACK), is_enabled);
	::uEnableWindow(GetDlgItem(IDC_BTN_TAG_MAPPINGS), is_enabled);
	::uEnableWindow(GetDlgItem(IDC_CHK_REPLACE_ANV), is_enabled);
	::uEnableWindow(GetDlgItem(IDC_BTN_PREVIEW_TAGS), is_enabled);
    ::uEnableWindow(GetDlgItem(IDC_BTN_MATCH_REVIEW), is_enabled && get_mode() == lsmode::tracks_ui);
	::uEnableWindow(GetDlgItem(IDC_CHK_MNG_ARTWORK), is_enabled);
}

bool CTrackMatchingDialog::is_enabled() {

	return ::IsWindowEnabled(GetDlgItem(IDC_BTN_PREVIEW_TAGS));
}

pfc::string8 file_info_get_artist_name(file_info_impl finfo, metadb_handle_ptr item) {
	pfc::string8 artist;
	g_discogs->file_info_get_tag(item, finfo, "Artist", artist);
	// Each source is a fallback, not an alternative to the first missing tag.
	// In particular, Discogs-only files need the final two probes even when
	// neither standard artist field is present.
	if (!artist.get_length())
		g_discogs->file_info_get_tag(item, finfo, "Album Artist", artist);
	if (!artist.get_length())
		g_discogs->file_info_get_tag(item, finfo, "DISCOGS_ARTISTS", artist);
	if (!artist.get_length())
		g_discogs->file_info_get_tag(item, finfo, "DISCOGS_ALBUM_ARTISTS", artist);
	return artist;
}

void CTrackMatchingDialog::init_track_matching_dialog() {

	multi_uartwork multi_current;

	if (m_coord.GetFileArtRowLvSize()) {
		multi_current = *m_coord.GetUartwork();
	}
	else {
		multi_current = CONF_MULTI_ARTWORK;
	}

	multi_uartwork multi_defaults = multi_uartwork(CONF, m_tag_writer->GetRelease());

	bool managed_artwork = !(multi_current == multi_defaults);
	bool user_wants_skip = HIWORD(m_conf.album_art_skip_default_cust) & ARTSAVE_SKIP_USER_FLAG;

	if (managed_artwork && !user_wants_skip) {
		m_tristate.SetTristate(BST_INDETERMINATE, BST_INDETERMINATE);
	}
	else {
		m_tristate.RemoveTristate();
		m_tristate.SetBistate(user_wants_skip ? BST_CHECKED : BST_UNCHECKED);
	}
	return;
}

void CTrackMatchingDialog::show(const int skip_tristate) {

    m_initial_preview_reveal_pending = false;
	::CheckDlgButton(m_hWnd, IDC_CHK_SKIP_ARTWORK, skip_tristate);
	const auto owner=preview_owner_ticket();
    const HWND window=m_hWnd;
    MyCDialogImpl::show();
    if(!owner.expired()&&preview_window_current(owner,window)&&get_mode()==lsmode::art)
        start_artwork_previews();
}

//override
void CTrackMatchingDialog::show() {

    m_initial_preview_reveal_pending = false;
	m_conf = CConf(CONF);

	init_track_matching_dialog();
    const auto owner=preview_owner_ticket();
    const HWND window=m_hWnd;
    MyCDialogImpl::show();
    if(!owner.expired()&&preview_window_current(owner,window)&&get_mode()==lsmode::art)
        start_artwork_previews();

}

//override
void CTrackMatchingDialog::finish_workspace_preview_hide() noexcept {
    m_lazy_previews.close_artwork();
    m_lazy_previews.cancel_links();
}
void CTrackMatchingDialog::hide_for_workspace_preview() {
    // Defer artwork cancellation until successful Preview publication.
    // The existing cover job can then be promoted/coalesced, not restarted.
    m_initial_preview_reveal_pending = false;
    MyCDialogImpl::hide();
}
void CTrackMatchingDialog::hide() {
    m_initial_preview_reveal_pending = false;
    finish_workspace_preview_hide();
	MyCDialogImpl::hide();

}

void CTrackMatchingDialog::go_back() {
    discogger_ui::workspace_navigation_scope navigation;
    if (!navigation.acquired()) return;
    const auto owner = preview_owner_ticket();
    const auto window = m_hWnd;
    const auto writer = m_tag_writer;
    const auto origin = m_release_origin;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->track_matching_dialog == this &&
            ::IsWindow(window) && m_hWnd == window && m_tag_writer == writer;
    };
    const auto original = [&]() noexcept {
        return live() && !origin.ticket.expired() && origin.dialog &&
            g_discogs->find_release_dialog == origin.dialog && ::IsWindow(origin.window) &&
            origin.dialog->m_hWnd == origin.window &&
            origin.dialog->is_current_search_request(origin.search_request);
    };
    const auto close_current = [&]() {
        if (live()) DestroyWindow();
    };
    if (!live()) return;
    if (!original() || !writer || !writer->m_finfo_manager) { close_current(); return; }
    auto items = writer->m_finfo_manager->items;
    auto tw_release = writer->GetRelease();
    pfc::string8 dlg_release_id, dlg_artist_id;
    if (tw_release && tw_release->artists.get_count()) {
        dlg_artist_id = tw_release->artists[0]->full_artist->id;
        dlg_release_id = tw_release->id;
    }
    if (!original()) { close_current(); return; }
    UINT next_default = IDC_BTN_PROCESS_RELEASE;
    if (dlg_release_id.get_length()) {
        origin.dialog->SetItems(items);
        if (!original()) { close_current(); return; }
        HWND release_url_edit = ::GetDlgItem(origin.window,
            origin.dialog->IDD == IDD_DIALOG_FIND_RELEASE_MINI ? IDC_RELEASE_MINI_URL_TEXT : IDC_RELEASE_URL_TEXT);
        uSetWindowText(release_url_edit, dlg_release_id.get_ptr());
        if (!original()) { close_current(); return; }
        if (!dlg_artist_id.get_length()) next_default = IDC_BTN_SEARCH;
    }
    HWND hwnd_next_default = ::GetDlgItem(origin.window, next_default);
    uSendMessage(origin.window, WM_NEXTDLGCTL, (WPARAM)hwnd_next_default, TRUE);
    if (!original()) { close_current(); return; }
    if (origin.dialog->IDD == IDD_DIALOG_FIND_RELEASE)
        discogger_ui::align_workspace_page(window, origin.window, original);
    if (!original()) { close_current(); return; }
    hide();
    if (!original()) { close_current(); return; }
    origin.dialog->show();
    close_current();
}


LRESULT CTrackMatchingDialog::OnCancel(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	destroy_all();
	return TRUE;
}

LRESULT CTrackMatchingDialog::OnUpdateSkipButton(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled) {
	int not_user_skip = HIWORD(m_conf.album_art_skip_default_cust);
	not_user_skip &= ~(ARTSAVE_SKIP_USER_FLAG);
	m_conf.album_art_skip_default_cust =
		MAKELPARAM(LOWORD(m_conf.album_art_skip_default_cust), not_user_skip);
	init_track_matching_dialog();
	return TRUE;
}

void CTrackMatchingDialog::destroy_all() {
    const auto owner = preview_owner_ticket();
    const auto window = m_hWnd;
    const auto origin = m_release_origin;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->track_matching_dialog == this &&
            ::IsWindow(window) && m_hWnd == window;
    };
    if (!live()) return;
    if (!origin.ticket.expired() && origin.dialog &&
        g_discogs->find_release_dialog == origin.dialog && ::IsWindow(origin.window) &&
        origin.dialog->m_hWnd == origin.window && origin.dialog->is_current_search_request(origin.search_request)) {
        origin.dialog->destroy();
    }
    // Parent destruction can reenter and dispose/replace this matching page.
    if (!live()) return;
#ifdef SIM_VA_MA_BETA
    GlobalReset_VA_AS_MA();
    if (!live()) return;
#endif
    DestroyWindow();
}

LRESULT CTrackMatchingDialog::OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    // Invalidate before any reentrant teardown, not only after C++ deletion.
    m_lazy_previews.cancel_all();
    m_preview_owner.close();
    m_initial_preview_reveal_pending = false;

	m_coord.PullConf(lsmode::tracks_ui, true, &m_conf);
	m_coord.PullConf(lsmode::tracks_ui, false, &m_conf);

	m_coord.PullConf(lsmode::art, true, &m_conf);
	m_coord.PullConf(lsmode::art, false, &m_conf);

	pushcfg();

	cfg_dialog_position_track_matching_dlg.RemoveWindow(m_hWnd);

	return 0;
}

void CTrackMatchingDialog::showtitle() {
	if (CONF.awt_get_alt_mode()) { uSetWindowText(m_hWnd, "Track Matching & Artwork (PWT)"); }
	else { uSetWindowText(m_hWnd, "Track Matching & Artwork"); }
}
