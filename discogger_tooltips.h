#pragma once
#include "resource.h"
#include <commctrl.h>

// Resource IDs overlap between preference pages. Key help by page as well.
// Never read the current edit text (paths, credentials and metadata).
namespace discogger_help {
struct hint { int page, control; const wchar_t* text; };
inline constexpr hint hints[] = {
    {IDD_DIALOG_CONF, IDC_SYNTAX_HELP, L"Open help for formatting expressions used in Discogger settings."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_SYNTAX_HELP, L"Check the formatting syntax before editing a tag mapping."},
    {IDD_DIALOG_FIND_RELEASE, IDC_STATIC_FIND_REL_STATS, L"Artist details are available when an artist is selected."},
    {IDD_DIALOG_PROMPT, IDC_PROMPT_EDIT, L"Enter the requested value. Cancel stops this prompt."},
    {IDD_DIALOG_PROMPT, IDOK, L"Accept the entered value and close this window."},
    {IDD_DIALOG_PROMPT, IDCANCEL, L"Close without applying pending changes."},
    {IDD_DIALOG_CONF, IDC_TAB_CFG, L"Choose search, matching, tags, cache, artwork, display or account settings."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_CHK_ENABLE_AUTO_SEARCH, L"Write tags searches automatically using the selected files. Search Discogs waits for you to edit the query and click Search."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_CHK_REL_INIT_QUERY_FLAG_ENABLE, L"Build a search from file tags. Choose the fields on Searching Adv."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_CHK_SKIP_RELEASE_DLG_IDED, L"Open the saved Discogs release ID directly. Turn this off to compare other editions."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_EDIT_RELEASE_FORMATTING, L"Choose what to show for a single release in the results."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_EDIT_MASTER_FORMATTING, L"Choose what to show for an album with several editions."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_EDIT_MASTER_SUB_FORMATTING, L"Choose how to display each edition under its master."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_CHK_AUTO_REL_LOAD_ON_OPEN, L"Load releases for the saved artist ID when opening the search."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_BTN_CONF_LOAD_FORMATTING, L"Load a preset for displaying releases."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_CHK_AUTO_REL_LOAD_ON_SELECT, L"Load releases when you select an artist. Large catalogs can take a while."},
    {IDD_DIALOG_CONF_FIND_RELEASE, IDC_CHK_SKIP_RELEASE_DLG_VA_AUTO_LOAD, L"Load individual artists for a compilation with saved artist IDs."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_CHK_ON_INIT_QUERY_PX_LNK, L"Recognize compilation names and words that join artists."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_BTN_CONF_LOAD_ADV_FORMATTING, L"Load a preset for advanced search."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_EDIT_VARIOUS_PREFIXES, L"Separate compilation names with commas, for example Various, VA."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_CHK_INIT_QUERY_FLAG_ART_AS_CRED_IN_VA, L"Look for the performer as a credit on a compilation."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_EDIT_MULT_ART_LINKS, L"Separate joining words with commas, for example feat., with."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_COMBO_REL_INIT_QUERY_TYPE, L"Choose which file tags to use in automatic searches."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_CHK_ON_INIT_QUERY_FLAG_CUSTOM_TF, L"Use your own search expression instead of a preset."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_EDIT_REL_INIT_QUERY_TF, L"Build a Discogs query from file tags. Check the expression if results are missing."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_SYNTAX_HELP_SEARCH_ADV, L"Show how to build a search expression."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_EDIT_QUERY_MAX_LOADS, L"Limit extra requests for release details. Lower values can speed up search."},
    {IDD_DIALOG_CONF_FIND_ADV_RELEASE, IDC_EDIT_QUERY_MAX_ITEMS, L"Limit the number of results. Narrow the search if it exceeds this limit."},
    {IDD_DIALOG_CONF_MATCHING, IDC_CHK_SKIP_RELEASE_DLG, L"Skip comparison after a successful match. Leave off to check individual mixes."},
    {IDD_DIALOG_CONF_MATCHING, IDC_CHK_SKIP_BRAINZ_MIBS_FETCH, L"Skip extra MusicBrainz lookups."},
    {IDD_DIALOG_CONF_MATCHING, IDC_EDIT_DISCOGS_FORMATTING, L"Choose how Discogs tracks appear on the left."},
    {IDD_DIALOG_CONF_MATCHING, IDC_EDIT_FILE_FORMATTING, L"Choose how local files appear on the right."},
    {IDD_DIALOG_CONF_MATCHING, IDC_CHK_MATCH_USING_DURATIONS, L"Compare playing times. Similar lengths alone do not prove the mix is correct."},
    {IDD_DIALOG_CONF_MATCHING, IDC_CHK_MATCH_USING_NUMBERS, L"Compare existing disc and track numbers with Discogs."},
    {IDD_DIALOG_CONF_MATCHING, IDC_CHK_MATCH_ASSUME_SORTED, L"Match by position. Use only for complete albums already in order."},
    {IDD_DIALOG_CONF_MATCHING, IDC_BTN_CONF_LOAD_MATCH_FORMATTING, L"Load track display presets."},
    {IDD_DIALOG_CONF_MATCHING, IDC_EDIT_STATUS_BAR_FORMATTING, L"Choose which release details appear in the status bar."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CONFIRM_TAG_REMOVAL, L"Ask before removing tags or values. Turn off only if you trust your saved removal rules."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CONFIRM_ART_REPLACE, L"Ask before applying artwork overwrite rules. Interrupted writes and changed files still require review."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_SKIP_PREVIEW_DIALOG, L"Stay in Matching even for automatic matches. Choose Preview or Write tags yourself."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_REMOVE_OTHER_TAGS, L"Warning! Removes unmapped fields such as BPM and KEY. Leave off to keep your own tags."},
    {IDD_DIALOG_CONF_TAGGING, IDC_EDIT_REMOVE_EXCLUDING_TAGS, L"List additional fields to keep, separated by commas, for example BPM, KEY, RATING."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_ENABLE_ANV, L"Replace credited name variations with the main Discogs artist name."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_MOVE_THE_AT_BEGINNING, L"Move The to the front of artist names."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_DISCARD_NUMERIC_SUFFIXES, L"Remove Discogs suffixes like (2). Different artists may then share a name."},
    {IDD_DIALOG_CONF_TAGGING, IDC_BTN_TAG_MAPPINGS, L"Choose which fields can be created or updated."},
    {IDD_DIALOG_CONF_TAGGING, IDC_BTN_EDIT_CAT_CREDIT, L"Edit rules for performer credits."},
    {IDD_DIALOG_CONF_TAGGING, IDC_EDIT_CFG_MULTIVALUE_FIELDS, L"Separate fields with multiple values using semicolons."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_CFG_TAGSAVE_AUTO_MULTIV_FLAG, L"Add newly detected multi-value fields when saving."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_CFG_TAGSAVE_LOG_FLAG, L"Log changes for later review."},
    {IDD_DIALOG_CONF_TAGGING, IDC_CHK_CFG_TAGSAVE_PRV_WRITECLOSE_FLAG, L"Keep the preview open after writing."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_HIDDEN_AS_REGULAR, L"List hidden tracks separately. This changes track matching."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_TRACKS_MERGE_DOTTED_TO_HEADER_CACHE, L"Combine numbered parts with their heading."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_HIDDEN_MERGE_TITLES, L"Append hidden track names to the main title."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_SUBTRACKS_MERGE_TITLES_CACHE, L"Append subtrack names to the main title."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_SKIP_VIDEO_TRACKS, L"Ignore videos when matching audio tracks."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_PARSE_BETA, L"Enable experimental track parsing."},
    {IDD_DIALOG_CONF_CACHING, IDC_EDIT_CACHED_OBJECTS, L"Limit objects held in memory. Zero also disables search reuse."},
    {IDD_DIALOG_CONF_CACHING, IDC_BTN_CLEAR_CACHE_RELEASES, L"Clear releases and search responses from memory."},
    {IDD_DIALOG_CONF_CACHING, IDC_BTN_CLEAR_CACHE_ARTISTS, L"Clear artists and search responses from memory."},
    {IDD_DIALOG_CONF_CACHING, IDC_BTN_CLEAR_CACHE_MASTERS, L"Clear master releases and search responses from memory."},
    {IDD_DIALOG_CONF_CACHING, IDC_BTN_CLEAR_CACHE_COLLECTION, L"Clear the local collection copy. Your Discogs account is unchanged."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_CFG_CACHE_WRITE_DSK_CACHE, L"Save responses in the profile for later sessions."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_CFG_CACHE_READ_DSK_CACHE, L"Reuse responses saved in the profile."},
    {IDD_DIALOG_CONF_CACHING, IDC_CHK_CFG_CACHE_EXP_ENABLED, L"Refresh saved data after the specified interval."},
    {IDD_DIALOG_CONF_CACHING, IDC_EDIT_CFG_CACHE_EXP_DAYS, L"How many days to reuse saved data."},
    {IDD_DIALOG_CONF_CACHING, IDC_EDIT_CFG_ARTIST_CACHE_HOURS, L"How many hours to keep an artist's releases before refreshing."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_ALBUM_ART_EMBED, L"Embed the cover in the audio file. This changes the file."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_SAVE_ALBUM_ART, L"Save a separate cover image in the selected folder."},
    {IDD_DIALOG_CONF_ART, IDC_EDIT_ALBUM_ART_DIR, L"Choose the cover folder. Check the path before writing."},
    {IDD_DIALOG_CONF_ART, IDC_EDIT_ALBUM_ART_PREFIX, L"Choose the cover filename without the extension."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_ALBUM_ART_FETCH_ALL, L"Download all covers instead of just the first."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_ALBUM_ART_OVR, L"Replace existing cover files. Leave off to protect your pictures."},
    {IDD_DIALOG_CONF_ART, IDC_EDIT_ARTIST_ART_IDS, L"Choose artist IDs for image lookup."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_ARTIST_ART_EMBED, L"Embed artist pictures in the audio file."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_SAVE_ARTIST_ART, L"Save artist pictures as separate files."},
    {IDD_DIALOG_CONF_ART, IDC_EDIT_ARTIST_ART_DIR, L"Choose the artist image folder. Check that network drives are available."},
    {IDD_DIALOG_CONF_ART, IDC_EDIT_ARTIST_ART_PREFIX, L"Choose the filename for artist pictures. Artist IDs help avoid collisions."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_ARTIST_ART_FETCH_ALL, L"Download all pictures of the artist."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_ARTIST_ART_OVERWRITE, L"Warning! Replace existing artist images in the target folder."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_CFG_ART_FILE_MATCH, L"Match images to files already on disk."},
    {IDD_DIALOG_CONF_ART, IDC_CHK_CFG_ART_SIM_VA_AS_MA, L"Include additional credited artists when choosing pictures."},
    {IDD_DIALOG_CONF_UI, IDC_CHK_CFG_UI_HISTORY_ENABLED, L"Remember recent searches locally."},
    {IDD_DIALOG_CONF_UI, IDC_EDIT_UI_HISTORY_MAX_ITEMS, L"Choose how many searches to keep."},
    {IDD_DIALOG_CONF_UI, IDC_BTN_UI_CLEAR_HISTORY, L"Clear recent searches without changing music files."},
    {IDD_DIALOG_CONF_UI, IDC_CHK_RELEASE_ENTER_KEY_OVR, L"Press Enter to search or open a release ID."},
    {IDD_DIALOG_CONF_UI, IDC_CHK_FIND_RELEASE_STATS, L"Show the number of releases beside each artist."},
    {IDD_DIALOG_CONF_UI, IDC_CMB_CONFIG_LIST_STYLE, L"Choose how lists are displayed."},
    {IDD_DIALOG_CONF_UI, IDC_CHK_CFG_CUSTOM_FONT_DEFAULT, L"Use the default font."},
    {IDD_DIALOG_CONF_UI, IDC_CHK_CFG_CUSTOM_FONT_EXPANDED, L"Use larger text in lists."},
    {IDD_DIALOG_CONF_UI, IDC_CHK_CFG_CUSTOM_FONT_FB2K, L"Use the list font from foobar2000 preferences."},
    {IDD_DIALOG_CONF_OAUTH, IDC_BTN_OAUTH_AUTHORIZE, L"Open Discogs developer settings in your browser to find your personal token."},
    {IDD_DIALOG_CONF_OAUTH, IDC_EDIT_OAUTH_TOKEN, L"Paste only the personal token. Leave blank to keep your login. Never share it."},
    {IDD_DIALOG_CONF_OAUTH, IDC_BTN_OAUTH_TEST, L"Check your identity online. Click Apply to save the token."},
    {IDD_DIALOG_CONF_OAUTH, IDC_BTN_OAUTH_GENERATE, L"Click Apply to remove this login from this PC. Revoke the token separately on Discogs."},
    {IDD_DIALOG_FIND_RELEASE, IDC_EDIT_SEARCH, L"Use Alt+Q to enter an artist, URL or query such as artist= Orinoko & title= Island. Use credit= for a performer on a compilation. Click Search."},
    {IDD_DIALOG_FIND_RELEASE, IDC_BTN_SEARCH, L"Start a new search and clear the previous release ID. Hold Shift to fetch fresh results."},
    {IDD_DIALOG_FIND_RELEASE, IDC_CHK_FIND_REL_DB_SEARCH_LIKE, L"Include partial names."},
    {IDD_DIALOG_FIND_RELEASE, IDC_CHK_SEARCH, L"Switch to advanced search."},
    {IDD_DIALOG_FIND_RELEASE, IDC_CHK_FIND_REL_DB_SEARCH_ANV, L"Include name variations."},
    {IDD_DIALOG_FIND_RELEASE, IDC_BTN_PROCESS_RELEASE, L"Choose an edition or paste a release ID. Next opens track matching. If unavailable, wait for the search to finish."},
    {IDD_DIALOG_FIND_RELEASE, IDC_CHK_FIND_RELEASE_FILTER_VERS, L"Apply the filter to individual editions under a master."},
    {IDD_DIALOG_FIND_RELEASE, IDC_EDIT_FILTER, L"Use Alt+F to filter the displayed list only. Clear this field if results are missing."},
    {IDD_DIALOG_FIND_RELEASE, IDC_ARTIST_LIST, L"Double-click an artist or press Enter to load their releases."},
    {IDD_DIALOG_FIND_RELEASE, IDC_RELEASE_TREE, L"Expand a master [m] to compare editions. Choose a release [r] by year, label and country. Check the release ID before continuing."},
    {IDD_DIALOG_FIND_RELEASE, IDC_CHK_ONLY_EXACT_MATCHES, L"Show only exact artist names. Turn off to see alternatives."},
    {IDD_DIALOG_FIND_RELEASE, IDC_CHK_RELEASE_SHOW_PROFILE, L"Keep the artist profile with this window."},
    {IDD_DIALOG_FIND_RELEASE, IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN, L"Show releases where the artist has a main role."},
    {IDD_DIALOG_FIND_RELEASE, IDC_RELEASE_URL_TEXT, L"Use Alt+I to paste a release ID or link and click Next. A master ID is different."},
    {IDD_DIALOG_FIND_RELEASE, IDC_BTN_CONFIGURE, L"Open search and tagging settings."},
    {IDD_DIALOG_FIND_RELEASE, IDC_RELEASE_MINI_URL_TEXT, L"Use Alt+I to paste a release ID or link and click Next."},
    {IDD_DIALOG_FIND_ARTIST, IDC_EDIT_FIND_ARTIST_PROFILE, L"Read details about the selected artist."},
    {IDD_DIALOG_FIND_ARTIST, IDCANCEL, L"Close this window."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_CHK_MNG_ARTWORK, L"Show pictures on demand. If the cover fails, switch back to tracks and reopen artwork to retry. Loaded previews are kept."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_CHK_SKIP_ARTWORK, L"Skip artwork when saving tags."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_BTN_WRITE_ARTWORK, L"Save selected pictures. Check the folder and overwrite options first."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_CHK_ARTWORK_FILEMATCH, L"Match artwork to existing files."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_BTN_WRITE_TAGS, L"Write directly using saved rules for verified matches only. Use Preview to check or edit changes first."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_BTN_PREVIEW_TAGS, L"Review tags and cover art without changing files."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_BTN_BACK, L"Go back to the previous step."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_UI_DC_ARTWORK_LIST, L"Choose Discogs images and check the preview."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_UI_FILE_ARTWORK_LIST, L"Review pictures already stored with your files."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_UI_LIST_DISCOGS, L"Compare each Discogs track with the file on the same row."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_UI_LIST_FILES, L"Put files in the order of the matching Discogs tracks."},
    {IDD_DIALOG_MATCH_TRACKS, IDC_BTN_MATCH_REVIEW, L"Alt+V: check title, mix, duration and the reason for the selected match."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_CHK_BIND_TAGS_DLG, L"Keep the tag mapping panel with the preview."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_BTN_WRITE_TAGS, L"Alt+W: write reviewed changes. Alt+R: reload review reads the files again without writing when reload is required. Check all changes before writing again."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_BTN_TAG_MAPPINGS, L"Choose which fields may be created or updated."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_BTN_BACK, L"Return to track matching."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_PREVIEW_LIST, L"Review field values. Double-click an editable field for details."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_ALBUM_ART, L"Preview the first album cover."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_CHK_REPLACE_ANV, L"Alt+A: use standard artist names instead of credited variations."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_CHK_SKIP_ARTWORK, L"Leave artwork unchanged when saving tags."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_CHK_PREV_DLG_SHOW_STATS, L"Show how many values are new, changed or unchanged."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_VIEW_NORMAL, L"Alt+U: show the proposed values."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_VIEW_DIFFERENCE, L"Compare proposed tags with existing values."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_VIEW_ORIGINAL, L"Show existing values before writing."},
    {IDD_DIALOG_PREVIEW_TAGS, IDC_VIEW_DEBUG, L"Alt+G: show the internal representation of tag values."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_EDIT_TAG_MATCH_HL, L"Find mappings by field name."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_SPLIT_BTN_TAG_CAT_CREDIT, L"Open credit mapping rules."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_SPLIT_BTN_TAG_ADD_NEW, L"Add a field mapping."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_REMOVE_TAG, L"Remove the selected mapping."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_TAG_LIST, L"Check the destination, source and update rules for each field."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_SPLIT_BTN_TAG_FILE_DEF, L"Load, save or reset mapping presets."},
    {IDD_DIALOG_TAG_MAPPINGS, IDOK, L"Apply mapping changes and close."},
    {IDD_DIALOG_TAG_MAPPINGS, IDCANCEL, L"Discard pending changes."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_APPLY, L"Apply changes and keep this window open."},
    {IDD_DIALOG_TAG_MAPPINGS, IDC_SPLIT_BTN_TAG_ID3_ADD_NEW, L"Add a standard ID3 field."},
    {IDD_DIALOG_PREVIEW_LEADING_TAG, IDC_PREVIEW_LEADING_TAG_NAME, L"Name of the selected tag."},
    {IDD_DIALOG_PREVIEW_LEADING_TAG, IDC_PREVIEW_LEADING_TAG_RULE, L"Rule used to calculate the value."},
    {IDD_DIALOG_PREVIEW_LEADING_TAG, IDC_TAB_PREVIEW_MODAL, L"Change the view for this field."},
    {IDD_DIALOG_PREVIEW_LEADING_TAG, IDC_LEADING_TAG_LIST, L"Review and edit values for each file."},
    {IDD_DIALOG_PREVIEW_LEADING_TAG, IDOK, L"Return edited values to the preview."},
    {IDD_DIALOG_PREVIEW_LEADING_TAG, IDCANCEL, L"Discard edits to this field."},
    {IDD_DIALOG_PREVIEW_LEADING_TAG, IDC_APPLY, L"Apply edits to the preview."},
    {IDD_DIALOG_MATCH_REVIEW, IDC_EDIT_MATCH_REVIEW, L"Compare a file with its Discogs track. This does not authorize a write."},
    {IDD_DIALOG_MATCH_REVIEW, IDC_BTN_REVIEW_SELECT_ALL, L"Select the entire comparison."},
    {IDD_DIALOG_MATCH_REVIEW, IDC_BTN_REVIEW_COPY_ALL, L"Copy the comparison to the clipboard."},
    {IDD_DIALOG_MATCH_REVIEW, IDOK, L"Close the comparison."},
    {IDD_DIALOG_CONF_CACHING, IDC_CLEAR_SEARCH_RESPONSES, L"Clear saved search responses and refresh the active search. Edited queries and manually entered release IDs are kept."},
};
inline void size_help(HWND parent, HWND tooltip, UINT dpi = 0) {
    if (!::IsWindow(tooltip)) return;
    if (!dpi) {
        using dpi_for_window = UINT (WINAPI*)(HWND);
        static const auto query = reinterpret_cast<dpi_for_window>(
            ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
        if (query) dpi = query(parent);
    }
    if (!dpi) {
        const HDC dc = ::GetDC(parent);
        dpi = dc ? ::GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc) ::ReleaseDC(parent,dc);
    }
    ::SendMessageW(tooltip,TTM_SETMAXTIPWIDTH,0,::MulDiv(420,dpi ? dpi : 96,96));
}
inline void attach(HWND parent, int page) {
    if (!::IsWindow(parent) || ::GetPropW(parent,L"Discogger.Help")) return;
    HWND tooltip = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
        CW_USEDEFAULT, CW_USEDEFAULT, parent, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    if (!tooltip) return;
    ::SetPropW(parent,L"Discogger.Help",tooltip);
    size_help(parent,tooltip);
    ::SendMessageW(tooltip,TTM_SETDELAYTIME,TTDT_INITIAL,400);
    ::SendMessageW(tooltip,TTM_SETDELAYTIME,TTDT_AUTOPOP,16000);
    for (const auto& tip : hints) {
        if (tip.page != page) continue;
        const HWND child = ::GetDlgItem(parent,tip.control);
        if (!child) continue;
        TOOLINFOW info{};
        info.cbSize = sizeof(info);
        info.hwnd = parent;
        info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        info.uId = reinterpret_cast<UINT_PTR>(child);
        const bool conditional = page == IDD_DIALOG_FIND_RELEASE &&
            (tip.control == IDC_ARTIST_LIST || tip.control == IDC_RELEASE_TREE);
        info.lpszText = conditional ? LPSTR_TEXTCALLBACKW : const_cast<wchar_t*>(tip.text);
        if (conditional) info.lParam = reinterpret_cast<LPARAM>(tip.text);
        ::SendMessageW(tooltip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&info));
    }
}
inline LRESULT CALLBACK init(HWND parent, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR page) {
    // WM_DPICHANGED and WM_DPICHANGED_AFTERPARENT on older SDK targets.
    if (msg == 0x02E0 || msg == 0x02E3) {
        const HWND tip = reinterpret_cast<HWND>(::GetPropW(parent,L"Discogger.Help"));
        size_help(parent,tip,msg == 0x02E0 ? LOWORD(wp) : 0);
    }
    if (msg == WM_NCDESTROY || (msg == WM_APP + 0x525 && wp == id)) {
        if (msg == WM_NCDESTROY) {
            ::RemoveWindowSubclass(parent,init,id);
            ::RemovePropW(parent,L"Discogger.Help");
        }
        else { attach(parent,static_cast<int>(page)); return 0; }
    }
    return ::DefSubclassProc(parent,msg,wp,lp);
}
inline void install(HWND parent, int page) {
    // Replaceable owner-data controls must have their final HWND first.
    constexpr UINT_PTR key = 0xD105;
    if (::SetWindowSubclass(parent,init,key,page))
        ::PostMessageW(parent,WM_APP + 0x525,key,0);
}
}
