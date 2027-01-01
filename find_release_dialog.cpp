#include "discogger_artist_selection_completion.h"
#include "stdafx.h"
#include "discogger_tooltips.h"
#include "tests/native_stage_timings.h"
#include <cstdlib>
#include <cstring>
#include "configuration_dialog.h"
#include "tasks.h"

#include "utils.h"
#include "utils_db.h"
#include "ol_cache.h"

#include "tag_mappings_dialog.h"
#include "find_release_dialog.h"
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
#include "tests/runner-live-search-telemetry.h"
#include "discogger_preselection_probe.h"
#include "discogger_preselection_reason.h"
#endif
#include "discogger_release_id.h"
#include "discogger_artist_activation.h"
#include "discogger_artist_numeric.h"
#include "discogger_artist_projection.h"
#include "discogger_artist_refresh.h"
#include "discogs_interface.h"
#include "discogger_search_visibility.h"
#include "discogger_search_fallback.h"
#include "discogger_search_transaction.h"
#include "discogger_preview_restore.h"
#include "http_status_util.h"
#include <unordered_set>
#include <iterator>

namespace ol = Offline;

namespace {
// Advanced Discogs searches can match releases under several artist identities.
// The search tree is a preview, not an artist selection or a tagging decision.
// Keep the original artist list for explicit selection while displaying every
// already fetched result (once per Discogs ID) without another API request.
Artist_ptr combined_advanced_search_preview(const pfc::array_t<Artist_ptr>& artists) {
    Artist_ptr preview = std::make_shared<Artist>("0"); // existing search preview sentinel
    preview->name = "Search results across artists";
    preview->loaded_preview = true;
    // A search response is partial; do not advertise an authoritative artist catalog.
    preview->loaded_releases = false;
    std::unordered_set<std::string> seen_masters, seen_releases;
    auto append_master = [&](const MasterRelease_ptr& master) {
        if (master && !discogger_search::canonical_release_id(master->id.get_ptr()).empty() &&
            seen_masters.emplace(discogger_search::canonical_release_id(master->id.get_ptr())).second) {
            preview->master_releases.append_single(master);
            preview->search_order_master.append_single(true);
        }
    };
    auto append_release = [&](const Release_ptr& release) {
        if (release && !discogger_search::canonical_release_id(release->id.get_ptr()).empty() &&
            seen_releases.emplace(discogger_search::canonical_release_id(release->id.get_ptr())).second) {
            preview->releases.append_single(release);
            preview->search_order_master.append_single(false);
        }
    };

    for (size_t i = 0; i < artists.get_count(); ++i) {
        const Artist_ptr& artist = artists[i];
        if (!artist) continue;
        size_t master_idx = 0, release_idx = 0;
        for (size_t order = 0; order < artist->search_order_master.get_count(); ++order) {
            if (artist->search_order_master[order]) {
                if (master_idx < artist->master_releases.get_count())
                    append_master(artist->master_releases[master_idx]);
                ++master_idx;
            } else {
                if (release_idx < artist->releases.get_count())
                    append_release(artist->releases[release_idx]);
                ++release_idx;
            }
        }
        // Defensive: an incomplete upstream order array must not hide results.
        while (master_idx < artist->master_releases.get_count())
            append_master(artist->master_releases[master_idx++]);
        while (release_idx < artist->releases.get_count())
            append_release(artist->releases[release_idx++]);
    }
    return preview;
}
// Build a new ordered view only when the order changes. Master children
// remain attached to their own master. The provider and artist caches keep
// their original indices and the user's typed release ID is never set here.
Artist_ptr ranked_query_view(const Artist_ptr& source, const QueryDefMap& query) {
    auto title = query.find("title=");
    // Track-only queries should retain the requested version for ordering.
    if (title == query.end() || title->second.first.empty()) title = query.find("track=");
    if (!source || title == query.end() || title->second.first.empty() ||
        source->search_order_master.get_count() < 2) return source;
    // A credit may be a performer/remixer on a compilation, not the
    // release's display artist. Rank exact title/version in that case.
    const auto artist_field = query.find("artist=");
    const std::string artist = artist_field == query.end() ? "" : artist_field->second.first;
    struct entry { int priority; bool master; size_t index; };
    std::vector<entry> rows;
    size_t m=0, r=0;
    for (size_t i=0; i<source->search_order_master.get_count(); ++i) {
        const bool master=source->search_order_master[i];
        const size_t index=master ? m++ : r++;
        if (master ? (index>=source->master_releases.get_count() || !source->master_releases[index])
                   : (index>=source->releases.get_count() || !source->releases[index])) return source;
        const auto& text=master ? source->master_releases[index]->title : source->releases[index]->title;
        rows.push_back({discogger_search::discovery_priority(artist,title->second.first,text.c_str()),master,index});
    }
    if (m!=source->master_releases.get_count() || r!=source->releases.get_count()) return source;
    const auto better=[](const entry& a,const entry& b){ return a.priority>b.priority; };
    if (std::is_sorted(rows.begin(),rows.end(),better)) return source;
    std::stable_sort(rows.begin(),rows.end(),better);
    auto view=std::make_shared<Artist>(source->id.c_str());
    view->name=source->name;
    view->loaded_preview=true;
    view->loaded_releases=source->loaded_releases;
    for (const auto& row:rows) {
        view->search_order_master.append_single(row.master);
        if (row.master) view->master_releases.append_single(source->master_releases[row.index]);
        else view->releases.append_single(source->releases[row.index]);
    }
    return view;
}
} // namespace


// find release
// {F924481B-17A0-423F-B1A6-07293DC46810}
static const GUID guid_cfg_dialog_position_find_release_dlg = { 0xf924481b, 0x17a0, 0x423f, { 0xb1, 0xa6, 0x7, 0x29, 0x3d, 0xc4, 0x68, 0x10 } };
static cfgDialogPosition cfg_dialog_position_find_release_dlg(guid_cfg_dialog_position_find_release_dlg);
// find release mini
// {0EE3A123-730D-41C6-BAFF-47B4ACB783F5}
static const GUID guid_cfg_dialog_position_find_release_mini_dlg = { 0xee3a123, 0x730d, 0x41c6, { 0xba, 0xff, 0x47, 0xb4, 0xac, 0xb7, 0x83, 0xf5 } };
static cfgDialogPosition cfg_dialog_position_find_release_mini_dlg(guid_cfg_dialog_position_find_release_mini_dlg);

void load_global_icons() {

	auto dpiX = QueryScreenDPIEx(core_api::get_main_window()).cx;

	bool bdark = fb2k::isDarkMode() || check_os_wine_dark_no_theme();
	g_hIcon_quian = LoadDpiIconResource(!bdark ? Icon::Quian : Icon::Quian_Dark, dpiX);
	g_hIcon_rec = LoadDpiBitmapResource(Icon::Record, bdark);

}

// constructor

CFindReleaseDialog::CFindReleaseDialog(HWND p_parent, metadb_handle_list items, foo_conf cfg, bool manual_search) : m_items(items), conf(cfg),
		ceqwb_artist_search(), cewb_release_filter(), cewb_release_url(),
		m_dctree(this, &m_tracer), m_alist(this, &m_tracer),
		m_query_mode(SearchMode::DEFAULT_SEARCH) {
    m_manual_search = manual_search;

	if (!CONF.awt_get_alt_mode()) {
		IDD = IDD_DIALOG_FIND_RELEASE;
	}
	else {
		IDD = IDD_DIALOG_FIND_RELEASE_MINI;
	}

	load_global_icons();

	if (cfg.on_init_query_tf.get_length()) {
		static_api_ptr_t<titleformat_compiler>()->compile_safe_ex(m_query_custom_script, cfg.on_init_query_tf);
		m_query_custom_tf = cfg.on_init_query_tf;
	}

	//HWND

	m_artist_list = nullptr;
	m_release_tree = nullptr;
	m_edit_artist = nullptr;
	m_edit_release = nullptr;
	m_edit_filter = nullptr;

	//..

	m_updating_releases = false;
	m_tickCount = 0;

	static_api_ptr_t<titleformat_compiler>()->compile_force(m_album_name_script, "[%album%]");
	static_api_ptr_t<titleformat_compiler>()->compile_force(m_artist_name_script, "[%artist%]");
	static_api_ptr_t<titleformat_compiler>()->compile_force(m_album_artist_script, "[%album artist%]");
	static_api_ptr_t<titleformat_compiler>()->compile_force(m_track_title_script, "[%title%]");

	std::call_once(is_wine_light_theme_flag, []() {
		if (IsWine()) {
			TCHAR theme_name[MAX_PATH];
			auto hres = GetCurrentThemeName(theme_name, MAX_PATH, nullptr, 0, nullptr, 0);
			hres = GetThemeDocumentationProperty(theme_name,
				SZ_THDOCPROP_DISPLAYNAME, theme_name, MAX_PATH);
			auto cvt = pfc::stringcvt::string_utf8_from_os(theme_name, MAX_PATH);
			pfc::string8 str_cvt(cvt);
			m_is_wine_light_theme = str_cvt.equals("Light");
		}
		else {
			m_is_wine_light_theme = false;
		}

		});

}

CFindReleaseDialog::~CFindReleaseDialog() {
    m_workflow_owner.close();
	if (g_discogs) {
		awt_update_mod_flag(/*fromFlag*/false);

#ifdef SIM_VA_MA_BETA
		//disable 
		if (conf.find_release_dlg_flags & FLG_VA_AS_MA) {
			conf.find_release_dlg_flags &= ~FLG_VA_AS_MA;
			CONF.find_release_dlg_flags &= ~FLG_VA_AS_MA;
			CONF.save(CConf::cfgFilter::CONF, conf, CFG_FIND_RELEASE_DIALOG_FLAG);
			g_clear_va_ma_releases();
		}
#endif
		if (g_discogs->find_release_dialog == this) g_discogs->find_release_dialog = nullptr;
	}
}

void CFindReleaseDialog::show() /*override*/ {

	if (g_discogs->find_release_artist_dialog) {
		::ShowWindow(g_discogs->find_release_artist_dialog->m_hWnd, SW_SHOW);
	}

	MyCDialogImpl::show();

}

void CFindReleaseDialog::hide() /*override*/ {

	if (g_discogs->find_release_artist_dialog) {
		::ShowWindow(g_discogs->find_release_artist_dialog->m_hWnd, SW_HIDE);
	}

	MyCDialogImpl::hide();

}

void CFindReleaseDialog::enable(bool is_enabled) /*override*/ {
	//..
}

void CFindReleaseDialog::enable_alt(bool is_enabled) {

	HWND h = GetDlgItem(IDC_RELEASE_MINI_URL_TEXT);
	::ShowWindow(h, is_enabled ? SW_SHOW : SW_HIDE);
	h = GetDlgItem(IDC_RELEASE_URL_TEXT);
	::ShowWindow(h, !is_enabled ? SW_SHOW : SW_HIDE);
	h = GetDlgItem(IDC_LABEL_RELEASE_MINI_ID);
	::ShowWindow(h, is_enabled ? SW_SHOW : SW_HIDE);
	h = GetDlgItem(IDC_LABEL_RELEASE_ID);
	::ShowWindow(h, !is_enabled ? SW_SHOW : SW_HIDE);

	HWND h1 = GetDlgItem(IDC_RELEASE_MINI_URL_TEXT);
	HWND h2 = GetDlgItem(IDC_BTN_PROCESS_RELEASE);
	HWND h3 = GetDlgItem(IDC_LABEL_RELEASE_ID);
	HWND h4 = GetDlgItem(IDC_BTN_CONFIGURE);
	HWND h5 = GetDlgItem(IDC_STATIC_FIND_REL_STATS);

	for (HWND walk = ::GetWindow(m_hWnd, GW_CHILD); walk != NULL; ) {
		HWND next = ::GetWindow(walk, GW_HWNDNEXT);
		if (is_enabled && next != h1 && next != h2 && next != h3 && next != h4 && next != h5) {
			::uEnableWindow(next, !is_enabled);
		}
		else if (!is_enabled) {
			//..
			return;
		}
		walk = next;
	}
}

// settings

void CFindReleaseDialog::pushcfg() {

	if (build_current_cfg()) {
		CONF.save(CConf::cfgFilter::FIND, conf);
		CONF.load();
	}
}

inline bool CFindReleaseDialog::build_current_cfg() {

	bool bres = false;
	bool bcheck = IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES);

	if (CONF.display_exact_matches != bcheck) {
		conf.display_exact_matches = bcheck;
		bres |= true;
	}

	conf.find_release_dlg_flags &= ~FilterFlag::RoleMainAT;
	if ((CONF.find_release_filter_flag & FilterFlag::Versions) != (conf.find_release_filter_flag & FilterFlag::Versions)) {
		bres |= true;
	}
	if ((CONF.find_release_filter_flag & FilterFlag::RoleMain) != (conf.find_release_filter_flag & FilterFlag::RoleMain)) {
		bres |= true;
	}

	//bind artist profile panel
	size_t attach_flagged = (IsDlgButtonChecked(IDC_CHK_RELEASE_SHOW_PROFILE) == BST_CHECKED) ?
		FLG_PROFILE_DLG_SHOW : 0;

	size_t open_flagged = g_discogs->find_release_artist_dialog ? FLG_PROFILE_DLG_ATTACHED : 0;

	conf.find_release_dlg_flags &= ~(FLG_PROFILE_DLG_SHOW | FLG_PROFILE_DLG_ATTACHED);
	conf.find_release_dlg_flags |= (attach_flagged | open_flagged);

	int mask = ~(~0 << 3);
	if ((CONF.find_release_dlg_flags & mask) != (conf.find_release_dlg_flags & mask)) {
		bres |= true;
	}

	return bres;
}

void CFindReleaseDialog::init_cfged_dialog_controls() {

	// TEXT BOX RETURN OVERRIDE

	set_enter_key_override(conf.release_enter_key_override);

	//INIT HISTORY, HISTORY OVERRIDE

	size_t max_items = LOWORD(conf.history_enabled_max);

	if (conf.history_enabled()) {
		m_oplogger.init(conf.history_enabled(), max_items);
	}

	//init artist profile panel
	if (conf.find_release_dlg_flags & flg_fr::FLG_PROFILE_DLG_SHOW) {

		uButton_SetCheck(m_hWnd, IDC_CHK_RELEASE_SHOW_PROFILE, true);

		if (conf.find_release_dlg_flags & flg_fr::FLG_PROFILE_DLG_ATTACHED) {

			if (!g_discogs->find_release_artist_dialog) {

				// new profile dlg
				g_discogs->find_release_artist_dialog = 
					fb2k::newDialog<CFindReleaseArtistDialog>(core_api::get_main_window(), SW_HIDE);
			}
		}
	}

	// tree stats

	if (conf.find_release_dlg_flags & flg_fr::FLG_SHOW_RELEASE_TREE_STATS) {
		print_root_stats(m_row_stats, false, true, CONF.awt_get_alt_mode());
	}
	else {
		pfc::string8 artist_name = m_alist.Get_Artist() ? m_alist.Get_Artist()->name : pfc::string8();
		pfc::string8 artist_id = m_alist.Get_Artist() ? m_alist.Get_Artist()->id : pfc::string8();
		rppair row_stats{ std::pair("",""), std::pair(artist_name, artist_id) };

		print_root_stats(row_stats, /*overwrite*/ !m_row_stats.second.first.get_length());
	}
}

// message map

LRESULT CFindReleaseDialog::OnButtonNext(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	pfc::string8 release_id;
	release_id = trim(uGetWindowText(m_edit_release).c_str());

	if (discogger_search::valid_release_id(release_id.c_str()) ||
		id_from_url(m_edit_release, release_id)) {
		trigger_release(release_id);
	}
	else {
		uMessageBox(m_hWnd, "Enter a valid Discogs release ID or release URL.",
			"foo_discogger: Invalid release", MB_APPLMODAL | MB_ICONWARNING);
	}

	return TRUE;
}

// Open the selected artist's releases on a genuine list-row double-click,
// using the same path as Enter. The notification is sent to this dialog,
// not to the list's own WTL message map.
LRESULT CFindReleaseDialog::OnResultHelp(int, LPNMHDR hdr, BOOL& handled) {
    handled = FALSE;
    if (!hdr || hdr->hwndFrom != ::GetPropW(m_hWnd, L"Discogger.Help")) return 0;
    auto* request = reinterpret_cast<NMTTDISPINFOW*>(hdr);
    const auto child = reinterpret_cast<HWND>(hdr->idFrom);
    bool available = false;
    if (child == ::GetDlgItem(m_hWnd, IDC_RELEASE_TREE)) {
        available = ::SendMessageW(child, TVM_GETCOUNT, 0, 0) != 0;
    } else if (child == ::GetDlgItem(m_hWnd, IDC_ARTIST_LIST)) {
        const auto rows = m_alist.Get_Artists();
        available = rows.get_count() != 0;
        for (const auto& row : rows) {
            if (!row || row->id.is_empty() || row->id.equals("0")) {
                available = false;
                break;
            }
        }
    } else return 0;
    // Never cache dynamic text across a new query or filter.
    request->szText[0] = 0;
    request->lpszText = available ? reinterpret_cast<LPWSTR>(request->lParam) : request->szText;
    handled = TRUE;
    return 0;
}

LRESULT CFindReleaseDialog::OnArtistListDoubleClick(
    int /*idCtrl*/, LPNMHDR hdr, BOOL& bHandled) {
    bHandled = FALSE;
    if (hdr == nullptr || hdr->hwndFrom != m_artist_list ||
        hdr->code != NM_DBLCLK)
        return 0;

    const auto* item = reinterpret_cast<const NMITEMACTIVATE*>(hdr);
    if (!discogger_ui::should_load_artist_on_double_click(
            item->iItem, m_alist.GetFirstSelected(),
            m_alist.Get_Artists().get_count()))
        return 0;

    bHandled = TRUE;
    m_alist.Default_Action();
    return 0;
}

//from Enter key hook

bool CFindReleaseDialog::ForwardVKReturn()
{
	HWND hwnd = GetFocus();

	if (hwnd == m_artist_list) {

		m_alist.Default_Action();
		return true;

	}
	else if (hwnd == m_release_tree) {

		m_dctree.vkreturn_test_master_expand_release();

		//want return
		return true;
	}
	return false;
}

bool OAuthCheck(const foo_conf& conf) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
	// The protected Windows QA runner injects all four values in memory. The
	// disposable GUI may search without persisting tokens to Discogger config.
	const char* runner = std::getenv("GITHUB_ACTIONS");
	const char* key = std::getenv("DISCOGS_OAUTH_CONSUMER_KEY");
	const char* secret = std::getenv("DISCOGS_OAUTH_CONSUMER_SECRET");
	const char* access = std::getenv("DISCOGS_OAUTH_ACCESS_TOKEN");
	const char* access_secret = std::getenv("DISCOGS_OAUTH_TOKEN_SECRET");
	if (runner && std::strcmp(runner, "true") == 0 &&
		key && *key && secret && *secret && access && *access &&
		access_secret && *access_secret) return true;
#endif

	if (!g_discogs->gave_oauth_warning && (!conf.oauth_token.get_length() || !conf.oauth_token_secret.get_length())) {

		g_discogs->gave_oauth_warning = true;

		if (!g_discogs->configuration_dialog) {
			static_api_ptr_t<ui_control>()->show_preferences(guid_pref_page);
		}

		if (CConfigurationDialog* dlg = g_discogs->configuration_dialog) {
			dlg->show_oauth_msg("Enter your personal token on the Account tab.", true);
			::SetFocus(dlg->m_hWnd);
		}
		return false;
	}
	return true;
}

// on init dialog

#define OVRCEDIT
#define VKHOOK


void CFindReleaseDialog::SetSearchMode(SearchMode sm) { m_query_mode = sm; }
size_t CFindReleaseDialog::GetSearchMode() { return m_query_mode; }

void CFindReleaseDialog::SetSearchModeFlag(SearchMode sm, bool enabled) {

	if (enabled) {
		m_query_mode |= sm;
	}
	else {
		m_query_mode &= ~sm;
	}

	if (m_query_mode) {
		conf.find_release_filter_flag |= FilterFlag::RoleMainAT;
	}
	else {
		conf.find_release_filter_flag &= ~FilterFlag::RoleMainAT;
	}
}

void CFindReleaseDialog::SetSearchModeText(const pfc::string8 msg, bool mode_prefix,
    std::uint64_t result_ticket, std::uint64_t* issued_publication) {

	pfc::string8 buffer;

	if (mode_prefix) {
		if (msg.length()) {
			buffer << GetSearchModeMsg();
			if (buffer.get_length()) buffer << ": ";
			buffer << msg;
		}
	}
	else {
		buffer = msg;
	}

    const auto owner = m_workflow_owner.ticket();
    const HWND dialog_window = m_hWnd;
    const HWND status_window = m_static_search_msg;
    const auto publication = m_search_status_epoch.begin();
    if (issued_publication) *issued_publication = publication;
    const auto release_edit = current_release_edit_request();
    const auto filter = current_filter_request();
    const auto input_edit = m_search_input_edit_epoch.current();
    pfc::string8 query;
    if (result_ticket) query = uGetWindowText(m_edit_artist);
    fb2k::inMainThread2([this, owner, dialog_window, status_window, publication,
                        result_ticket, release_edit, filter, input_edit, query, buffer] {
        // HWND and a control ID are not an instance witness. Never dereference
        // a replaced dialog; an older queued status must not replace a newer
        // search (even if the original native HWND was reused).
        if (owner.expired() || !g_discogs || g_discogs->find_release_dialog != this ||
            !::IsWindow(dialog_window) || m_hWnd != dialog_window ||
            m_static_search_msg != status_window ||
            !m_search_status_epoch.matches(publication) ||
            !::IsWindow(status_window) || ::GetParent(status_window) != dialog_window ||
            ::GetDlgCtrlID(status_window) != IDC_STATIC_FIND_REL_SEARCH_STATS)
            return;
        if (result_ticket && (!is_current_search_request(result_ticket) ||
            !m_search_input_edit_epoch.matches(input_edit) ||
            release_edit != current_release_edit_request() ||
            filter != current_filter_request() || !::IsWindow(m_edit_artist) ||
            !query.equals(uGetWindowText(m_edit_artist))))
            return;
        uSetWindowText(status_window, buffer);
    });
}

pfc::string8 CFindReleaseDialog::GetSearchModeMsg() {

	pfc::string8 msg;
	if (m_query_mode == SearchMode::DEFAULT_SEARCH) {
		msg = "";
	}
	else {
		if (m_query_mode & SearchMode::AT) {
			msg = "Query results";
			if (m_query_mode & SearchMode::VA) {
				msg = "Query results (VA)";
			}
		}
		else if (m_query_mode & SearchMode::VA) {
			//todo
			msg = "VA album artist";
			if (!m_tracer.has_master()  && !m_tracer.has_release()) {
				msg << ", try searching for 'artist=various && title= the title'";
			}
		}
	}

	return msg;
}

bool CFindReleaseDialog::GetCustomQueryTF(pfc::string8& frm_custom_tf) {

	pfc::string8 custom_tf;
	if (conf.on_init_query_tf.get_length()) {

		//script formatter

		file_info_impl info;
		m_items[0]->get_info(info);
		fake_threaded_process_status fake_status;
		titleformat_hook_impl_multiformat hook(fake_status, nullptr, nullptr, nullptr, nullptr);
		hook.set_va_csv(conf.various_prefixes);

		//

		try {
			m_query_custom_script->run_hook(m_items[0]->get_location(), &info, &hook, custom_tf, nullptr);
		}
		catch (...) {
			pfc::string8 msg("Error running custom search query title-format: ");
			msg << conf.on_init_query_tf;
			log_msg(msg);
			return false;
		}

		QueryDefMap qdm_temp;
		if (search_query::TextToMap(custom_tf, qdm_temp)) {
			pfc::string8 chk_artist_va(qdm_temp.at("artist=").first.c_str());
			bool bsani = search_query::sanitize_various_artists_with_csv(conf.various_prefixes.c_str(), chk_artist_va);
			if (bsani) {
				qdm_temp.at("artist=").first = chk_artist_va;
				qdm_temp.at("artist=").second = chk_artist_va;
				std::pair<std::string, std::string> exp_pair = {};
				search_query::MapToText(qdm_temp, exp_pair, false);
				custom_tf = exp_pair.first.c_str();
			}
		}
		frm_custom_tf = custom_tf;
		return true;

	}
	return false;
}

void CFindReleaseDialog::UpdateSearchModeDisplayMode(const char* artist) {

    const auto owner = m_workflow_owner.ticket();
    const HWND dialog = m_hWnd;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->find_release_dialog == this &&
            ::IsWindow(dialog) && m_hWnd == dialog;
    };
    if (!live()) return;
	bool b_AT = (bool)(m_query_mode & SearchMode::AT);

	::EnableWindow(m_chkbox_rolemain, !b_AT);
    if (!live()) return;
    // A worker completion must not overwrite edits made after dispatch.
    if (artist && !::GetWindowTextLengthW(m_edit_artist) && ::GetFocus() != m_edit_artist)
        uSetWindowText(m_edit_artist, artist);
    if (!live()) return;
    m_search_status_epoch.begin(); // synchronous status supersedes an older queued hint
    uSetWindowText(m_static_search_msg, GetSearchModeMsg());
}

void CFindReleaseDialog::InvalidateSearchDisplay(bool list_tree) {

	bool b_AT = (bool)(m_query_mode & SearchMode::AT);
	::EnableWindow(m_chkbox_rolemain, !b_AT);

	::InvalidateRect(m_edit_artist, NULL, TRUE);
	::InvalidateRect(m_static_search_msg, NULL, TRUE);
	::InvalidateRect(m_chkbox_rolemain, NULL, TRUE);
	if (list_tree) {
		::InvalidateRect(m_artist_list, NULL, TRUE);
		::InvalidateRect(m_release_tree, {0}, TRUE);
	}
}

void CFindReleaseDialog::UpdateSearchQueryHasRun(const pfc::string8 expression) {

	m_search_expression = expression;

	m_qdm_search_query = {};
	search_query::TextToMap(expression, m_qdm_search_query);
}

void CFindReleaseDialog::UpdateSearchArtistHasRun(const pfc::string8 artist) {

	m_search_artist = artist;

}

void CFindReleaseDialog::GetCurrentExpression(pfc::string8& out) {
	out = m_search_expression;
}

void CFindReleaseDialog::GetCurrentSearchArtist(pfc::string8& out) {
	out = m_search_artist;
}


//

//     O N    I N I T   

//


LRESULT CFindReleaseDialog::OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    discogger_help::install(m_hWnd, IDD_DIALOG_FIND_RELEASE);
    g_discogs->find_release_dialog = this;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
	discogger_live_search_qa::reset(); // New native dialog, not each search invocation.
#endif

	SetIcon(g_discogs->icon);

	enable_alt(CONF.awt_get_alt_mode());

	if (CONF.awt_get_alt_mode()) {
		m_edit_release = GetDlgItem(IDC_RELEASE_MINI_URL_TEXT);
	}
	else {
		m_edit_release = GetDlgItem(IDC_RELEASE_URL_TEXT);
	}

	m_edit_artist = GetDlgItem(IDC_EDIT_SEARCH);
	m_edit_filter = GetDlgItem(IDC_EDIT_FILTER);
	m_release_tree = GetDlgItem(IDC_RELEASE_TREE);

	m_static_search_msg = GetDlgItem(IDC_STATIC_FIND_REL_SEARCH_STATS);

	m_chkbox_rolemain = GetDlgItem(IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN);

	ceqwb_artist_search.SubclassWindow(m_edit_artist);
	cewb_release_filter.SubclassWindow(m_edit_filter);
	cewb_release_url.SubclassWindow(m_edit_release);

	set_history_key_override();

	//fix wine light theme
	set_conditioned_invalidation();

	cewb_release_filter.SetEnterEscHandlers();
	ceqwb_artist_search.SetEnterEscHandlers();
	cewb_release_url.SetEnterEscHandlers();

    // Some hosts route an edit key directly to the subclass. Defer destruction
    // until the edit has returned from its window procedure.
    for (HWND field : { static_cast<HWND>(m_edit_artist), static_cast<HWND>(m_edit_filter), static_cast<HWND>(m_edit_release) })
        ::SetWindowSubclass(field, SearchEscapeProc, 1, 0);

	COLORREF link_color = get_hyper_link_color(m_dark.IsDark());

	//first override ext. style
	m_artist_link.SetHyperLinkExtendedStyle(0, HLINK_UNDERLINED);
	m_artist_link.SetHyperLinkExtendedStyle(HLINK_NOTUNDERLINED, HLINK_NOTUNDERLINED);
	m_artist_link.SetHyperLinkExtendedStyle(HLINK_SINGLELINE, HLINK_SINGLELINE);
	m_artist_link.SetHyperLinkExtendedStyle(HLINK_NOTOOLTIP, HLINK_NOTOOLTIP);
	//then subclass
	m_artist_link.SubclassWindow(GetDlgItem(IDC_STATIC_FIND_REL_STATS));
	//then set colors
	m_artist_link.m_clrLink = link_color;
	m_artist_link.m_clrVisited = link_color;

	// init tracer

	metadb_handle_ptr item = m_items[0];
	m_tracer.init_tracker_tags(m_items);

	// track album, artist, album artist and track title

	item->format_title(nullptr, m_frm_artist, m_artist_name_script, nullptr);
	item->format_title(nullptr, m_frm_album_artist, m_album_artist_script, nullptr);
	item->format_title(nullptr, m_frm_album, m_album_name_script, nullptr);
	item->format_title(nullptr, m_frm_track_title, m_track_title_script, nullptr);

	pfc::string8 bk_frm_album = m_frm_album;
	pfc::string8 bk_frm_track_title = m_frm_track_title;

	// todo: clean up and move all query related calculations to a function

	// CUSTOM QUERY TITLE FORMAT

	pfc::string8 frm_custom_tf;
	GetCustomQueryTF(frm_custom_tf);

	bool skip_all = false;

	// On init query enabled
	const bool configured_query = (conf.on_init_query_flags & InitQueryMng::INIT_QUERY_FLAG_ENABLED) != 0;
    const bool single = m_items.get_count() == 1 && !CONF.awt_get_alt_mode();
    const bool performer = single && m_frm_artist.get_length();
    const bool sampler = performer && m_frm_album_artist.get_length() &&
        !pfc::stringLite::g_equalsCaseInsensitive(m_frm_artist, m_frm_album_artist);
    // Keep the real album artist in the tags and explicit custom expressions.
    // The automatic single-track query uses the performer, not the DJ.
    const bool custom_query = configured_query && (conf.on_init_query_flags & InitQueryMng::INIT_QUERY_CUST_TF_ENABLED);
    const bool guided = performer && (m_manual_search || !configured_query || (sampler && !custom_query)) &&
        (m_frm_track_title.get_length() || m_frm_album.get_length());
    bool cfg_on_init_query_enabled = configured_query || guided;
	bool cfg_on_init_query_artist_as_credit = conf.on_init_query_flags & InitQueryMng::INIT_QUERY_ART_AS_CRED_IN_VA;
	bool cfg_on_init_query_custom_tf_enabled = conf.on_init_query_flags & InitQueryMng::INIT_QUERY_CUST_TF_ENABLED;

	// VA autoload (requires artist ids)
	bool bva_auto_load = !(conf.skip_mng_flag & SkipMng::RELEASE_DLG_VA_AUTO_LOAD);
	bva_auto_load &= m_tracer.is_multi_artist() && !guided; // bva_in_frm_title;

	//init tree filter options - versions and main role checkboxes

	if (conf.find_release_filter_flag & FilterFlag::Versions) {
		uButton_SetCheck(m_hWnd, IDC_CHK_FIND_RELEASE_FILTER_VERS, true);
	}
	if (conf.find_release_filter_flag & FilterFlag::RoleMain) {
		uButton_SetCheck(m_hWnd, IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN, true);
	}

	// album artist or artist name

	const bool artist = m_frm_album_artist.get_length() || m_frm_artist.get_length();

	pfc::string8 strArtistFromTitle;
	pfc::string8 strTitleFromTitle;

	pfc::string8 pfx = has_csv_prefix(m_frm_album_artist, conf.various_prefixes, true, false);
	if (pfx.get_length()) {
		m_frm_album_artist.replace(pfx, "various");
	}
	else {
		pfx = has_csv_prefix(m_frm_album_artist, conf.various_prefixes, false, true);
		if (pfx.get_length()) m_frm_album_artist.replace(pfx, "various");
	}

	bool done = search_query::sanitize_various_artists_with_csv(conf.various_prefixes.c_str(), m_frm_album_artist);
	pfc::string8 frm_sani_artist(m_frm_artist);
	done = search_query::sanitize_various_artists_with_csv(conf.various_prefixes.c_str(), m_frm_artist);

	pfc::string8 out;
	const auto& initial_artist = performer ? m_frm_artist : m_frm_album_artist;
    pfc::string8 tmp_edit_artist_route = initial_artist;
	pfc::string8 tmp_edit_artist = m_frm_album_artist;
	pfc::string8 tmp_edit_artist_no_query = initial_artist;

	std::pair<std::string, std::string> exp_pair ={};
	std::pair<std::string, std::string> exp_pair_all = {};

	bool b_is_various = !guided && m_frm_album_artist.equals("various");

	if (cfg_on_init_query_enabled && !bva_auto_load) {

		bool bres = false;

		if (guided) {
            // A sampler performer is a credit, while the DJ can be the release artist.
            if (sampler && m_frm_album.get_length() && m_frm_track_title.get_length()) {
                out << "credit= " << m_frm_artist << " & track= " << m_frm_track_title
                    << " & title= " << m_frm_album;
            } else {
                out << "artist= " << m_frm_artist;
                if (m_frm_album.get_length()) {
                    const auto discovery = discogger_search::guided_collection_title(
                        m_frm_album.c_str(), m_frm_track_title.c_str());
                    out << " & title= " << discovery.c_str();
                }
                else out << " & track= " << m_frm_track_title;
            }
            bres = true;
        }
        else if (cfg_on_init_query_custom_tf_enabled) {
            out = frm_custom_tf;
			bres = true;
		}
		else {
			//todo:
			size_t def_ndx = conf.on_init_query_def;
			bres = search_query::GetSuggestion(initial_artist, m_frm_artist, m_frm_album, m_frm_track_title, frm_sani_artist, "", def_ndx, out);
		}

		m_qdm_search_query.clear();
		search_query::TextToMap(out, m_qdm_search_query);

		if (bres) {

			if (b_is_various && !guided && !cfg_on_init_query_custom_tf_enabled) {
				if (m_qdm_search_query.at("artist=").first.size()) {

					QueryDefMap qdm_temp;
					search_query::TextToMap(out, qdm_temp);

					// swap artist to credit if artist is not a va polizone?

					pfc::string8 pfx_va_polyzone;
					pfx_va_polyzone = has_csv_prefix(m_frm_artist, conf.various_prefixes, true, false);
					if (!pfx_va_polyzone.get_length())
						pfx_va_polyzone = has_csv_prefix(m_frm_artist, conf.various_prefixes, true, true);

					if (!pfx_va_polyzone.get_length()) {
						qdm_temp.at("credit=").first = m_frm_artist;
						qdm_temp.at("credit=").second = urlEscape(m_frm_artist);
					}

					//diff 
					bres = search_query::MapToText(qdm_temp, exp_pair, false);
					m_qdm_search_query.clear();
					search_query::TextToMap(exp_pair.first.c_str(), m_qdm_search_query);
				}
				else {
					if (!m_qdm_search_query.at("title=").first.size()) {
						m_qdm_search_query.at("artist=").first = "various";
						m_qdm_search_query.at("artist=").second = "various";
					}
				}
			}
		}

		if (bres) {
			if (search_query::IsMinimal(m_qdm_search_query)) {
				search_query::MapToText(m_qdm_search_query, exp_pair_all, true);
				tmp_edit_artist_route = exp_pair_all.second.c_str();
				search_query::MapToText(m_qdm_search_query, exp_pair, false);
				tmp_edit_artist = exp_pair.first.c_str();
			}
		}

		SetSearchModeFlag(SearchMode::AT, search_query::IsMinimal(m_qdm_search_query)/*IsRunnable(tmp_edit_artist)*/);

	}
	else {
		//...
	}

	SetSearchModeFlag(SearchMode::VA_AUTO_LOAD, bva_auto_load);
	SetSearchModeFlag(SearchMode::VA, b_is_various && !guided);

	//init artist search/release ID textboxes

	pfc::string8 rel_id;

	if (CONF.awt_get_alt_mode()) {

		file_info_impl finfo;
		metadb_handle_ptr item = m_items[0];
		item->get_info(finfo);

		pfc::string8 id;
		bool bwid = g_discogs->file_info_get_tag(item, finfo, "WWW", id);

		if (m_tracer.has_release()) {
			if (bwid) {
				rel_id = id;
			}
			else {
				id << m_tracer.release_id;
			}
		}
		else
		{
			if (bwid) {
				rel_id = id;
				if (id_from_url(m_edit_release, id)) {
					m_tracer.release_id = std::atoi(id);
					m_tracer.release_tag = true;
					uSetWindowText(m_edit_release, rel_id);
				}
			}
		}

		if (bwid) {
			rppair rpp(std::pair("", ""), std::pair(rel_id, rel_id));
			print_root_stats(rpp, false, false, true);
		}
	}
	else {
		if (m_tracer.has_release()) {
			rel_id << m_tracer.release_id;
		}
	}
	// set dlg title
	uSetWindowText( m_hWnd, bk_frm_album.get_length() ? bk_frm_album.get_ptr() : "Find releases");

	if (cfg_on_init_query_enabled && m_query_mode & SearchMode::AT) {
		search_query::MapToText(m_qdm_search_query, exp_pair, false);
		uSetWindowText(m_edit_artist, exp_pair.first.c_str()); 
	}
	else {
		uSetWindowText(m_edit_artist, tmp_edit_artist_no_query);
	}

	// dlg resize and dimensions

	DlgResize_Init(mygripp.enabled, true);

	if (CONF.awt_get_alt_mode()) {

		cfg_dialog_position_find_release_mini_dlg.AddWindow(m_hWnd);
	}
	else {
		cfg_dialog_position_find_release_dlg.AddWindow(m_hWnd);
	}

	HWND wndReplace = ::GetDlgItem(m_hWnd, IDC_ARTIST_LIST);
	m_alist.CreateInDialog(*this, IDC_ARTIST_LIST, wndReplace);
	m_alist.InitializeHeaderCtrl(HDS_HIDDEN);

	m_artist_list = m_alist.m_hWnd;

	if (CONF.awt_get_alt_mode()) {
		::ShowWindow(m_alist, SW_HIDE);
	}
	else {
		m_alist.Inititalize();
		m_dctree.Inititalize(m_release_tree, m_edit_filter, m_edit_release, m_items, m_frm_album /*ALBUM*/);
	}

	SetWindowSubclass(m_artist_list, EnterKeySubclassProc, 0, 0);
	SetWindowSubclass(m_release_tree, EnterKeySubclassProc, 0, 0);

	// dark mode

	init_cfged_dialog_controls();

	m_dark.AddDialog(m_hWnd);
	m_dark.AddControls(m_hWnd);

	CustomFont(m_hWnd, HIWORD(conf.custom_font));
	Invalidate(true);

	{
		bool brelease_ided = m_tracer.release_tag && m_tracer.release_id != pfc_infinite;
		bool bskip_ided = conf.skip_mng_flag & SkipMng::RELEASE_DLG_IDED;



		if (CONF.awt_get_alt_mode()) {
			//do not route artist
		}
		else {

			bool broute = false;
			bool broute_idded = false;

			if (!(bskip_ided && brelease_ided)) {

				//route
				broute = true;
				broute_idded = m_tracer.artist_tag && !sampler && !(m_query_mode & SearchMode::AT);
			}
            // Direct release lookup owns the initial worker. Do not start
            // an artist worker which could lock it out during WM_INITDIALOG.
			bool va_no_id = m_query_mode & SearchMode::VA && !broute_idded && !search_query::isVAQueryMinimal(m_qdm_search_query);
			if (va_no_id) {
				SetSearchModeText("Use query syntax 'artist= various && title= ...' or enter an individual artist/appearance.", false);
			}

			//do not route 'VA without ids
			broute &= !va_no_id;

			if (broute && !m_manual_search && (!guided || (m_query_mode & SearchMode::AT))) {
				//todo_ rev tmp
				pfc::string8 artist_meta;
				if (tmp_edit_artist_route.get_length()) {
					artist_meta = tmp_edit_artist_route;
				}
				else {
					artist_meta = trim(uGetWindowText(m_edit_artist));
				}

				if (artist_meta.get_length()) {
					route_artist_search(artist_meta, false, broute_idded);
				}
			}
		}
	}

	//..

	//album filter textbox

	block_filter_box_events(true);

	if (m_query_mode & SearchMode::AT) uSetWindowText(m_edit_filter, "");
    else uSetWindowText(m_edit_filter, strTitleFromTitle.get_length() ? strTitleFromTitle : m_frm_album);

	block_filter_box_events(false);

	if (m_manual_search) {
        uSetWindowText(m_edit_filter, "");
        uSetWindowText(m_edit_release, "");
        SetSearchModeText("Search by artist and title, or paste a release ID and click Next.", false);
    }
    if (OAuthCheck(conf)) {

		bool brelease_ided = m_tracer.release_tag && m_tracer.release_id != pfc_infinite;
		bool bskip_ided = conf.skip_mng_flag & SkipMng::RELEASE_DLG_IDED;

		// Only the standard flow may restore the file release ID.
		if (!m_manual_search && !CONF.awt_get_alt_mode()) {
			pfc::string8 rel_id;
			if (brelease_ided) {
				rel_id << m_tracer.release_id;
			}
			uSetWindowText(m_edit_release, rel_id);
		}

		if (!m_manual_search && !CONF.awt_get_alt_mode() && bskip_ided && brelease_ided) {

			//.. skip find release dialog
			// Keep a usable owner until matching has actually opened.
            show();
            trigger_release(std::to_string(m_tracer.release_id).c_str());

			//..

			return FALSE;
		}
		else {

			show();

			//default buttons

			UINT default_button = 0;
			if (m_manual_search) {
                default_button = IDC_EDIT_SEARCH;
            }
            else if (m_tracer.has_amr() || m_tracer.release_tag) {
				default_button = IDC_BTN_PROCESS_RELEASE;
			}
			else if (!artist) {
				default_button = IDC_EDIT_SEARCH;
			}
			else if (artist) {
				default_button = IDC_BTN_SEARCH;
			}

			if (default_button) {
				uSendMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)(HWND)GetDlgItem(default_button), TRUE);
			}
			else {
				uSendMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)(HWND)cewb_release_filter, TRUE);
			}
		}
	}
	else {
		// OAuthCheck failed
		show();

	}

	//prevent default control focus
	return FALSE;
}

LRESULT CFindReleaseDialog::OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    m_workflow_owner.close(); // Invalidate before any reentrant teardown.

    if (g_discogs && g_discogs->find_release_dialog == this) g_discogs->find_release_dialog = nullptr;
    pushcfg();
    if (g_discogs) {
        //destroy artist panel instance
		if (g_discogs->find_release_artist_dialog
			&& (conf.find_release_dlg_flags & (FLG_PROFILE_DLG_SHOW | FLG_PROFILE_DLG_ATTACHED)) == (FLG_PROFILE_DLG_SHOW | FLG_PROFILE_DLG_ATTACHED)) {
			g_discogs->find_release_artist_dialog->DestroyWindow();
		}
	}

	if (!CONF.awt_get_alt_mode()) {
		cfg_dialog_position_find_release_dlg.RemoveWindow(m_hWnd);
	}
	else {
		cfg_dialog_position_find_release_mini_dlg.RemoveWindow(m_hWnd);
	}

	KillTimer(KTypeFilterTimerID);

	return FALSE;
}

LRESULT CFindReleaseDialog::OnButtonSearch(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
	discogger_live_search_qa::button.fetch_add(1);
	const HWND live_edit = ::GetDlgItem(m_hWnd, IDC_EDIT_SEARCH);
	discogger_live_search_qa::input_member_valid.store(::IsWindow(m_edit_artist) ? 1u : 0u);
	discogger_live_search_qa::input_hwnd_match.store(live_edit == m_edit_artist ? 1u : 0u);
	discogger_live_search_qa::input_member_length.store(static_cast<unsigned>(::GetWindowTextLengthW(m_edit_artist)));
	discogger_live_search_qa::input_live_length.store(static_cast<unsigned>(::GetWindowTextLengthW(live_edit)));
#endif

	// Stage each input privately. A rejected or blank search must retain
	// the last successful query, mode, filter state and result epoch.
	QueryDefMap candidate_query = {};

	//todo: move search query related 
	pfc::string8 trot_text = trim(uGetWindowText(m_edit_artist));
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
	discogger_live_search_qa::input_nonempty.store(trot_text.get_length() ? 1u : 0u);
	if (trot_text.get_length()) discogger_live_search_qa::input_nonempty_calls.fetch_add(1);
	else discogger_live_search_qa::input_empty_calls.fetch_add(1);
#endif

	bool bva_in_artist = false;
	bva_in_artist |= pfc::stringLite::g_equalsCaseInsensitive(trot_text, "various");
	bva_in_artist |= pfc::stringLite::g_equalsCaseInsensitive(trot_text, "various artists");

	if (!trot_text.get_length()) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
		discogger_live_search_qa::early_exit.store(1);
#endif
        SetSearchModeText("Enter an artist, search query or Discogs link. Existing results have not changed.", false);
        return FALSE;
	}

	bool bid = false;

	const bool query_from_url = search_query::UrlToMap(trot_text, candidate_query);
	if (query_from_url) {
		std::pair<std::string, std::string> exp_pair;
		search_query::MapToText(candidate_query, exp_pair, false);
		trot_text = exp_pair.first.c_str();
	}

	// UrlToMap populates its own temporary fields; TextToMap requires a fresh
	// empty map (and asserts this in debug hosts). Never reuse URL parser state.
	candidate_query = {};
	bool bquery = search_query::TextToMap(trot_text, candidate_query);
	bquery &= search_query::IsMinimal(candidate_query);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
	discogger_live_search_qa::parsed_fields.store(static_cast<unsigned>(search_query::CountAvailableFields(candidate_query)));
	discogger_live_search_qa::query_minimal.store(search_query::IsMinimal(candidate_query) ? 1u : 0u);
	discogger_live_search_qa::query_detected.store(bquery ? 1u : 0u);
	discogger_live_search_qa::alt_mode.store(CONF.awt_get_alt_mode() ? 1u : 0u);
#endif

	bool bquery_type_uncompleted = search_query::CountAvailableFields(candidate_query) >= 1 && !search_query::IsMinimal(candidate_query);

	if (bquery_type_uncompleted) {

		pfc::string8 hint = search_query::IsMinimalHint(candidate_query);
		SetSearchModeText(hint, false);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
		discogger_live_search_qa::early_exit.store(2);
#endif

		//..

		return FALSE;

		//..
	}

	// Commit the active mode only after all rejection paths have passed.

	pfc::string8 qartist = candidate_query.at("artist=").first.c_str();
	bool bqdm_various = pfc::stringLite::g_equalsCaseInsensitive("various", qartist);

	if (bva_in_artist && !bqdm_various) {

		SetSearchModeText("Use query syntax 'artist= various && title= ...' or enter an individual artist / appearance.", false);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
		discogger_live_search_qa::early_exit.store(3);
#endif

		//..
		return FALSE;
		//..
	}


	if (bquery) {

		std::pair<std::string, std::string> exp_pair;
		bool bres = search_query::MapToText(candidate_query, exp_pair, false, false);

		if (!exp_pair.first.compare(m_search_expression)) {

			log_msg("Query explicitly retried.");
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
			discogger_live_search_qa::repeat_query.store(1);
#endif
		}

		if (bres) {

			// The API has no need for the GUI-only default type=all filter.
			search_query::MapToText(candidate_query, exp_pair, false, false);
			pfc::string8 artist_meta_scaped = exp_pair.second.c_str();

			trot_text = artist_meta_scaped;

			if (CONF.awt_get_alt_mode()) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
				discogger_live_search_qa::early_exit.store(5);
#endif

				//..

				return FALSE;

				//..
			}
		}
	}
	else {

		if (trot_text.equals(m_search_artist)) {

			log_msg("Artist search explicitly retried.");
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
			discogger_live_search_qa::repeat_query.store(1);
#endif
		}

		bid = id_from_url(m_edit_artist, trot_text);

	}

	if (trot_text.get_length()) {
		// Publish the validated search snapshot once, immediately before dispatch.
		m_qdm_search_query = std::move(candidate_query);
		m_query_mode = 0;
		SetSearchModeFlag(SearchMode::VA, bqdm_various);
		SetSearchModeFlag(SearchMode::AT, search_query::IsMinimal(m_qdm_search_query));
		if (!bquery) m_search_expression = "";
		if (query_from_url) uSetWindowText(m_edit_artist, trot_text);

		// hint display the preffix 'Query results'
		SetSearchModeText("");

		#if defined(DISCOGGER_RUNNER_MEDIA_QA)
		discogger_live_search_qa::routed.store(1);
		#endif
        // Shift+Search and Shift+Enter force a new response generation.
        if ((::GetKeyState(VK_SHIFT) & 0x8000) != 0 && discogs_interface)
            discogs_interface->fetcher->clear_search_cache();
		// Never carry an old release into a new explicit search, even on failure.
        // A cache hit can reuse the same HTREEITEM. Drop the old caret
        // before clearing its ID so choosing that row emits TVN_SELCHANGED.
        if (::IsWindow(m_release_tree) && TreeView_GetSelection(m_release_tree))
            TreeView_SelectItem(m_release_tree, nullptr);
        if (::IsWindow(m_edit_release)) uSetWindowText(m_edit_release, "");
        m_dispatched_query = uGetWindowText(m_edit_artist);
        m_dispatched_release_edit = current_release_edit_request();
        m_dispatched_filter = current_filter_request();
        m_completed_search = 0;
        m_refresh_ticket = 0;
        route_artist_search(trot_text, true, bid);

	}
	else {

		SetSearchModeText("to check syntax, right click on this message for examples.");
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
		discogger_live_search_qa::early_exit.store(7);
#endif

	}
	return FALSE;
}

void CFindReleaseDialog::on_get_artist_done(cupdRelSrc updsrc, Artist_ptr& artist) {

    // Discard an obsolete selection callback before it can consume the
    // pending artist ID or refresh the tree for a newer request.
    if (updsrc == updRelSrc::ArtistProfile && updsrc.profile_ticket != 0 &&
        !m_profile_request_epoch.matches(updsrc.profile_ticket)) return;

	if (updsrc != updRelSrc::ArtistSearchAT && updsrc != updRelSrc::Undef) {

		auto list_artist_p = m_alist.Get_Selected_Id();
		bool selection_ok = !list_artist_p.get_length() || list_artist_p.equals(artist->id);
        if (updsrc == updRelSrc::ArtistList) {
            const auto completed_id = artist ? discogger_ui::artist_id_or_invalid(artist->id.get_ptr(), true) : pfc_infinite;
            const auto selected_id = discogger_ui::artist_id_or_invalid(list_artist_p.get_ptr(), true);
            std::lock_guard<std::mutex> guard(m_loading_selection_rw_mutex);
            selection_ok = discogger_ui::accept_artist_list_completion(
                completed_id, selected_id, m_loading_selection_id, pfc_infinite);
        }

		if (!selection_ok) {
			//..
			return;
			//..
		}
	}

	m_alist.on_get_artist_done(updsrc, artist);

	if (!m_query_mode && !artist.get()) {
		return;
	}

	cupdRelSrc cupdsrc = updsrc;
	if (cupdsrc == updRelSrc::ArtistProfile) {
		cupdsrc.extended |= conf.auto_load_releases_on_select_ready()/*ol::full_cache() && conf.auto_rel_load_on_select*/;
	}

    // A pasted artist URL is a direct request, not a list selection. Its
    // worker has already fetched the releases. A list notification is optional.
    const bool direct_catalog = cupdsrc == updRelSrc::Undef && !cupdsrc.oninit && artist;
    if (direct_catalog || cupdsrc == updRelSrc::ArtistSearchAT || cupdsrc.oninit ||
        cupdsrc == updRelSrc::ArtistList || (cupdsrc == updRelSrc::ArtistProfile && cupdsrc.extended)) {

		{
			discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);
			m_dctree.EnableDispInfo(false);
		}

		m_dctree.on_get_artist_done(cupdsrc, artist);

		{
			discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);
			m_dctree.EnableDispInfo(true);
		}

		if (conf.auto_rel_load_on_open || cupdsrc.extended) {
			if ((cupdsrc == updRelSrc::ArtistList || updsrc == updRelSrc::UndefFast) && m_dctree.Get_Size() && m_tracer.has_master()) {
				//..
				m_dctree.OnInitExpand(mounted_param(m_tracer.master_i, ~0, true, false).lparam());
				//..
			}
		}

	}
}

pfc::string8 search_query_run_message(const QueryDefMap qdm_search_query, const size_t m_query_mode, const std::pair<size_t, size_t>& out_va_cap, bool no_matches,
    discogger_search::optional_search_limit optional_limit = {}) {

	pfc::string8 msg;
    if (optional_limit.reached() || optional_limit.discovery_failed) {
        msg = "Search incomplete: ";
        if (optional_limit.reached()) {
            msg << "broader Discogs search exceeded its result limit (";
            msg << optional_limit.reported_total << "). ";
        }
        if (optional_limit.discovery_failed) {
            switch (optional_limit.http_status) {
            case 401: msg << "Discogs authorization failed (HTTP 401). "; break;
            case 403: msg << "Discogs access denied (HTTP 403). "; break;
            case 429: msg << "Discogs rate limit (HTTP 429). Wait before searching again. "; break;
            case 500: case 502: case 503: case 504:
                msg << "Discogs server unavailable. "; break;
            default: msg << "Discogs could not complete the additional search. "; break;
            }
        }
        msg << (no_matches ? "Refine the search or retry." :
            "Showing available results; refine the search for more.");
        return msg;
    }
	if (no_matches) {
		if (!out_va_cap.first && !out_va_cap.second) {
			msg = "no entries found. Try fewer words or paste a release ID.";
			if (m_query_mode & SearchMode::AT) {
                // Restored/interrupted queries may not have a complete field map.
                // Rendering "no entries found" must never throw a map exception.
                const auto artist_field = qdm_search_query.find("artist=");
                if (artist_field != qdm_search_query.end()) {
                    pfc::string8 lwc = artist_field->second.first.c_str();
                    if (lwc.toLower().equals("various artists"))
                        msg << " Hint: use 'artist= various' for VA compilations.";
                }
			}
		}
		else if (out_va_cap.first < (SIZE_MAX - 100) && out_va_cap.second < (SIZE_MAX - 100)) {
			msg = "max reached (";
			msg << out_va_cap.first << "). Please, add more specific keywords.";
		}
	}
	else {
		if (!out_va_cap.first && !out_va_cap.second) {
			//ok
		}
		else if (out_va_cap.first < HIWORD(CONF.query_max)/*kmax_items_q_results*/ || out_va_cap.second < HIWORD(CONF.query_max)/*kmax_items_q_results*/) {

			//todo: rev stats
            // sizeof(size_t) counts bytes, not the numeric maximum.
            // SIZE_MAX is the caller's uncapped-result sentinel.
            constexpr size_t uncapped_threshold = SIZE_MAX - 100;
            if (out_va_cap.first < uncapped_threshold && out_va_cap.second < uncapped_threshold) {
				//limitted results
				msg = "max reached.";
			}
			else {
				//todo: rev stats
			}
		}
		else {
			//..
		}
	}
	return msg;
}

namespace {
// Use typed Discogs IDs, never the old row number or a title shared by editions.
std::wstring refresh_row_id(HWND tree, HTREEITEM item) {
    if (!item || !::IsWindow(tree)) return {};
    wchar_t text[1024]{};
    TVITEMW info{};
    info.hItem = item;
    info.mask = TVIF_TEXT;
    info.pszText = text;
    info.cchTextMax = 1024;
    if (!::SendMessageW(tree, TVM_GETITEMW, 0, reinterpret_cast<LPARAM>(&info)) || !info.pszText) return {};
    std::wstring label(info.pszText);
    const auto at = label.rfind(L'[');
    if (at == std::wstring::npos || at+3 >= label.size() || label.back()!=L']' ||
        (label[at+1]!=L'r' && label[at+1]!=L'm')) return {};
    for (size_t i=at+2; i+1<label.size(); ++i)
        if (label[i]<L'0' || label[i]>L'9') return {};
    return label.substr(at);
}
}

LRESULT CFindReleaseDialog::OnCacheRefresh(UINT, WPARAM, LPARAM, BOOL&) {
    if (!m_completed_search || !is_current_search_request(m_completed_search) ||
        !::IsWindow(m_edit_artist) || !::IsWindow(m_release_tree) ||
        !::IsWindowEnabled(GetDlgItem(IDC_BTN_SEARCH)) ||
        !m_dispatched_query.get_length() || !m_dispatched_query.equals(uGetWindowText(m_edit_artist))) return 0;
    auto selection = refresh_row_id(m_release_tree, TreeView_GetSelection(m_release_tree));
    const auto top = refresh_row_id(m_release_tree, TreeView_GetFirstVisible(m_release_tree));
    const pfc::string8 typed = trim(uGetWindowText(m_edit_release));
    if (typed.get_length()) {
        const std::string id(typed.c_str());
        if (id.find_first_not_of("0123456789") != std::string::npos ||
            selection != L"[r" + std::wstring(id.begin(),id.end()) + L"]") {
            SetSearchModeText("Cache cleared. Your release entry was kept. Click Search to replace it.", false);
            return 0;
        }
    }
    const auto old = current_search_request();
    BOOL handled = FALSE;
    const HWND owner = m_hWnd;
    OnButtonSearch(0, IDC_BTN_SEARCH, nullptr, handled);
    if (!::IsWindow(owner) || !g_discogs || g_discogs->find_release_dialog != this || m_hWnd != owner) return 0;
    if (old != current_search_request()) {
        m_refresh_ticket = current_search_request();
        m_refresh_edit = current_release_edit_request();
        m_refresh_filter = current_filter_request();
        m_restore_selection = selection;
        m_restore_top = top;
    }
    return 0;
}

bool CFindReleaseDialog::on_search_artist_done_if_current(
    std::uint64_t ticket, const pfc::array_t<Artist_ptr>& exact,
    const pfc::array_t<Artist_ptr>& other, bool append,
    std::pair<size_t, size_t>& cap, discogger_search::optional_search_limit optional_limit) {
    if (!is_current_search_request(ticket)) return false;
    const bool restoring = ticket && ticket == m_refresh_ticket && !append &&
        m_refresh_edit == current_release_edit_request() && m_refresh_filter == current_filter_request();
    const HWND owner = m_hWnd;
    const auto owner_ticket = m_workflow_owner.ticket();
    const auto completion = m_preselection_completion_epoch.begin();
    const auto live = [&]() noexcept {
        return !owner_ticket.expired() && ::IsWindow(owner) && g_discogs &&
            g_discogs->find_release_dialog == this && m_hWnd == owner &&
            is_current_search_request(ticket) && m_preselection_completion_epoch.matches(completion);
    };
    m_last_preselection = {};
    pfc::string8 presented_status;
    std::uint64_t presented_publication = 0;
    on_search_artist_done(exact, other, append, cap, optional_limit, &presented_status, &presented_publication);
    if (!live()) return true;
    if (!append) m_completed_search = ticket;
    using reason = discogger_search::preselection_reason;
    discogger_search::preselection_trace trace;
    const auto observe = [&](reason failure, bool confirmed) {
        m_last_preselection = {failure, confirmed, ticket, m_search_input_edit_epoch.current(),
            current_release_edit_request(), current_filter_request()};
    };
    const auto explain = [&]() {
        if (!live() || append || ticket == m_refresh_ticket ||
            !(m_query_mode & SearchMode::AT) || (m_query_mode & SearchMode::VA)) return;
        const char* message = discogger_search::preselection_message(trace.reason());
        if (!message[0]) return;
        observe(trace.reason(), false);
        // The tree may have issued a more recent catalog/error/interaction
        // status after result presentation. Keep that status intact; the
        // reason remains available independently to the regular details view.
        if (!m_search_status_epoch.matches(presented_publication)) return;
        pfc::string8 hint(message);
        if (presented_status.get_length()) hint << "  " << presented_status;
        SetSearchModeText(hint, true, ticket);
    };
    // Preselect only a complete, single original edition with a matching
    // individual credit. The user must still review and advance explicitly.
    if (trace.require(ticket && !append && ticket != m_refresh_ticket, reason::nonfresh) &&
        trace.require(optional_limit.permits_preselection(), reason::incomplete_or_ambiguous) &&
        trace.require((m_query_mode & SearchMode::AT) && !(m_query_mode & SearchMode::VA), reason::nonindividual_query) &&
        trace.require(exact.get_count() == 1 && exact[0], reason::exact_artist_not_unique) &&
        trace.require(!other.get_count(), reason::alternative_artist_results) &&
        trace.require(!exact[0]->master_releases.get_count() && exact[0]->releases.get_count() == 1, reason::multiple_editions) &&
        trace.require(m_dispatched_query.get_length() && m_dispatched_query.equals(uGetWindowText(m_edit_artist)), reason::edited_query) &&
        trace.require(m_dispatched_release_edit == current_release_edit_request(), reason::edited_release) &&
        trace.require(m_dispatched_filter == current_filter_request(), reason::edited_filter) &&
        trace.require(!::GetWindowTextLengthW(m_edit_filter), reason::filter_active) &&
        trace.require(!::GetWindowTextLengthW(m_edit_release), reason::manual_release) &&
        trace.require(::IsWindow(m_release_tree), reason::tree_not_ready) &&
        trace.require(!TreeView_GetSelection(m_release_tree), reason::manual_row)) {
        const auto release = exact[0]->releases[0];
        const auto artist = m_qdm_search_query.find("artist=");
        const auto title = m_qdm_search_query.find("title=");
        bool simple = true;
        for (const auto& field : m_qdm_search_query)
            if (field.first != "artist=" && field.first != "title=" &&
                !(field.first == "type=" && field.second.first == "all") &&
                !field.second.first.empty()) simple = false;
        if (trace.require(simple, reason::complex_query) &&
            trace.require(static_cast<bool>(release), reason::invalid_release) &&
            trace.require(release->artists.get_count() == 1 && release->artists[0], reason::nonunique_credit) &&
            trace.require(artist != m_qdm_search_query.end() && title != m_qdm_search_query.end() &&
                !artist->second.first.empty() && !title->second.first.empty(), reason::missing_query_fields) &&
            trace.require(discogger_search::valid_release_id(release->id.c_str()), reason::invalid_release_id) &&
            trace.require(stricmp_utf8(artist->second.first.c_str(),release->artists[0]->name.c_str()) == 0, reason::credit_differs) &&
            trace.require(stricmp_utf8(title->second.first.c_str(),release->title.c_str()) == 0, reason::title_differs)) {
            const std::string id(release->id.c_str());
            const auto row = TreeView_GetRoot(m_release_tree);
            if (trace.require(row && !TreeView_GetNextSibling(m_release_tree,row) &&
                refresh_row_id(m_release_tree,row) == L"[r" + std::wstring(id.begin(),id.end()) + L"]",
                reason::visible_tree_differs)) {
                const auto selection_input = m_search_input_edit_epoch.current();
                const auto selection_filter = current_filter_request();
                TreeView_SelectItem(m_release_tree,row);
                const auto selection_context = [&]() noexcept {
                    return live() && m_search_input_edit_epoch.matches(selection_input) &&
                        selection_filter == current_filter_request();
                };
                if (selection_context() && pfc::string8(uGetWindowText(m_edit_release)).equals(id.c_str())) {
                    observe(reason::none, true);
                    pfc::string8 hint("One exact match found. Check the edition before clicking Next.");
                    hint << "  [Search reads: memory " << optional_limit.memory_reads
                         << ", disk " << optional_limit.disk_reads << ", network " << optional_limit.network_reads << "]";
                    SetSearchModeText(hint, true, ticket);
                } else if (selection_context()) {
                    trace.require(false, reason::selection_unconfirmed);
                    explain();
                }
                return true;
            }
        }
    }
    explain();
    if (!live()) return true; // status publication can synchronously reenter
    if (restoring && ::IsWindow(m_release_tree) && m_dispatched_query.equals(uGetWindowText(m_edit_artist)) &&
        (!m_restore_selection.empty() || !m_restore_top.empty())) {
        m_refresh_ticket = 0;
        HTREEITEM selected = nullptr, top = nullptr;
        for (auto item = TreeView_GetRoot(m_release_tree); item; item = TreeView_GetNextSibling(m_release_tree,item)) {
            const auto key = refresh_row_id(m_release_tree,item);
            if (key.empty()) continue;
            if (key == m_restore_selection) selected = item;
            if (key == m_restore_top) top = item;
        }
        const HWND tree = m_release_tree;
        if (selected && !::GetWindowTextLengthW(m_edit_release))
            TreeView_SelectItem(tree,selected);
        if (top && live() && ::IsWindow(tree) && ::GetParent(tree) == owner)
            ::SendMessageW(tree,TVM_SELECTITEM,TVGN_FIRSTVISIBLE,reinterpret_cast<LPARAM>(top));
    }
    return true;
}

void CFindReleaseDialog::on_search_artist_done(const pfc::array_t<Artist_ptr>& p_artist_exact_matches, const pfc::array_t<Artist_ptr>& p_artist_other_matches, bool append, std::pair<size_t, size_t>& out_va_cap,
    discogger_search::optional_search_limit optional_limit, pfc::string8* presented_status,
    std::uint64_t* presented_publication) {

    // Search providers may return an allocated artist with an empty ID.
    // It is not a selectable Discogs identity: counting it as an exact hit
    // hides real alternative results and exposes a bogus artist row. Filter
    // only this incoming delta, preserving cumulative valid prior buckets.
    const auto valid_rows = [](const pfc::array_t<Artist_ptr>& rows, size_t& unique) {
        pfc::array_t<Artist_ptr> result;
        result.set_size(rows.get_count());
        size_t used = 0;
        std::unordered_set<std::string> identities;
        identities.reserve(rows.get_count());
        for (const auto& artist : rows) {
            if (!artist) continue;
            auto key = discogger_search::artist_preview_identity(artist->id.get_ptr());
            if (key.empty()) continue;
            // Keep duplicate rows for the release union, count each ID once.
            identities.emplace(std::move(key));
            result[used++] = artist;
        }
        unique = identities.size();
        result.set_size(used);
        return result;
    };
    size_t incoming_exact = 0, incoming_other = 0;
    const auto valid_exact = valid_rows(p_artist_exact_matches, incoming_exact);
    const auto valid_other = valid_rows(p_artist_other_matches, incoming_other);
    const bool exact_only_requested =
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) == BST_CHECKED;
    const size_t total_exact = incoming_exact +
        (append ? m_alist.Get_Exact_Artist_Count() : 0);
    const size_t total_other = incoming_other +
        (append ? m_alist.Get_Other_Artist_Count() : 0);
    bool incoming_review_only = false;
    for (const auto& artist : valid_other) {
        if (artist && discogger_search::is_review_only_group(
                artist->id.c_str(), artist->name.c_str())) {
            incoming_review_only = true;
            break;
        }
    }
    const auto decision = discogger_search::resolve_result_filter(
        exact_only_requested, total_exact, total_other, incoming_review_only);
    const bool b_chk_exact_matches = decision.exact_only;
    if (decision.show_alternatives && exact_only_requested) {
        // The effective list filter must match the visible checkbox.
        CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_UNCHECKED);
    }

    const bool no_matches = !(total_exact || total_other);
    pfc::string8 msg = search_query_run_message(
        m_qdm_search_query, m_query_mode, out_va_cap, no_matches, optional_limit);
    if (decision.show_alternatives)
        msg << (incoming_review_only
            ? " Review the matches on the right. Expand a master to compare editions."
            : " No exact artist match; alternative releases require review.");
    if (!msg.get_length() && !no_matches && (m_query_mode & SearchMode::AT))
        msg << "Check the edition and release ID before clicking Next.";
    if (optional_limit.memory_reads || optional_limit.disk_reads || optional_limit.network_reads) {
        msg << "  [Search reads: memory " << optional_limit.memory_reads
            << ", disk " << optional_limit.disk_reads << ", network " << optional_limit.network_reads << "]";
    }
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    // Only the existing native qualification harness sees this marker.
    // The complete production auto-selection conditions below remain
    // authoritative; this static input observation cannot select a row.
    // Never log artist/title/URL/IDs or misrepresent the visible tree count
    // as the original response's cardinality.
    if (!append && (m_query_mode & SearchMode::AT) && !(m_query_mode & SearchMode::VA)) {
        discogger_search::preselection_probe probe;
        probe.sole_original = optional_limit.sole_original_release;
        probe.complete = !optional_limit.reported_total &&
            !optional_limit.discovery_failed && !optional_limit.http_status;
        probe.exact = p_artist_exact_matches.get_count();
        probe.other = p_artist_other_matches.get_count();
        probe.simple = true;
        for (const auto& field : m_qdm_search_query)
            if (field.first != "artist=" && field.first != "title=" &&
                !(field.first == "type=" && field.second.first == "all") &&
                !field.second.first.empty()) probe.simple = false;
        if (probe.exact==1 && p_artist_exact_matches[0]) {
            const auto group=p_artist_exact_matches[0];
            probe.masters=group->master_releases.get_count();
            probe.releases=group->releases.get_count();
            if (probe.releases==1 && group->releases[0]) {
                const auto release=group->releases[0];
                probe.credits=release->artists.get_count();
                probe.valid_id=discogger_search::valid_release_id(release->id.c_str());
                const auto artist=m_qdm_search_query.find("artist=");
                const auto title=m_qdm_search_query.find("title=");
                probe.credit_equal=probe.credits==1 && release->artists[0] &&
                    artist!=m_qdm_search_query.end() && !artist->second.first.empty() &&
                    stricmp_utf8(artist->second.first.c_str(),release->artists[0]->name.c_str())==0;
                probe.title_equal=title!=m_qdm_search_query.end() && !title->second.first.empty() &&
                    stricmp_utf8(title->second.first.c_str(),release->title.c_str())==0;
            }
        }
        msg << discogger_search::preselection_probe_text(probe).c_str();
    }
#endif
    if (presented_status) *presented_status = msg;
    SetSearchModeText(msg, true, 0, presented_publication);

	{
		discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);
		m_dctree.EnableDispInfo(true);
		//todo:
        const HWND tree_window = m_release_tree;
        fb2k::inMainThread([tree_window] {
            if (::IsWindow(tree_window) &&
                ::GetDlgCtrlID(tree_window) == IDC_RELEASE_TREE)
                ::InvalidateRect(tree_window, nullptr, TRUE);
        });
	}

	if (m_tracer.is_multi_artist()) {
		m_alist.set_artists(b_chk_exact_matches, append, nullptr, valid_exact, valid_other);
	}
	else {
		m_alist.set_artists(b_chk_exact_matches, append, nullptr, valid_exact, valid_other);
	}

	//may spawn on list item selection

	// The old debug_ok branch was permanently disabled and had no declaration.
	updRelSrc updrelsrc = updRelSrc::ArtistSearch;

	if (!append) {
		m_alist.fill_artist_list(b_chk_exact_matches, m_tracer.has_amr(), updrelsrc/*updRelSrc::ArtistSearch*/);

        // Advanced-search clearing is handled by the same preview action
        // as nonempty results, including an artist with zero child releases.
        if (!(m_query_mode & SearchMode::AT) &&
            !m_alist.Get_Artists().get_count()) {
            cupdRelSrc clear_source(updRelSrc::Undef);
            m_dctree.on_get_artist_done(clear_source, nullptr);
        }
	}

    // Late advanced-search pages must also appear in the release tree
    // without a second artist click. Never replace a tree that the user
    // explicitly opened by selecting an artist while the worker was active.
    // Empty append notifications are no-ops for the preview.
    const bool incoming_results = incoming_exact || incoming_other;
    const bool advanced_mode = (m_query_mode & SearchMode::AT) != 0;
    const bool artist_selected = m_alist.Get_Selected_Id().get_length() != 0;
    Artist_ptr preview;
    if (advanced_mode && (!append || (incoming_results && !artist_selected))) {
        const auto artists = m_alist.Get_Artists();
        if (artists.get_count() == 1) {
            preview = artists[0];
        } else if (artists.get_count() > 1) {
            bool any_children = false;
            for (const auto& artist : artists) {
                if (artist && (artist->releases.get_count() ||
                               artist->master_releases.get_count())) {
                    any_children = true;
                    break;
                }
            }
            if (any_children)
                preview = combined_advanced_search_preview(artists);
        }
    }
    const bool has_preview_children = preview &&
        (preview->releases.get_count() || preview->master_releases.get_count());
    switch (discogger_search::decide_advanced_preview_action(
                advanced_mode, append, incoming_results, artist_selected,
                has_preview_children)) {
    case discogger_search::advanced_preview_action::show:
        preview = ranked_query_view(preview, m_qdm_search_query);
        ShowArtistSearchResults(preview);
        break;
    case discogger_search::advanced_preview_action::clear: {
        // A successful new search may return a valid artist but no versions.
        // Clear the previous release tree instead of leaving a stale release
        // available for Next/tagging. Empty append notifications do not clear.
        if (preview) {
            // Keep the validated artist identity and its empty catalog;
            // this clears the release tree without entering the legacy
            // null-artist tracker path during a native search callback.
            ShowArtistSearchResults(preview);
        } else {
            cupdRelSrc clear_source(updRelSrc::Undef);
            m_dctree.on_get_artist_done(clear_source, nullptr);
        }
        break;
    }
    case discogger_search::advanced_preview_action::keep:
        break;
    }

	discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);
	m_dctree.EnableDispInfo(true);
    const HWND tree_window = m_release_tree;
    fb2k::inMainThread([tree_window] {
        if (::IsWindow(tree_window) &&
            ::GetDlgCtrlID(tree_window) == IDC_RELEASE_TREE)
            ::InvalidateRect(tree_window, nullptr, TRUE);
    });
}

void CFindReleaseDialog::OnTypeFilterTimer(WPARAM id) {

	if (id == KTypeFilterTimerID) {

		switch (++m_tickCount) {
		case 1:
			break;
		case 2:
			break;
		case 3:

			pfc::string8 strFilter = trim(uGetWindowText(m_edit_filter));
				if (!is_filter_autofill_enabled() && strFilter.get_length()) {
					rppair row;
					row.first.first = strFilter;
					try {
						add_history(oplog_type::filter, kHistoryFilterButton, row);
					}
					catch (foo_discogs_exception e) {
						pfc::string8 error;
						error << ("(skipped) ") << e.what() << "\n";
						completion_notify::ptr reply;
						popup_message_v3::query_t query = { "Information",
							error.c_str(), popup_message::icon_error,
							popup_message_v3::buttonOK,
							popup_message_v3::iconQuestion,
							reply
						};

						popup_message_v3::get()->show_query_modal(query);

					}
				}

				// launch apply filter

				::ShowWindow(m_release_tree, SW_SHOWNOACTIVATE);
				//..
				service_ptr_t<tree_apply_filter_process_callback> task =
					new service_impl_t<tree_apply_filter_process_callback>(nullptr, 0, "", GetSearchMode(),
						strFilter, false, false);

				task->start(m_hWnd);
				//..
				KillTimer(KTypeFilterTimerID);
				break;
			}
		}
}

void CFindReleaseDialog::apply_filter(pfc::string8 strFilter, bool force_redraw, bool force_rebuild, threaded_process_status& p_status, abort_callback& p_abort) {

	// forwarded apply_filter
	{
		discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);
		m_dctree.EnableDispInfo(false);

		bool rolemainAT = m_query_mode & SearchMode::AT || m_query_mode & SearchMode::VA;
		bool brolemain = !rolemainAT && conf.find_release_filter_flag & FilterFlag::RoleMain;

		m_dctree.apply_filter(strFilter, brolemain, force_redraw, force_rebuild, p_status, p_abort);
		m_dctree.EnableDispInfo(true);
	}

}

LRESULT CFindReleaseDialog::OnEditFilter(WORD wNotifyCode, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	if (is_filter_box_event_enabled() && wNotifyCode == EN_CHANGE) {
        // Invalidate queued filters on EVERY edit, not just after the timer.
        m_filter_request_epoch.begin();

		//supress auto-fill filter box on user interaction

		block_autofill_release_filter(true);

		pfc::string8 buffer = trim(uGetWindowText(m_edit_filter));

		if (buffer.length()) {
			KFilterTimerOn(m_hWnd);
		}
		else {

			KillTimer(KTypeFilterTimerID);

			// launch apply filter

			::ShowWindow(m_release_tree, SW_SHOWNOACTIVATE);
			service_ptr_t<tree_apply_filter_process_callback> task =
				new service_impl_t<tree_apply_filter_process_callback>(nullptr, 0, "", GetSearchMode(), 
					buffer, false, false);
			task->start(m_hWnd);

		}
	}
	return false;
}


LRESULT CFindReleaseDialog::OnCheckboxBindProfilePanel(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	bool state = IsDlgButtonChecked(IDC_CHK_RELEASE_SHOW_PROFILE);

	conf.find_release_dlg_flags =
		state ?
			conf.find_release_dlg_flags |  flg_fr::FLG_PROFILE_DLG_ATTACHED
		:	conf.find_release_dlg_flags & ~flg_fr::FLG_PROFILE_DLG_ATTACHED;

	if (state && !g_discogs->find_release_artist_dialog)
		m_alist.ShowArtistProfile();

	return FALSE;
}

LRESULT CFindReleaseDialog::OnCheckboxOnlyExactMatches(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	if (wID == IDC_CHK_ONLY_EXACT_MATCHES) {

		conf.display_exact_matches = IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) == BST_CHECKED;

		m_alist.fill_artist_list(conf.display_exact_matches, m_tracer.has_amr(), updRelSrc::ArtistListCheckExact);

	}
	return FALSE;
}

LRESULT CFindReleaseDialog::OnCheckboxFindReleaseFilterFlags(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

    if (wID == IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN || wID == IDC_CHK_FIND_RELEASE_FILTER_VERS)
        m_filter_request_epoch.begin(); // Changed filtering semantics supersede queued results.

	bool force_refresh, force_rebuild;

	pfc::string8 strFilter = trim(uGetWindowText(m_edit_filter)); 

	if (wID == IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN) {
		bool checked = IsDlgButtonChecked(IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN) == BST_CHECKED;
		if (checked)
			conf.find_release_filter_flag |= FilterFlag::RoleMain;
		else
			conf.find_release_filter_flag &= ~(FilterFlag::RoleMain);

		force_refresh = force_rebuild = true;

		if (m_query_mode & SearchMode::AT || m_query_mode & SearchMode::VA) {
			//
			return FALSE;
			//
		}

	}
	else if (wID == IDC_CHK_FIND_RELEASE_FILTER_VERS) {
		bool checked = IsDlgButtonChecked(IDC_CHK_FIND_RELEASE_FILTER_VERS) == BST_CHECKED;
		if (checked)
			conf.find_release_filter_flag |= FilterFlag::Versions;
		else
			conf.find_release_filter_flag &= ~(FilterFlag::Versions);

		force_refresh = true; force_rebuild = false;

		set_role_label(checked);

		//skip if filter is empty

		if (!strFilter.get_length()) {

			return FALSE;
		}
	}
	else {

		return FALSE;
	}

	KillTimer(KTypeFilterTimerID);

	::ShowWindow(m_release_tree, SW_SHOWNOACTIVATE);

	// launch apply filter

	service_ptr_t<tree_apply_filter_process_callback> task =
		new service_impl_t<tree_apply_filter_process_callback>(nullptr, 0, "", GetSearchMode(),
			strFilter, force_refresh, force_rebuild);

	task->start(m_hWnd);

	//

	return FALSE;
}


LRESULT CFindReleaseDialog::OnButtonConfigure(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	if (!g_discogs->configuration_dialog) {

		static_api_ptr_t<ui_control>()->show_preferences(guid_pref_page);
	}
	else {

		::SetFocus(g_discogs->configuration_dialog->m_hWnd);
	}
	return FALSE;
}

//todo: rev
void CFindReleaseDialog::trigger_release(const pfc::string8& release_id) {
	// Direct numeric input and copied URLs must share one cache/worker identity.
	// Canonicalization is lookup-only; no tag or media mutation.
	const pfc::string8 canonical_id = discogger_search::canonical_release_id(release_id.c_str()).c_str();
	if (!canonical_id.get_length()) {
		uMessageBox(m_hWnd, "Empty or invalid Release ID.", "foo_discogger: Error", MB_APPLMODAL | MB_ICONASTERISK);
		return;

	}

	pfc::string8 offline_artist_id;
	bool bskip_idded_release_dlg = conf.skip_mng_flag & SkipMng::RELEASE_DLG_IDED;

	if (bskip_idded_release_dlg && m_tracer.has_artist()) {
		size_t artist_id = m_tracer.get_artist_id_store();
		offline_artist_id = std::to_string(artist_id).c_str();
	}
	else {

		//dlg button

		if (m_alist.Get_Artist()) {

			// list selection artist has preference, even if is NOT the artist_id meta
			offline_artist_id = m_alist.Get_Artist()->id;
		}
		else if (m_tracer.has_artist()) {

			// artist_id meta
			offline_artist_id = std::to_string(m_tracer.get_artist_id_store()).c_str();
		}
		else {

			//offline cache not available
			offline_artist_id = "";
		}
	}

	try {
		service_ptr_t<process_release_callback> task = new service_impl_t<process_release_callback>(this, canonical_id, offline_artist_id, "", m_items);
        // A new release selection supersedes any pending search or release
        // completion, even when the original dialog HWND is still alive.
        const auto previous_request = m_search_request_epoch.current();
        const auto attempted_request = m_search_request_epoch.begin();
        try {
            task->start(m_hWnd);
        } catch (const locked_task_exception&) {
            // g_run_modeless rejected this worker. Keep the older running
            // release's ticket valid unless reentrant UI work superseded us.
            m_search_request_epoch.rollback_failed_start(attempted_request, previous_request);
            throw;
        }
	}
	catch (locked_task_exception e)
	{
		log_msg(e.what());
	}
}

// expand_master_release_process_done

void CFindReleaseDialog::on_expand_master_release_done(const MasterRelease_ptr& master_release, int list_index, threaded_process_status& p_status, abort_callback& p_abort, const MasterRelease_ptr& staged_master, bool allow_autofill) {

	// forward to tree

	m_dctree.on_expand_master_release_done(master_release, list_index, p_status, p_abort, staged_master, allow_autofill);
}

void CFindReleaseDialog::call_expand_master_service(MasterRelease_ptr& release, int pos) {

	if (!release || release->loaded_releases) {

		//already loaded
		return;
	}

	pfc::string8 offlineArtistId = "";

	if (m_alist.Get_Artist())
		offlineArtistId = m_alist.Get_Artist()->id;
	else
		if (m_alist.Get_Artists().get_count() > 0)
			offlineArtistId = m_alist.Get_Artists()[0]->id;

	service_ptr_t<expand_master_release_process_callback> task =
		new service_impl_t<expand_master_release_process_callback>(release, pos, offlineArtistId, GetSearchMode());

	task->start(m_hWnd);
}

// convey artist-list and artist-profile actions

void CFindReleaseDialog::convey_artist_list_selection(cupdRelSrc cupdsrc) {

	//from Default action (ArtistList) or List selection (ArtistProfile)

	PFC_ASSERT(cupdsrc == updRelSrc::ArtistList || cupdsrc == updRelSrc::ArtistProfile);

	t_size pos = m_alist.GetSingleSel();

	if (pos == ~0 || !(cupdsrc == updRelSrc::ArtistList || cupdsrc == updRelSrc::ArtistProfile)) {

		return;
	}

    const auto current_artists = m_alist.Get_Artists();
    if (pos >= current_artists.get_count() || !current_artists[pos]) return;
	Artist_ptr artist = current_artists[pos];

    const auto selection_ticket = m_profile_request_epoch.begin();
    if (cupdsrc == updRelSrc::ArtistProfile) cupdsrc.profile_ticket = selection_ticket;

	bool need_releases = cupdsrc == updRelSrc::ArtistList && !artist->loaded_releases;

	bool need_data = !(artist->loaded_preview || artist->loaded);

	need_data |= need_releases;

    // Search rows can contain partial results, while the canonical artist
    // has a pending explicit refresh. Force its worker path before the AT
    // display-only shortcut, without requiring another artist click.
    if (cupdsrc == updRelSrc::ArtistList) {
        const auto canonical_artist = discogs_interface
            ? discogs_interface->get_artist(artist->id) : nullptr;
        need_data = discogger_cache::should_fetch_artist(
            need_data, true,
            canonical_artist && canonical_artist->release_refresh.pending());
    }

	if (cupdsrc == updRelSrc::ArtistProfile && conf.auto_load_releases_on_select_ready()) {
		need_data = true;
	}

	// UPDATE DLG CONTROLS OR LAUNCH TASK TO COLLECT

	if (need_data || cupdsrc == updRelSrc::UndefFast || cupdsrc == updRelSrc::ArtistList)
	{
		{
			std::lock_guard<std::mutex> guard(m_loading_selection_rw_mutex);

			m_loading_selection_id = atoi(artist.get()->id);
		}

		if (artist->id.equals("0")
			|| artist->id.equals("194"/*various artists*/)
			|| artist->id.equals("355"/*Unkown artist*/)) {
			g_discogs->find_release_dialog->on_get_artist_done(cupdsrc, artist);
			return;
		}

		// need data
		if (m_query_mode && cupdsrc == updRelSrc::ArtistList && cupdsrc.extended && need_data) {

			m_query_mode = 0;
			UpdateSearchModeDisplayMode(nullptr);

		}
		else
		{
			//'auto load on artist change'
			if ((m_query_mode & SearchMode::AT) && cupdsrc.extended && (artist->master_releases.get_count() || artist->releases.get_count())) {

				if (core_api::is_main_thread()) {

					try {

						service_ptr_t<on_get_artist_done_process_callback> task =
							new service_impl_t<on_get_artist_done_process_callback>(artist, cupdsrc);

						task->start(g_discogs->find_release_dialog->m_hWnd);
					}
					catch (locked_task_exception e)
					{
						log_msg(e.what());
					}
				}

				else {
					g_discogs->find_release_dialog->on_get_artist_done(cupdsrc, artist);
				}

				//..
				return;
				//..
			}
		}


		service_ptr_t<get_artist_process_callback> task =
			new service_impl_t<get_artist_process_callback>(cupdsrc, artist->id.get_ptr(), artist->name);

		task->start(m_hWnd);
	}
	else
	{
		{
			std::lock_guard<std::mutex> guard(m_loading_selection_rw_mutex);

			m_loading_selection_id = pfc_infinite; //pending udpates validation on done 
		}
		UpdateArtistProfile(artist);
	}
}

// route

void CFindReleaseDialog::route_artist_search(pfc::string8 artistname, bool dlgbutton, bool idded) {

	bool b_idded_from_init = !dlgbutton && idded;
	bool b_skipping_idded = !dlgbutton && m_tracer.has_release() && (conf.skip_mng_flag & SkipMng::RELEASE_DLG_IDED);

	bool b_query_from_init = search_query::IsRunnable(artistname);

	pfc::string8 artist_id;
	bool cfg_skip_get_artist_if_present = true;
	bool cfg_fast_load_artist_if_idded = true;

	updRelSrc updsrc = updRelSrc::Undef;

	bool by_any = dlgbutton || conf.enable_autosearch ||
        (idded && m_tracer.has_artist() && cfg_fast_load_artist_if_idded && conf.auto_rel_load_on_open);

	bool by_name = artistname.get_length();
	bool by_id = false;
	bool by_id_cfg_fast = false;

	if (dlgbutton) {

		by_id = false;
		by_id |= idded;

		if (by_id)
			artist_id = artistname;
	}
	else {
		by_id = idded;
		by_id &= m_tracer.has_artist();
		by_id &= !m_tracer.get_artist_id_is_vun();

		by_id_cfg_fast = by_id && cfg_skip_get_artist_if_present;
		updsrc = (m_tracer.has_artist() && cfg_fast_load_artist_if_idded) ? updRelSrc::ArtistProfile : updsrc;
		updsrc = by_id_cfg_fast ? updRelSrc::UndefFast : updRelSrc::Undef;
		if (by_id) {
			artist_id = std::to_string(m_tracer.get_artist_id()).c_str();
		}
	}

	//skip va not idded from init in default mode (not AT)
	by_any &= !(m_query_mode & SearchMode::VA && !b_idded_from_init && !(m_query_mode & SearchMode::AT));

	if (by_any) {

		if (by_id && !b_query_from_init) {

			cupdRelSrc cupdsrc(updsrc);
			cupdsrc.oninit = !dlgbutton;

			if (updsrc == updRelSrc::UndefFast) {
				cupdsrc.extended |= conf.auto_rel_load_on_open & !b_skipping_idded;
			}
			else if (updsrc == updRelSrc::ArtistProfile) {
				cupdsrc.extended |= conf.auto_load_releases_on_select_ready();
			}

			cupdsrc.extended &= !(m_query_mode & SearchMode::AT);

			bool bskip_va_auto_load = conf.skip_mng_flag & SkipMng::RELEASE_DLG_VA_AUTO_LOAD;
			bool bmulti_artist = !bskip_va_auto_load && !(dlgbutton && idded) && m_tracer.is_multi_artist();
			if (bmulti_artist) {

				service_ptr_t<get_multi_artists_process_callback> task =
					new service_impl_t<get_multi_artists_process_callback>(cupdsrc, m_query_mode, m_tracer.get_vartist_ids());

				m_search_request_epoch.begin();
				task->start(m_hWnd);
		}
			else {
				service_ptr_t<get_artist_process_callback> task =
					new service_impl_t<get_artist_process_callback>(cupdsrc, artist_id, artistname);

				m_search_request_epoch.begin();
				task->start(m_hWnd);
			}
		}
		else if (by_name && !CONF.awt_get_alt_mode() && !(by_id && b_skipping_idded)) {
            // The real ARTIST field may contain two genuine values that the
            // titleformat flattens into a comma-separated display string.
            // Read only the currently selected item, capture the immutable
            // review-only lead before dispatch, and never modify source tags.
            std::string verified_lead;
            bool verified_single=false;
            if ((m_query_mode & SearchMode::AT) && m_items.get_count()==1 && m_items[0]) {
                try {
                    const auto credit=discogger_search::fallback_discovery_credit(
                        m_qdm_search_query.at("artist=").first,
                        m_qdm_search_query.at("credit=").first);
                    file_info_impl info;
                    if (m_items[0]->get_info(info)) {
                        const size_t count=info.meta_get_count_by_name("ARTIST");
                        if(count>=1&&count<=16) {
                            std::vector<std::string> values;
                            for(size_t n=0;n<count;++n) {
                                const char* value=info.meta_get("ARTIST",n);
                                values.emplace_back(value?value:"");
                            }
                            pfc::string8 formatted;
                            m_items[0]->format_title(nullptr,formatted,m_artist_name_script,nullptr);
                            verified_lead=discogger_search::verified_multivalue_lead(
                                credit,formatted.c_str(),values);
                            verified_single=discogger_search::verified_single_artist_name(
                                credit,formatted.c_str(),values);
                        }
                    }
                } catch(...) {
                    // Optional evidence only. A failed metadata read does not
                    // prevent the original structured or usual fallback search.
                }
            }
			service_ptr_t<search_artist_process_callback> task =
				new service_impl_t<search_artist_process_callback>(artistname.get_ptr(), dlgbutton, m_query_mode, m_qdm_search_query, 0,
                    std::move(verified_lead), verified_single);
			m_search_request_epoch.begin();
				task->start(m_hWnd);
		}
	}
}

// utils

bool CFindReleaseDialog::id_from_url(HWND hwndCtrl, pfc::string8& out) {
    if (hwndCtrl != m_edit_artist && hwndCtrl != m_edit_release) return false;
    std::string parsed;
    const auto kind = hwndCtrl == m_edit_release
        ? discogger_search::discogs_reference_kind::release
        : discogger_search::discogs_reference_kind::artist;
    if (!discogger_search::parse_discogs_reference(out.c_str(), kind, parsed))
        return false;
    out = parsed.c_str();
    return true;
}
//..

void CFindReleaseDialog::print_root_stats(rppair root_stats, bool save, bool isartist, bool onlylink) {

	pfc::string8 stat_msg;

	if (conf.find_release_dlg_flags & flg_fr::FLG_SHOW_RELEASE_TREE_STATS) {
		if (!onlylink) {
			int tot = atoi(root_stats.first.first) + atoi(root_stats.first.second);
			stat_msg << "Total: " << + tot;
			stat_msg << " - Masters: " << root_stats.first.first;
		}
	}

	if (root_stats.second.first.get_length()) {
		pfc::string8 url;
		if (root_stats.second.second.find_first("www") == SIZE_MAX) {
			url = "https://www.discogs.com/";
			if (isartist) {
				url << "artist";
			}
			else {
				url << "release";
			}
			url << "/";
		}

		if (isartist && (root_stats.second.second == search_query::k_uk_id || root_stats.second.second == search_query::k_ukm_id)) {
			url = "";
			m_artist_link.EnableWindow(false);
		}
		else {
			url << root_stats.second.second;
			m_artist_link.EnableWindow(true);
		}
		pfc::stringcvt::string_wide_from_utf8 wtext(url.get_ptr());

		m_artist_link.SetHyperLink((LPCTSTR)const_cast<wchar_t*>(wtext.get_ptr()));
		pfc::string8 spa(" ");
		spa << EscapeWin(root_stats.second.first) << " ";
		wtext.convert(spa);
		m_artist_link.SetLabel(wtext.get_ptr());
		CRect rc; ::GetWindowRect(m_artist_link, &rc);
		m_artist_link.RedrawWindow(0, 0, RDW_INVALIDATE);
	}
	else {
		stat_msg = "";
		m_artist_link.SetHyperLink(L"");
		m_artist_link.SetLabel(L"");
		CRect rc; ::GetWindowRect(m_artist_link, &rc);
		m_artist_link.RedrawWindow(0, 0, RDW_INVALIDATE);
	}

	uSetDlgItemText(m_hWnd, IDC_STATIC_FIND_REL_STATS_EXT, stat_msg);

	if (save) {
		m_row_stats = root_stats;
	}
}

void replace_artist_refs(const pfc::string8 & profile, pfc::string8& outprofile, const pfc::array_t<Artist_ptr> artists) {

	outprofile = profile;

	if (!profile.get_length()) return;

	std::vector<std::pair<std::string, std::string>> vfound;

	std::regex regex_v("\\[a\\d+?\\]");

	std::string s(profile.c_str());
	std::sregex_iterator begin = std::sregex_iterator(s.begin(), s.end(), regex_v);
	std::sregex_iterator end = std::sregex_iterator();

	//extract unique artist refs
	for (std::sregex_iterator i = begin; i != end; i++) {

		std::string id(i->str());
		id = id.substr(2, id.size() - 3); //"[a1234]" -> 1234

		auto fit = std::find_if(vfound.begin(), vfound.end(), [&](const auto& item) {
			return !i->str().compare(item.first);
			});

		if (fit == vfound.end())
			vfound.emplace_back(id, "");
	}
	//lookup artist names
	for (auto & walk_found : vfound) {
		for (auto w = artists.begin(); w < artists.end(); w++) {

			if (!walk_found.first.compare(w->get()->id.c_str())) {
				walk_found.second = w->get()->name;
				break;
			}
		}
	}
	//use ref names
	if (vfound.size()) {
		for (FieldValPair walk : vfound) {
			if (walk.second.size()) {
				pfc::string8 replace = PFC_string_formatter() << "[a" << walk.first.c_str() << "]";
				outprofile = outprofile.replace(replace, walk.second.c_str());
			}
		}
	}
}

void CFindReleaseDialog::UpdateArtistProfile(Artist_ptr artist) {

	const auto exactlist = m_alist.Get_Artists();

	if (g_discogs->find_release_artist_dialog) {
		pfc::string8 modprofile;
		if (artist) {
			replace_artist_refs(artist->profile, modprofile, exactlist);
		}
		g_discogs->find_release_artist_dialog->UpdateProfile(artist, modprofile);
		HWND hwndProfile = g_discogs->find_release_artist_dialog->m_hWnd;
		fb2k::inMainThread([hwndProfile] {
			::InvalidateRect(hwndProfile, NULL, TRUE);
			});
	}
}



#if defined(DISCOGGER_RUNNER_MEDIA_QA)
// Production search-preview parser is a free function in discogs.cpp.
// This fixture runs that parser and the real master page parser in the
// original Win32/x64 foobar hosts; no network, cache or user-media I/O.
void parse_release_search_fields(json_t*, Release_ptr);
static void runner_qa_native_search_preview_fields() {
    json_error_t error = {};
    auto parse = [&](const char* value) -> json_t* {
        json_t* root = json_loads(value, JSON_DECODE_ANY, &error);
        if (!root) throw std::runtime_error("Native search-preview fixture JSON invalid.");
        return root;
    };
    Release_ptr release = std::make_shared<Release>("410994");
    json_t* root = parse(R"({"id":"410994","title":"Preview","role":"Main","formats":[{"name":"Vinyl","qty":"2","descriptions":["12 inch",null,"EP","EP",42]},{"name":null,"descriptions":["Invalid"]}]})");
    parse_release_search_fields(root, release);
    json_decref(root);
    if (!release->search_role.equals("Main") ||
        release->search_roles.get_count() != 1 ||
        release->search_major_formats.get_count() != 1 ||
        !release->search_major_formats[0].equals("2xVinyl") ||
        !release->search_formats.equals("12 inch, EP"))
        throw std::runtime_error("Native preview lost Main role or mishandled malformed/duplicate format descriptions.");
    root = parse(R"({"id":"410994","role":"Other","formats":[null,{},{"name":null},{"name":"Digital","descriptions":[false,"Stereo"]}]})");
    parse_release_search_fields(root, release);
    json_decref(root);
    if (!release->search_role.equals("Main") ||
        release->search_roles.get_count() != 2 ||
        release->search_major_formats.get_count() != 1 ||
        !release->search_major_formats[0].equals("Digital") ||
        !release->search_formats.equals("Stereo"))
        throw std::runtime_error("Native duplicate release demoted Main or accepted invalid formats.");
    root = parse(R"({"id":"410994","role":"Other"})");
    parse_release_search_fields(root, release);
    json_decref(root);
    if (!release->search_role.equals("Main") || release->search_roles.get_count() != 2)
        throw std::runtime_error("Native repeated release duplicated search role.");
    Release_ptr promoted = std::make_shared<Release>("410995");
    root = parse(R"({"id":"410995","role":"Other"})");
    parse_release_search_fields(root, promoted);
    json_decref(root);
    root = parse(R"({"id":"410995","role":"Main"})");
    parse_release_search_fields(root, promoted);
    json_decref(root);
    if (!promoted->search_role.equals("Main") || promoted->search_roles.get_count() != 2)
        throw std::runtime_error("Native later Main role failed to promote release.");
    Artist_ptr artist = std::make_shared<Artist>("991992");
    MasterRelease_ptr master = std::make_shared<MasterRelease>("991993");
    std::map<std::string, MasterRelease_ptr> masters;
    masters.emplace("991993", master);
    root = parse(R"({"results":[{"type":"master","id":"991993","title":"Master","role":"Main"},{"type":"master","id":"991993","title":"Master","role":"Other"},{"type":"master","id":"991993","title":"Master","role":"Other"}]})");
    try {
        Discogs::parseArtistReleases(root, artist.get(), SearchMode::AT, masters);
    } catch (...) {
        json_decref(root);
        throw;
    }
    json_decref(root);
    if (artist->master_releases.get_count() != 1 ||
        !artist->master_releases[0]->search_role.equals("Main") ||
        artist->master_releases[0]->search_roles.get_count() != 2)
        throw std::runtime_error("Native master duplicate demoted Main or duplicated visible role.");
    // Exercise the actual Jansson search parser with a differently titled
    // master and a matching release-version child. The original structured
    // hit must suppress unnecessary fallback even if the parent title does
    // not contain the requested track/release title.
    Artist_ptr grouped_artist = std::make_shared<Artist>("991994");
    std::map<std::string, MasterRelease_ptr> grouped_masters;
    root = parse(R"GROUP({"results":[{"type":"master","id":"991995","title":"Compilation","role":"Other"},{"type":"release","id":"991996","title":"A New Day (Extended Mix)","master_id":"991995","role":"Other"}]})GROUP");
    try {
        Discogs::parseArtistReleases(root, grouped_artist.get(), SearchMode::AT, grouped_masters);
    } catch (...) {
        json_decref(root);
        throw;
    }
    json_decref(root);
    if (grouped_artist->master_releases.get_count() != 1 ||
        grouped_artist->master_releases[0]->sub_releases.get_count() != 1)
        throw std::runtime_error("Native structured search lost grouped release version.");
    const auto& grouped_master = grouped_artist->master_releases[0];
    auto grouped_title = [](const Release_ptr& child) -> std::string_view {
        return child ? std::string_view(child->title.c_str()) : std::string_view{};
    };
    if (!discogger_search::plausible_release_group_title(
            "A New Day", grouped_master->title.c_str(),
            grouped_master->sub_releases, grouped_title) ||
        discogger_search::plausible_release_group_title(
            "Only You", grouped_master->title.c_str(),
            grouped_master->sub_releases, grouped_title))
        throw std::runtime_error("Native grouped version original-result fallback gate failed.");
    // The production parser's grouped concrete edition may end a named-mix
    // search; a matching master title alone must not. Keep all parsed rows.
    if (!discogger_search::sufficient_original_release_group_title(
            "", "A New Day (Extended Mix)", grouped_master->title.c_str(),
            grouped_master->sub_releases, grouped_title) ||
        discogger_search::sufficient_original_release_group_title(
            "", "A New Day (Radio Edit)", "A New Day (Radio Edit)",
            grouped_master->sub_releases, grouped_title) ||
        discogger_search::sufficient_original_release_group_title(
            "", "A New Day (Extended Mix)", "A New Day (Extended Mix)",
            std::vector<Release_ptr>{}, grouped_title) ||
        !discogger_search::sufficient_original_release_group_title(
            "", "Compilation", grouped_master->title.c_str(),
            grouped_master->sub_releases, grouped_title))
        throw std::runtime_error("Native concrete edition discovery gate failed.");
    // DG-R2-F004: use the actual parser and independent search graphs,
    // not only a manually assembled master fixture. The second query
    // returns the same master, an existing edition alias and a new one.
    Artist_ptr broader = std::make_shared<Artist>("0");
    std::map<std::string, MasterRelease_ptr> broader_masters;
    root = parse(R"GROUP({"results":[{"type":"master","id":"991995","title":"Compilation","role":"Main"},{"type":"release","id":"000991996","title":"A New Day (Extended Mix)","master_id":"991995"},{"type":"release","id":"992010","title":"A New Day (Radio Edit)","master_id":"991995"},{"type":"release","id":"000992010","title":"Duplicate new edition","master_id":"991995"}]})GROUP");
    try {
        Discogs::parseArtistReleases(root, broader.get(), SearchMode::AT, broader_masters);
    } catch (...) {
        json_decref(root);
        throw;
    }
    json_decref(root);
    if (broader->master_releases.get_count() != 1 ||
        broader->master_releases[0] == grouped_master)
        throw std::runtime_error("Native fallback parser did not isolate master graphs.");
    discogger_search::review_only_identity_filter edition_origin;
    discogger_search::remember_original_master(edition_origin, grouped_master);
    std::vector<Release_ptr> new_editions;
    const auto emit_new_edition = [&](const Release_ptr& value) { new_editions.push_back(value); };
    discogger_search::collect_review_only_editions(edition_origin, broader->master_releases[0], emit_new_edition);
    discogger_search::collect_review_only_editions(edition_origin, broader->master_releases[0], emit_new_edition);
    if (new_editions.size() != 1 || new_editions[0]->id != "992010" ||
        new_editions[0]->master_id != "991995" ||
        grouped_master->sub_releases.get_count() != 1 ||
        grouped_master->sub_releases[0]->id != "991996" ||
        grouped_master->search_role != "Other")
        throw std::runtime_error("Native parsed fallback editions lost concrete identity or original provenance.");
    log_msg("DISCOGGER_NATIVE_REVIEW_II_F004_PARSER=PASS");
    // Malformed provider identities must be rejected before cache lookups:
    // no phantom master, child, or standalone release may reach the UI.
    Artist_ptr invalid_artist = std::make_shared<Artist>("991997");
    std::map<std::string, MasterRelease_ptr> invalid_masters;
    root = parse(R"INVALID({"results":[
        {"type":"master","id":"-1","title":"Bad master"},
        {"type":"master","id":"2147483648","title":"Overflow master"},
        {"type":"release","id":"0","title":"Zero release"},
        {"type":"release","id":"123oops","title":"Partial ID"},
        {"type":"release","id":"410997","master_id":"not-an-id","title":"Bad parent"},
        {"type":"release","id":"99999999999999999999","title":"Overflow release"}
    ]})INVALID");
    try {
        Discogs::parseArtistReleases(root, invalid_artist.get(), SearchMode::AT, invalid_masters);
    } catch (...) {
        json_decref(root);
        throw;
    }
    json_decref(root);
    if (invalid_artist->master_releases.get_count() ||
        invalid_artist->releases.get_count() || !invalid_masters.empty())
        throw std::runtime_error("Native parser admitted invalid provider release IDs.");
    // UTF-8 punctuation, Latin accents and terminal DJ versions are
    // discovery-only equivalences; the original tags remain untouched.
    if (!discogger_search::plausible_release_title(
            "Café – L’Été", "Cafe - L'Ete (Extended Remix)") ||
        !discogger_search::plausible_release_title(
            "Only You (Instrumental Mix)", "Only You") ||
        discogger_search::plausible_release_title(
            "Café", "Cafeteria"))
        throw std::runtime_error("Native Unicode review-only title discovery failed.");
    log_msg("DISCOGGER_NATIVE_SEARCH_PREVIEW_FIELDS_QA=PASS");
}
#endif

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
// Actual Jansson + directory-recovery integration, exercised inside both
// original Win32/x64 foobar hosts on disposable TEMP cache files only.
static void runner_qa_native_cache_json_rollback() {
    namespace fs = std::filesystem;
    const fs::path active = fs::temp_directory_path() /
        ("discogger-json-rollback-qa-" + std::to_string(GetCurrentProcessId()) +
         "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path backup = discogger_cache::cache_backup_path(active);
    struct temp_cleanup {
        fs::path active, backup;
        ~temp_cleanup() {
            std::error_code ec;
            fs::remove_all(active, ec);
            ec.clear();
            fs::remove_all(backup, ec);
        }
    } cleanup{active, backup};
    auto write = [](const fs::path& path, const char* data) {
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Native JSON rollback QA fixture open failed.");
        out << data;
        out.close();
        if (!out.good()) throw std::runtime_error("Native JSON rollback QA fixture write failed.");
    };
    auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::runtime_error("Native JSON rollback QA fixture read failed.");
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    const fs::path payload = active / "page-0" / "root.json";
    write(payload, R"({"backup":true})");
    write(active / "taskreg.txt", "");
    if (!ol::cache_payload_is_valid_json(payload))
        throw std::runtime_error("Native Jansson rejected valid JSON.");
    // Test both Jansson's parser and the production reader in the actual
    // foobar host, not just a synthetic callback or source-level contract.
    json_error_t literal_error = {};
    json_t* literal = json_loads(R"({"backup":true})", JSON_DECODE_ANY, &literal_error);
    if (!literal || !json_is_object(literal)) {
        if (literal) json_decref(literal);
        throw std::runtime_error("Native Jansson rejected valid in-memory literal.");
    }
    json_decref(literal);
    ol::ol_cache real_reader;
    const auto payload_u8 = payload.u8string();
    const std::string payload_utf8(payload_u8.begin(), payload_u8.end());
    json_t* from_disk = real_reader.Read_JSON(payload_utf8.c_str());
    const bool disk_valid = from_disk && json_is_object(from_disk);
    if (from_disk) json_decref(from_disk);
    if (!disk_valid)
        throw std::runtime_error("Native offline cache reader rejected valid JSON.");
    // Exercise the production atomic JSON serializer on disposable data.
    json_t* generated = json_object();
    if (!generated || json_object_set_new(generated, "generated", json_true()) != 0) {
        if (generated) json_decref(generated);
        throw std::runtime_error("Native Jansson QA could not create object.");
    }
    const fs::path serialized = active / "serialized-qa.json";
    const auto serialized_u8 = serialized.u8string();
    const std::string serialized_utf8(serialized_u8.begin(), serialized_u8.end());
    const bool dump_ok = real_reader.Dump_JSON(serialized_utf8.c_str(), generated);
    json_decref(generated);
    if (!dump_ok || !ol::cache_payload_is_valid_json(serialized))
        throw std::runtime_error("Native atomic JSON serializer did not roundtrip.");

    fs::copy(active, backup, fs::copy_options::recursive);
    write(payload, R"({"broken":)");
    json_t* corrupt_read = real_reader.Read_JSON(payload_utf8.c_str());
    const bool corrupt_rejected = corrupt_read && json_is_array(corrupt_read);
    if (corrupt_read) json_decref(corrupt_read);
    if (!corrupt_rejected)
        throw std::runtime_error("Native offline reader accepted truncated JSON.");
    if (ol::cache_payload_is_valid_json(payload) ||
        !discogger_cache::cache_has_marker(active) ||
        discogger_cache::recover_cache_directory(active) ||
        !fs::exists(backup) || read(payload) != R"({"broken":)")
        throw std::runtime_error("Native malformed active JSON did not preserve rollback.");
    if (!discogger_cache::recover_cache_directory(active, ol::cache_payload_is_valid_json) ||
        read(payload) != R"({"backup":true})" || fs::exists(backup))
        throw std::runtime_error("Native Jansson did not restore valid rollback.");
    fs::copy(active, backup, fs::copy_options::recursive);
    write(backup / "page-0" / "root.json", R"({"broken":)");
    if (discogger_cache::recover_cache_directory(active, ol::cache_payload_is_valid_json) ||
        !fs::exists(backup) || read(payload) != R"({"backup":true})")
        throw std::runtime_error("Native malformed backup was promoted or discarded.");
    write(backup / "page-0" / "root.json", R"({"backup":true})");
    if (!discogger_cache::recover_cache_directory(active, ol::cache_payload_is_valid_json) ||
        fs::exists(backup))
        throw std::runtime_error("Native valid JSON rollback cleanup failed.");
    // The actual native cache publisher must use this same Jansson
    // decoder on STAGED files, not only during interrupted-run recovery.
    // Both branches operate solely on this unique disposable TEMP fixture.
    {
        discogger_cache::directory_cache_transaction tx(
            active, ol::cache_payload_is_valid_json);
        if (!tx.ready()) throw std::runtime_error("Native JSON stage guard could not start.");
        write(tx.staging_directory() / "page-0" / "root.json", R"({"broken":)");
        if (tx.publish("invalid"))
            throw std::runtime_error("Native Jansson published malformed staged JSON.");
    }
    if (read(payload) != R"({"backup":true})" || fs::exists(backup))
        throw std::runtime_error("Native malformed staged JSON changed valid active cache.");
    {
        discogger_cache::directory_cache_transaction tx(
            active, ol::cache_payload_is_valid_json);
        if (!tx.ready()) throw std::runtime_error("Native valid JSON stage could not start.");
        write(tx.staging_directory() / "page-0" / "root.json", R"({"fresh":true})");
        if (!tx.publish("fresh"))
            throw std::runtime_error("Native Jansson rejected valid staged JSON.");
    }
    if (read(payload) != R"({"fresh":true})" || fs::exists(backup))
        throw std::runtime_error("Native valid staged JSON publication did not preserve cache.");
    log_msg("DISCOGGER_NATIVE_JSON_ROLLBACK_QA=PASS");
}
#endif

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
// Run the real Jansson master-version parser inside both original foobar
// hosts. All objects and JSON are synthetic; no provider or user-media I/O.
// Real Jansson positive/negative page-2 and abort transaction coverage.
 // The production stage function is used by the real MasterRelease loader.
static void runner_qa_native_master_page_transaction() {
    json_error_t error = {};
    json_t* first = json_loads(
        R"({"versions":[{"id":"410996","title":"Updated partial"},{"id":"410997","title":"Second version"}]})",
        JSON_DECODE_ANY, &error);
    json_t* second = json_loads(
        R"({"versions":[{"id":"410998","title":"Third version"}]})",
        JSON_DECODE_ANY, &error);
    json_t* invalid = json_loads(
        R"({"versions":[{"id":"not-an-id","title":"Invalid page two"}]})",
        JSON_DECODE_ANY, &error);
    json_t* duplicateAcross = json_loads(
        R"({"versions":[{"id":"410997","title":"Repeated from page one"}]})",
        JSON_DECODE_ANY, &error);
    json_t* duplicateWithin = json_loads(
        R"({"versions":[{"id":"410999"},{"id":"410999"}]})",
        JSON_DECODE_ANY, &error);
    json_t* missingArray = json_loads(
        R"({"versions":null})",
        JSON_DECODE_ANY, &error);
    json_t* emptyVersions = json_loads(
        R"({"versions":[]})", JSON_DECODE_ANY, &error);
    const std::vector<json_t*> fixtures{
        first, second, invalid, duplicateAcross, duplicateWithin, missingArray, emptyVersions};
    if (!first || !second || !invalid || !duplicateAcross ||
        !duplicateWithin || !missingArray || !emptyVersions) {
        for (json_t* fixture : fixtures) if (fixture) json_decref(fixture);
        throw std::runtime_error("Native master page-transaction JSON fixture failed.");
    }
    try {
        MasterRelease original("901996");
        Release_ptr visible_child = std::make_shared<Release>("410996");
        visible_child->title = "Visible before page one";
        original.sub_releases.append_single(visible_child);
        const std::vector<json_t*> good{first, second};
        MasterRelease_ptr staged = Discogs::stageMasterVersionPages(
            original, good, 0, []() {});
        if (original.loaded_releases || original.sub_releases.get_count() != 1 ||
            original.sub_releases[0] != visible_child ||
            visible_child->title != "Visible before page one" ||
            staged->sub_releases.get_count() != 3 ||
            staged->sub_releases[0] == visible_child ||
            staged->sub_releases[0]->title != "Updated partial" ||
            staged->sub_releases[1]->id != "410997" ||
            staged->sub_releases[2]->id != "410998")
            throw std::runtime_error("Native master version stage mutated visible child or lost page two.");

        // Full pagination is authoritative even when old preview order and
        // membership disagree. Keep the prior graph intact until publication.
        MasterRelease reordered("901996");
        const auto old_later = std::make_shared<Release>("410998");
        const auto stale_child = std::make_shared<Release>("410999");
        stale_child->title = "Stale preview";
        reordered.sub_releases.append_single(old_later);
        reordered.sub_releases.append_single(stale_child);
        reordered.sub_releases.append_single(visible_child);
        const auto full = Discogs::stageMasterVersionPages(reordered, good, 0, []() {});
        if (full->sub_releases.get_count() != 3 ||
            full->sub_releases[0]->id != "410996" ||
            full->sub_releases[1]->id != "410997" ||
            full->sub_releases[2]->id != "410998" ||
            full->sub_releases[0] == visible_child ||
            full->sub_releases[2] == old_later ||
            reordered.sub_releases.get_count() != 3 ||
            reordered.sub_releases[0] != old_later ||
            reordered.sub_releases[1] != stale_child ||
            reordered.sub_releases[2] != visible_child ||
            visible_child->title != "Visible before page one")
            throw std::runtime_error("Native full version order/membership retained stale rows.");
        const std::vector<json_t*> emptyPages{emptyVersions};
        const auto empty = Discogs::stageMasterVersionPages(reordered, emptyPages, 0, []() {});
        if (empty->sub_releases.get_count() || reordered.sub_releases.get_count()!=3)
            throw std::runtime_error("Native authoritative empty version set retained old rows.");
        // The extra post-parse cancellation fence must not touch the live graph.
        for (int stop_at : {4, 7}) {
            int calls = 0;
            bool aborted = false;
            try {
                (void)Discogs::stageMasterVersionPages(reordered, good, 0, [&]() {
                    if (++calls == stop_at) throw exception_aborted();
                });
            } catch (const exception_aborted&) { aborted = true; }
            if (!aborted || reordered.sub_releases.get_count()!=3 ||
                reordered.sub_releases[1]!=stale_child || stale_child->title!="Stale preview")
                throw std::runtime_error("Native full version reconciliation leaked cancelled data.");
        }

        // Empty AT master has no prior matching identities to restrict a
        // subsequent explicit expansion. All pages remain full-scope.
        MasterRelease no_preview("901996");
        for (int mode : {static_cast<int>(SearchMode::AT),
                         SearchMode::AT | SearchMode::VA}) {
            for (const auto& pages : {good, std::vector<json_t*>{emptyVersions, first, second}}) {
                const auto all = Discogs::stageMasterVersionPages(no_preview, pages, mode, []() {});
                if (all->sub_releases.get_count()!=3 ||
                    all->sub_releases[0]->id!="410996" || all->sub_releases[1]->id!="410997" ||
                    all->sub_releases[2]->id!="410998" || no_preview.sub_releases.get_count() ||
                    no_preview.loaded_releases)
                    throw std::runtime_error("Native empty AT master scope lost versions.");
            }
            const auto one = Discogs::stageMasterVersionPages(no_preview, {first}, mode, []() {});
            if (one->sub_releases.get_count()!=2 || one->sub_releases[1]->id!="410997")
                throw std::runtime_error("Native empty AT master scope lost versions.");
            const auto zero = Discogs::stageMasterVersionPages(no_preview, emptyPages, mode, []() {});
            if (zero->sub_releases.get_count() || no_preview.sub_releases.get_count())
                throw std::runtime_error("Native AT master scope failed closed empty result.");
            for (auto bad : {invalid, duplicateAcross}) {
                bool caught=false;
                try { (void)Discogs::stageMasterVersionPages(no_preview, {first,bad}, mode, []() {}); }
                catch(const foo_discogs_exception&) { caught=true; }
                if (!caught || no_preview.sub_releases.get_count() || no_preview.loaded_releases)
                    throw std::runtime_error("Native AT master scope failed closed validation.");
            }
            int calls=0;
            bool aborted=false;
            try {
                (void)Discogs::stageMasterVersionPages(no_preview, good, mode, [&]() {
                    if (++calls==4) throw exception_aborted();
                });
            } catch(const exception_aborted&) { aborted=true; }
            if (!aborted || no_preview.sub_releases.get_count() || no_preview.loaded_releases)
                throw std::runtime_error("Native AT master scope failed closed cancellation.");
        }

        // AT partial mode must update the matching preloaded child only,
        // excluding unrelated versions even when later pages contain them.
        MasterRelease_ptr partial = Discogs::stageMasterVersionPages(
            original, good, SearchMode::AT, []() {});
        if (partial->sub_releases.get_count() != 1 ||
            partial->sub_releases[0] == visible_child ||
            partial->sub_releases[0]->title != "Updated partial" ||
            visible_child->title != "Visible before page one")
            throw std::runtime_error("Native partial master selection leaked a full-version child.");

        bool rejected = false;
        try {
            const std::vector<json_t*> bad{first, invalid};
            (void)Discogs::stageMasterVersionPages(original, bad, 0, []() {});
        } catch (const foo_discogs_exception&) { rejected = true; }
        if (!rejected || original.sub_releases.get_count() != 1 ||
            visible_child->title != "Visible before page one")
            throw std::runtime_error("Native invalid master page two leaked partial data.");

        // A duplicate identity on a later page or within one page is
        // ambiguous even if the parser would normally deduplicate it.
        // Neither form may overwrite the last visible child snapshot.
        const std::vector<std::vector<json_t*>> malformedPages{
            {first, duplicateAcross}, {duplicateWithin}, {first, missingArray}};
        for (const auto& badPages : malformedPages) {
            rejected = false;
            try {
                (void)Discogs::stageMasterVersionPages(original, badPages, 0, []() {});
            } catch (const foo_discogs_exception&) { rejected = true; }
            if (!rejected || original.sub_releases.get_count() != 1 ||
                original.sub_releases[0] != visible_child ||
                visible_child->title != "Visible before page one")
                throw std::runtime_error("Native duplicate/incomplete master page leaked partial data.");
        }

        for (int stop_at : {2, 3}) {
            int checks = 0;
            rejected = false;
            try {
                (void)Discogs::stageMasterVersionPages(original, good, 0, [&]() {
                    if (++checks == stop_at) throw exception_aborted();
                });
            } catch (const exception_aborted&) { rejected = true; }
            if (!rejected || original.sub_releases.get_count() != 1 ||
                visible_child->title != "Visible before page one")
                throw std::runtime_error("Native aborted master pagination leaked partial data.");
        }
        original.sub_releases = std::move(staged->sub_releases);
        original.loaded_releases = true;
        if (original.sub_releases.get_count() != 3 ||
            original.sub_releases[0]->title != "Updated partial" ||
            visible_child->title != "Visible before page one")
            throw std::runtime_error("Native complete master page commit failed.");
    } catch (...) {
        for (json_t* fixture : fixtures) json_decref(fixture);
        throw;
    }
    for (json_t* fixture : fixtures) json_decref(fixture);
    log_msg("DISCOGGER_NATIVE_MASTER_PAGE_TRANSACTION_QA=PASS");
}

static void runner_qa_native_master_child_isolation() {
    MasterRelease_ptr visible_master = std::make_shared<MasterRelease>("901991");
    Release_ptr visible_child = std::make_shared<Release>("410991");
    visible_child->title = "Visible partial before request";
    visible_master->sub_releases.append_single(visible_child);
    MasterRelease_ptr staged = std::make_shared<MasterRelease>(visible_master->id.get_ptr());
    for (const Release_ptr& child : visible_master->sub_releases) {
        staged->sub_releases.append_single(
            child ? std::make_shared<Release>(*child) : Release_ptr());
    }
    if (staged->sub_releases[0] == visible_child)
        throw std::runtime_error("Master child snapshot still aliases the visible Release.");
    const char* partial_json = R"({"versions":[{"id":"410991","title":"Completed partial preview","label":"QA Label","format":"Digital","year":"2026"},{"id":"999999","title":"Unrelated version"}]})";
    json_error_t error = {};
    json_t* root = json_loads(partial_json, JSON_DECODE_ANY, &error);
    if (!root) throw std::runtime_error("Native master partial JSON fixture did not parse.");
    try {
        Discogs::parseMasterVersions(root, staged.get(), SearchMode::AT, true);
    } catch (...) {
        json_decref(root);
        throw;
    }
    json_decref(root);
    if (visible_child->title != "Visible partial before request" ||
        visible_child->loaded_preview || visible_master->loaded_releases ||
        visible_master->sub_releases.get_count() != 1 ||
        staged->sub_releases.get_count() != 1 ||
        staged->sub_releases[0] == visible_child ||
        staged->sub_releases[0]->title != "Completed partial preview" ||
        !staged->sub_releases[0]->loaded_preview ||
        staged->sub_releases[0]->id != visible_child->id)
        throw std::runtime_error("Native staged partial preview changed visible child or lost parsed fields.");
    // Negative stale completion: a rejected stage has no path to mutate the
    // visible child, even though its private preview was populated.
    if (visible_child->title != "Visible partial before request")
        throw std::runtime_error("Stale master child preview leaked before UI publication.");
    // Positive current completion: publish exactly the isolated child once.
    visible_master->sub_releases = staged->sub_releases;
    visible_master->loaded_releases = true;
    if (visible_master->sub_releases.get_count() != 1 ||
        visible_master->sub_releases[0]->title != "Completed partial preview" ||
        visible_child->title != "Visible partial before request")
        throw std::runtime_error("Native master child publication lost preview or mutated old pointer.");

    MasterRelease_ptr full = std::make_shared<MasterRelease>("901992");
    const char* full_json = R"({"versions":[{"id":"410992","title":"First version"},{"id":"410992","title":"Duplicate version"},{"id":"410993","title":"Second version"}]})";
    root = json_loads(full_json, JSON_DECODE_ANY, &error);
    if (!root) throw std::runtime_error("Native master full JSON fixture did not parse.");
    try {
        Discogs::parseMasterVersions(root, full.get(), 0, true);
    } catch (...) {
        json_decref(root);
        throw;
    }
    json_decref(root);
    if (full->sub_releases.get_count() != 2 ||
        !full->sub_releases[0] || !full->sub_releases[1] ||
        full->sub_releases[0]->id != "410992" ||
        full->sub_releases[0]->title != "First version" ||
        full->sub_releases[1]->id != "410993" ||
        full->sub_releases[1]->title != "Second version" ||
        !full->sub_releases[0]->loaded_preview ||
        !full->sub_releases[1]->loaded_preview)
        throw std::runtime_error("Native isolated master full versions duplicated or lost identity.");
    log_msg("DISCOGGER_NATIVE_MASTER_CHILD_ISOLATION_QA=PASS");
}
#endif

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
std::array<size_t, 3> CFindReleaseDialog::runner_qa_live_search_probe(const char* expected_release_id) {
    if (!::IsWindow(m_hWnd) || !::IsWindow(m_artist_list) || !::IsWindow(m_release_tree))
        throw std::runtime_error("Live result inspection requires an open native Find Releases dialog.");
    const auto artists = m_alist.Get_Artists();
    size_t known_release_matches = 0;
    for (size_t i = 0; i < artists.get_count(); ++i) {
        const Artist_ptr& artist = artists[i];
        if (!artist) continue;
        for (size_t j = 0; j < artist->releases.get_count(); ++j) {
            const Release_ptr& release = artist->releases[j];
            if (release && release->id.equals(expected_release_id)) {
                ++known_release_matches;
            }
        }
        for (size_t j = 0; j < artist->master_releases.get_count(); ++j) {
            const MasterRelease_ptr& master = artist->master_releases[j];
            if (!master) continue;
            if (master->main_release_id.equals(expected_release_id)) {
                ++known_release_matches;
            }
            // Database-search releases may be grouped below a master even
            // when the known release is not that master's main release.
            for (const Release_ptr& subrelease : master->sub_releases) {
                if (subrelease && subrelease->id.equals(expected_release_id)) {
                    ++known_release_matches;
                }
            }
        }
    }
    // Observe only. The real search must publish its own tree; the QA
    // inspector must not call the presenter and mask a missing auto-display.
    return {artists.get_count(), known_release_matches, m_dctree.Get_Size()};
}

static void runner_qa_tracker_selection_consensus(const metadb_handle_list& files) {
    file_info_impl original;
    if (!files.get_count() || !files[0] || !files[0]->get_info(original))
        throw std::runtime_error("Tracker selection QA needs a synthetic source.");
    metadb_handle_list selected;
    for (const char* suffix : {".tracker-consensus-qa-a", ".tracker-consensus-qa-b"}) {
        pfc::string8 path = files[0]->get_path();
        path << suffix;
        selected.add_item(metadb::get()->handle_create(playable_location_impl(path, 0)));
    }
    if (selected[0] == selected[1] || selected[0] == files[0] || selected[1] == files[0])
        throw std::runtime_error("Tracker selection QA handle collision.");
    const auto stats = files[0]->get_filestats();
    id_tracer tracer;
    const auto check = [&](const char* r1, const char* r2, const char* m1, const char* m2,
                           size_t expected_release, size_t expected_master,
                           const char* extra = nullptr, bool reverse = false) {
        const char* releases[] = {r1, r2};
        const char* masters[] = {m1, m2};
        auto hints = metadb_hint_list_v3::create();
        for (size_t i = 0; i < 2; ++i) {
            file_info_impl info = original;
            info.meta_remove_field(TAG_RELEASE_ID);
            info.meta_remove_field(TAG_MASTER_RELEASE_ID);
            if (releases[i]) info.meta_set(TAG_RELEASE_ID, releases[i]);
            if (masters[i]) info.meta_set(TAG_MASTER_RELEASE_ID, masters[i]);
            if (i == 1 && extra) info.meta_add(TAG_RELEASE_ID, extra);
            hints->add_hint_forced(selected[i], info, stats, true);
        }
        hints->on_done();
        metadb_handle_list input;
        input.add_item(selected[reverse ? 1 : 0]);
        input.add_item(selected[reverse ? 0 : 1]);
        tracer.init_tracker_tags(input);
        if (tracer.release_id != expected_release || tracer.master_id != expected_master ||
            tracer.release_tag != (expected_release != pfc_infinite) ||
            tracer.master_tag != (expected_master != pfc_infinite))
            throw std::runtime_error("Native initial tracker accepted a non-unanimous file identity.");
    };
    const size_t none = pfc_infinite;
    check("410997", "000410997", "410996", "000410996", 410997, 410996);
    check("410997", "410998", "410996", "410996", none, 410996);
    check("410997", "410998", "410996", "410996", none, 410996, nullptr, true);
    check("410997", nullptr, "410996", "410996", none, 410996);
    check(nullptr, "410997", "410996", "410996", none, 410996);
    check("410997", "410997", "410996", "410995", 410997, none);
    check("410997", "410997", nullptr, "410996", 410997, none);
    check("410997", "2147483648", "410996", "410996", none, 410996);
    check("410997", "410997junk", "410996", "410996", none, 410996);
    check("410997", "410997", "410996", "410996", none, 410996, "410998");
    check("410997", "410997", "410996", "410996", 410997, 410996);
    metadb_handle_list empty;
    tracer.init_tracker_tags(empty);
    if (tracer.has_release() || tracer.has_master() || tracer.release_tag || tracer.master_tag)
        throw std::runtime_error("Native empty tracker selection retained old identity.");
    log_msg("DISCOGGER_NATIVE_TRACKER_SELECTION_CONSENSUS_QA=PASS cases=12");
}

std::pair<size_t, size_t> CFindReleaseDialog::runner_qa_populated_search_rows() {
    if (!::IsWindow(m_hWnd) || !::IsWindow(m_artist_list) || !::IsWindow(m_release_tree))
        throw std::runtime_error("Synthetic result QA requires an open native Find Releases dialog.");
    // Exercise the real HWND edit and button handler on rejected inputs.
    // Preserve protected live-search counters: synthetic QA is not OAuth QA.
    const pfc::string8 saved_edit = uGetWindowText(m_edit_artist);
    const QueryDefMap saved_query = m_qdm_search_query;
    const auto saved_mode = m_query_mode;
    const auto saved_filter_flags = conf.find_release_filter_flag;
    const pfc::string8 saved_expression = m_search_expression;
    const pfc::string8 saved_artist = m_search_artist;
    const auto saved_epoch = m_search_request_epoch.current();
    std::array<std::atomic<unsigned>*, 15> counters = {{
        &discogger_live_search_qa::button,
        &discogger_live_search_qa::input_nonempty,
        &discogger_live_search_qa::input_nonempty_calls,
        &discogger_live_search_qa::input_empty_calls,
        &discogger_live_search_qa::input_member_valid,
        &discogger_live_search_qa::input_hwnd_match,
        &discogger_live_search_qa::input_member_length,
        &discogger_live_search_qa::input_live_length,
        &discogger_live_search_qa::parsed_fields,
        &discogger_live_search_qa::query_minimal,
        &discogger_live_search_qa::query_detected,
        &discogger_live_search_qa::alt_mode,
        &discogger_live_search_qa::early_exit,
        &discogger_live_search_qa::routed,
        &discogger_live_search_qa::repeat_query
    }};
    std::array<unsigned, 15> saved_counters{};
    for (size_t i = 0; i < counters.size(); ++i)
        saved_counters[i] = counters[i]->load();
    bool rejected_inputs_preserved = true;
    for (const char* rejected : {" ", "various", "various artists"}) {
        uSetWindowText(m_edit_artist, rejected);
        BOOL handled = FALSE;
        OnButtonSearch(0, IDC_BTN_SEARCH, nullptr, handled);
        rejected_inputs_preserved &=
            m_qdm_search_query == saved_query && m_query_mode == saved_mode &&
            conf.find_release_filter_flag == saved_filter_flags &&
            m_search_expression.equals(saved_expression) &&
            m_search_artist.equals(saved_artist) &&
            m_search_request_epoch.current() == saved_epoch;
    }
    uSetWindowText(m_edit_artist, saved_edit);
    for (size_t i = 0; i < counters.size(); ++i)
        counters[i]->store(saved_counters[i]);
    if (!rejected_inputs_preserved)
        throw std::runtime_error("Native rejected search changed active query or result state.");
    // Native, network-free round trip for copied Discogs search URLs:
    // UrlToMap fills a map, then the normalized text must be parsed afresh.
    QueryDefMap url_fields{};
    const pfc::string8 copied_query(
        "https://www.discogs.com/search/?type=all&artist=Matt%20Fax&title=Only%20You");
    std::pair<std::string, std::string> normalized_query{};
    if (!search_query::UrlToMap(copied_query, url_fields) ||
        !search_query::MapToText(url_fields, normalized_query, false) ||
        normalized_query.first.empty())
        throw std::runtime_error("Native Discogs query URL normalization failed.");
    url_fields = {};
    if (!search_query::TextToMap(normalized_query.first.c_str(), url_fields) ||
        !search_query::IsMinimal(url_fields))
        throw std::runtime_error("Native normalized query could not be reparsed.");
    log_msg("DISCOGGER_NATIVE_QUERY_URL_REPARSE_QA=PASS");
    log_msg("DISCOGGER_NATIVE_REJECTED_SEARCH_STATE_QA=PASS");
    // Run the production native edit-field URL parser in original foobar
    // Win32/x64 hosts. API/share links are lookup hints, not tag approvals.
    for (const auto& reference : {
        std::pair<const char*, const char*>{"HTTPS://WWW.DISCOGS.COM/RELEASE/00038012673-Title", "38012673"},
        {"https://api.discogs.com/releases/37332711", "37332711"},
        {"//discogs.com/de/release/36397609-Remix", "36397609"},
        {"https://api.discogs.com/releases/36819730", "36819730"},
        {"https://api.discogs.com/releases/35534398", "35534398"}
    }) {
        std::string parsed("unchanged");
        if (!discogger_search::parse_discogs_reference(
                reference.first, discogger_search::discogs_reference_kind::release,
                parsed) || parsed != reference.second)
            throw std::runtime_error("Native direct Discogs release reference failed.");
    }
    for (const char* invalid : {
        "https://api.discogs.com.evil.example/releases/38012673",
        "https://api.discogs.com/releases/38012673-Injected",
        "https://api.discogs.com/releases/2147483648",
        "https://api.discogs.com/artists/38012673"
    }) {
        std::string parsed("unchanged");
        if (discogger_search::parse_discogs_reference(
                invalid, discogger_search::discogs_reference_kind::release,
                parsed) || parsed != "unchanged")
            throw std::runtime_error("Native direct Discogs URL accepted an unsafe identity.");
    }
    log_msg("DISCOGGER_NATIVE_DIRECT_REFERENCE_QA=PASS");
    // Exercise the real completion handler with the same artist ID twice.
    // Once a newer request exists an older reply cannot consume its slot,
    // regardless of which response arrives first.
    {
        const auto saved_pending = m_loading_selection_id;
        const auto previous_epoch = m_profile_request_epoch.current();
        const auto selected = m_alist.Get_Selected_Id();
        const pfc::string8 id = selected.get_length() ? selected : pfc::string8("8001");
        auto artist = std::make_shared<Artist>(id);
        const auto numeric_id = discogger_ui::artist_id_or_invalid(id.get_ptr());
        if (numeric_id == pfc_infinite) throw std::runtime_error("Invalid QA artist");
        cupdRelSrc older(updRelSrc::ArtistProfile), newer(updRelSrc::ArtistProfile);
        older.profile_ticket = m_profile_request_epoch.begin();
        newer.profile_ticket = m_profile_request_epoch.begin();
        m_loading_selection_id = numeric_id;
        on_get_artist_done(older, artist);
        if (m_loading_selection_id != numeric_id) throw std::runtime_error("Stale profile consumed newer request");
        on_get_artist_done(newer, artist);
        if (m_loading_selection_id != pfc_infinite) throw std::runtime_error("Current profile was discarded");
        on_get_artist_done(older, artist);
        m_loading_selection_id = saved_pending;
        m_profile_request_epoch.rollback_failed_start(newer.profile_ticket, previous_epoch);
    }
    runner_qa_native_cache_json_rollback();
    runner_qa_native_master_page_transaction();
    runner_qa_native_master_child_isolation();
    runner_qa_native_search_preview_fields();
    CTrackMatchingDialog::test_selection_recovery(m_hWnd, m_items);
    runner_qa_tracker_selection_consensus(m_items);
    // Run the same SDK-independent failure classifier inside the original
    // Win32/x64 foobar host. No network, OAuth, tags or cache writes.
    for (int status : {401, 403, 404, 429}) {
        const std::string_view message(discogger_net::discogs_search_http_error_message(status));
        const std::string expected_status = "HTTP " + std::to_string(status);
        if (message.find(expected_status) == std::string_view::npos ||
            message.find("oauth_token") != std::string_view::npos ||
            message.find("https://") != std::string_view::npos)
            throw std::runtime_error("Native Discogs search HTTP failure classification failed.");
    }
    if (std::string_view(discogger_net::discogs_search_http_error_message(503))
            .find("server unavailable") == std::string_view::npos)
        throw std::runtime_error("Native Discogs search server failure classification failed.");
    log_msg("DISCOGGER_NATIVE_HTTP_SEARCH_FAILURE_QA=PASS");

    // Actual foobar Win32/x64 pfc::array_t publication barrier: an optional
    // provider/preview exception cannot expose half-built exact/other rows.
    pfc::array_t<Artist_ptr> visible_exact, visible_other;
    visible_exact.append_single(std::make_shared<Artist>("8001"));
    visible_other.append_single(std::make_shared<Artist>("8002"));
    bool injected_failure = false;
    try {
        discogger_search::staged_search_result_pair<pfc::array_t<Artist_ptr>> discarded;
        discarded.exact.append_single(std::make_shared<Artist>("8003"));
        discarded.other.append_single(std::make_shared<Artist>("8004"));
        throw std::runtime_error("Injected optional provider failure before publication.");
    } catch (const std::runtime_error&) {
        injected_failure = true;
    }
    if (!injected_failure || visible_exact.get_count() != 1 ||
        visible_other.get_count() != 1 || visible_exact[0]->id != "8001" ||
        visible_other[0]->id != "8002")
        throw std::runtime_error("Native advanced-search failure leaked staged rows.");
    discogger_search::staged_search_result_pair<pfc::array_t<Artist_ptr>> completed;
    completed.exact.append_single(std::make_shared<Artist>("8005"));
    completed.other.append_single(std::make_shared<Artist>("8006"));
    completed.publish(visible_exact, visible_other);
    if (visible_exact.get_count() != 1 || visible_other.get_count() != 1 ||
        visible_exact[0]->id != "8005" || visible_other[0]->id != "8006")
        throw std::runtime_error("Native advanced-search publication failed.");
    // Original foobar Release/pfc::string8 title-level rollback, no network.
    for (const char* id : {"38012673", "37332711", "36397609",
                           "36819730", "35534398"}) {
        Release_ptr candidate = std::make_shared<Release>(id);
        candidate->title = "Last valid search title";
        bool caught = false;
        try {
            discogger_preview::refresh_search_preview_title(candidate->title, [&] {
                if (candidate->title.length() != 0)
                    throw std::runtime_error("Native preview did not clear title.");
                candidate->title = "Partial provider title";
                throw std::runtime_error("Synthetic cancelled preview");
            });
        } catch (const std::runtime_error&) { caught = true; }
        if (!caught || !candidate->title.equals("Last valid search title"))
            throw std::runtime_error("Native preview cancellation lost prior title.");
        discogger_preview::refresh_search_preview_title(candidate->title, [&] {
            if (candidate->title.length() != 0)
                throw std::runtime_error("Native empty preview did not refresh.");
        });
        if (!candidate->title.equals("Last valid search title"))
            throw std::runtime_error("Native empty preview lost prior title.");
        discogger_preview::refresh_search_preview_title(candidate->title, [&] {
            candidate->title = "New valid provider title";
        });
        if (!candidate->title.equals("New valid provider title"))
            throw std::runtime_error("Native preview failed to publish new title.");
    }
    log_msg("DISCOGGER_NATIVE_PREVIEW_TITLE_ROLLBACK_QA=PASS");
    log_msg("DISCOGGER_NATIVE_SEARCH_RESULT_TRANSACTION_QA=PASS");
    // Exercise the production advanced-search preview in original foobar
    // Win32/x64 hosts with two numerical aliases per release/master identity.
    pfc::array_t<Artist_ptr> alias_artists;
    Artist_ptr first_alias = std::make_shared<Artist>("0");
    first_alias->releases.append_single(std::make_shared<Release>("38012673"));
    first_alias->search_order_master.append_single(false);
    first_alias->master_releases.append_single(std::make_shared<MasterRelease>("37332711"));
    first_alias->search_order_master.append_single(true);
    Artist_ptr second_alias = std::make_shared<Artist>("0");
    second_alias->releases.append_single(std::make_shared<Release>("00038012673"));
    second_alias->search_order_master.append_single(false);
    second_alias->master_releases.append_single(std::make_shared<MasterRelease>("00037332711"));
    second_alias->search_order_master.append_single(true);
    alias_artists.append_single(first_alias);
    alias_artists.append_single(second_alias);
    const Artist_ptr alias_preview = combined_advanced_search_preview(alias_artists);
    if (alias_preview->releases.get_count() != 1 ||
        alias_preview->master_releases.get_count() != 1 ||
        alias_preview->search_order_master.get_count() != 2)
        throw std::runtime_error("Native Discogs numeric identity dedup failed.");
    // Exercise the same bounded fallback controller used by the real search
    // inside each original Win32/x64 foobar host (no network or user media).
    const auto fallback_plan = discogger_search::build_fallback_plan(
        "Producer feat. Guest", "A New Day", "");
    discogger_search::fallback_query_budget fallback_budget(fallback_plan.size());
    if (fallback_plan.size() != 3 || !fallback_budget.begin())
        throw std::runtime_error("Native fallback planner/budget failed.");
    fallback_budget.observe(true); // nonempty but unrelated first phase
    if (!fallback_budget.can_continue() || !fallback_budget.begin())
        throw std::runtime_error("Native fallback stopped on an unrelated first result.");
    fallback_budget.observe(false);
    if (!fallback_budget.begin() || fallback_budget.can_continue())
        throw std::runtime_error("Native fallback query bound or continuation failed.");
    // Verify the production native planner searches a named remix under
    // both its exact edition and the base artist-scoped release index
    // before a bounded broad-title request. No candidate is auto-approved.
    const auto edition_plan = discogger_search::build_fallback_plan(
        "Matt Fax", "Only You (John Smith Remix)", "");
    if (edition_plan.size() != 3 ||
        edition_plan[0].release_title_filter != "Only You (John Smith Remix)" ||
        edition_plan[1].artist_filter != "Matt Fax" ||
        edition_plan[1].release_title_filter != "Only You" ||
        edition_plan[2].q != "Only You" ||
        discogger_search::encode_fallback_query(edition_plan[1]) !=
            "artist=Matt%20Fax&release_title=Only%20You&type=release")
        throw std::runtime_error("Native edition base-title index fallback gate failed.");
    // Mixed collaboration + vocalist: the bounded partner query must not
    // drift to the featured singer. Exercise the real Win32/x64 planner.
    const auto mixed_plan = discogger_search::build_fallback_plan(
        "Kyau & Albert x Maywave feat. Singer", "1000 Years", "");
    if (mixed_plan.size() != 3 ||
        mixed_plan[0].artist_filter != "Kyau & Albert" ||
        mixed_plan[1].q != "Maywave" ||
        mixed_plan[1].title != "1000 Years" ||
        mixed_plan[2].q != "1000 Years" ||
        discogger_search::encode_fallback_query(mixed_plan[1]) !=
            "q=%22Maywave%22&title=1000%20Years")
        throw std::runtime_error("Native mixed-credit collaboration discovery gate failed.");
    // The native original-host fixture exercises the production discovery
    // gate, including a nonempty but irrelevant first-page title. Neither
    // this heuristic nor fallback candidates authorize a metadata write.
    if (!discogger_search::plausible_release_title(
            "Sun & Moon", "Above & Beyond - Sun & Moon") ||
        !discogger_search::plausible_release_title(
            "Only You (Extended Mix)", "Matt Fax - Only You") ||
        discogger_search::plausible_release_title(
            "Sun & Moon", "Above & Beyond - Sun & Moonlight") ||
        discogger_search::plausible_release_title(
            "1000 Years", "Unrelated Artist - 2000 Years"))
        throw std::runtime_error("Native structured-title fallback confidence gate failed.");
    // Real Win32/x64 foobar host exercises the production original-result
    // gate. A guest-only hit, permanent duo or wrong edition is not enough.
    if (!discogger_search::plausible_original_release_title(
            "Kyau & Albert x Maywave", "1000 Years",
            "Kyau & Albert - 1000 Years") ||
        !discogger_search::plausible_original_release_title(
            "Above & Beyond feat. Richard Bedford", "Sun & Moon",
            "Above & Beyond - Sun & Moon") ||
        discogger_search::plausible_original_release_title(
            "Kyau & Albert x Maywave", "1000 Years",
            "Maywave - 1000 Years") ||
        discogger_search::plausible_original_release_title(
            "Kyau & Albert", "1000 Years", "Kyau - 1000 Years") ||
        discogger_search::plausible_original_release_title(
            "Kyau & Albert x Maywave", "1000 Years (DJ Version)",
            "Kyau & Albert - 1000 Years (Radio Edit)"))
        throw std::runtime_error("Native collaboration primary-credit discovery gate failed.");
    if (!discogger_search::plausible_original_release_title("Artist", "Song (Extended Mix)", "Artist - Song") ||
        discogger_search::sufficient_original_release_title("Artist", "Song (Extended Mix)", "Artist - Song") ||
        discogger_search::sufficient_original_release_title("Artist", "Song (Extended Mix)", "Artist - Song (Radio Edit)") ||
        discogger_search::sufficient_original_release_title("Other", "Song (Extended Mix)", "Artist - Song (Extended Mix)") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song (Extended Mix)", "Artist - Song [Extended Mix]") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song", "Artist - Song (Radio Edit)") ||
        discogger_search::sufficient_original_release_title("Artist", "Song (Extended Mix) [Remastered]", "Artist - Song (Extended Mix)") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song (Extended Mix) [Remastered]", "Artist - Song [Extended Mix] (Remastered)"))
        throw std::runtime_error("Native explicit edition discovery gate failed.");
    if (!discogger_search::sufficient_original_release_title("Artist", "Song (Club Mix)", "Artist - Song [Club Mix]") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song (Original Version)", "Artist - Song - Original Version") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song (Remastered 2026)", "Artist - Song - Remastered 2026") ||
        discogger_search::sufficient_original_release_title("Artist", "Song (Remastered 2026)", "Artist - Song [Remastered 2025]") ||
        discogger_search::sufficient_original_release_title("Other", "Song (Club Mix)", "Song - Song [Club Mix]") ||
        !discogger_search::sufficient_original_release_title("Song", "Song (Club Mix)", "Song - Song [Club Mix]") ||
        !discogger_search::sufficient_original_release_title("Other", "Song - Part Two", "Song - Part Two") ||
        !discogger_search::sufficient_original_release_title("Other", "Song (Club Mix)", "Song - Club Mix"))
        throw std::runtime_error("Native version syntax and artist-credit discovery gate failed.");
    if (!discogger_search::sufficient_original_release_title("Artist", "Song Remix", "Artist - Song Remix") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song Remaster (Club Mix)", "Artist - Song Remaster [Club Mix]") ||
        discogger_search::sufficient_original_release_title("Artist", "Artist", "Artist - Song Remix") ||
        discogger_search::sufficient_original_release_title("Other", "Song Remix", "Artist - Song Remix") ||
        discogger_search::sufficient_original_release_title("Artist", "Song Remix (Club Mix)", "Artist - Song Remix") ||
        discogger_search::sufficient_original_release_title("Artist", "Song Remix (Club Mix)", "Artist - Song Remix [Radio Edit]") ||
        !discogger_search::sufficient_original_release_title("Producer feat. Guest", "Song Remix", "Producer - Song Remix") ||
        !discogger_search::sufficient_original_release_title("Other", "Song (John Remix)", "Song - John Remix"))
        throw std::runtime_error("Native literal version-word title discovery gate failed.");
    if (!discogger_search::sufficient_original_release_title("Artist (A - B)", "Song Remix", "Artist (A - B) - Song Remix") ||
        discogger_search::sufficient_original_release_title("Other", "Song Remix", "Artist (A - B) - Song Remix") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song (John (UK) Remix)", "Artist - Song [John (UK) Remix]") ||
        discogger_search::sufficient_original_release_title("Artist", "Song (John (UK) Remix)", "Artist - Song [John (US) Remix]") ||
        !discogger_search::explicit_track_version_conflict("Song (John (UK) Remix)", "Song (Jane (US) Remix)") ||
        discogger_search::without_terminal_mix_suffix("Song (John [UK) Remix)") != "Song (John [UK) Remix)")
        throw std::runtime_error("Native nested version and display-credit boundary gate failed.");
    // Existing public-reference corpus titles exercise the original search
    // helper in the actual native host. No Discogs HTTP call is made here.
    if (!discogger_search::sufficient_original_release_title("Björk", "Jóga (Howie B Main Mix)", "Björk - Jóga [Howie B Main Mix]") ||
        discogger_search::sufficient_original_release_title("Björk", "Jóga (Howie B Main Mix)", "Björk - Jóga") ||
        discogger_search::sufficient_original_release_title("Faithless", "Insomnia (Monster Mix)", "Faithless - Insomnia (Radio Edit)") ||
        !discogger_search::sufficient_original_release_title("Röyksopp", "Eple (Original Edit)", "Röyksopp - Eple — Original Edit") ||
        !discogger_search::sufficient_original_release_title("Artist", "Song Mix", "Artist - Song Mix") ||
        discogger_search::sufficient_original_release_title("Artist", "Artist", "Artist - Song Mix"))
        throw std::runtime_error("Native corpus Mix/Edit descriptor gate failed.");
    log_msg("DISCOGGER_NATIVE_EXPLICIT_EDITION_DISCOVERY_QA=PASS");
    log_msg("DISCOGGER_NATIVE_COLLAB_PRIMARY_CREDIT_QA=PASS");
    const size_t previous_mode = m_query_mode;
    m_query_mode = SearchMode::AT; // exercise the real advanced-search auto-preview path
    // Native HWND/list/tree regression: original exact result stays exact,
    // while the review-only group is visible without a second artist click.
    Artist_ptr original_origin = std::make_shared<Artist>("101");
    original_origin->name = "Original exact artist";
    original_origin->loaded_preview = true;
    original_origin->loaded_releases = true;
    Release_ptr original_version = std::make_shared<Release>("36397609");
    original_version->title = "Only You";
    original_version->loaded_preview = true;
    original_origin->releases.append_single(original_version);
    original_origin->search_order_master.append_single(false);
    Artist_ptr review_origin = std::make_shared<Artist>("0");
    review_origin->name = discogger_search::review_only_group_name.data();
    review_origin->loaded_preview = true;
    review_origin->loaded_releases = true;
    Release_ptr review_version = std::make_shared<Release>("38012673");
    review_version->title = "Via Balearia (review required)";
    review_version->loaded_preview = true;
    review_origin->releases.append_single(review_version);
    review_origin->search_order_master.append_single(false);
    pfc::array_t<Artist_ptr> origin_exact, origin_other;
    origin_exact.append_single(original_origin);
    origin_other.append_single(review_origin);
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_CHECKED);
    on_search_artist_done(origin_exact, origin_other, false);
    if (m_alist.Get_Artists().get_count() != 2 ||
        m_dctree.Get_Size() != 2 ||
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_UNCHECKED ||
        !m_alist.Get_Artists()[0]->id.equals("101") ||
        !m_alist.Get_Artists()[1]->id.equals("0"))
        throw std::runtime_error("Native original/fallback provenance or review visibility failed.");
    log_msg("DISCOGGER_NATIVE_FALLBACK_PROVENANCE_QA=PASS");

    // DG-R2-F004: a search-returned new edition under an already known
    // master must remain a separate selectable review candidate. Exercise
    // the same provenance collector and real native preview/artist controls.
    {
        auto original_master = std::make_shared<MasterRelease>("410700");
        original_master->title = "Synthetic original master";
        original_master->loaded_preview = true;
        original_master->main_release_id = "410701";
        auto old_child = std::make_shared<Release>("410702");
        old_child->master_id = original_master->id;
        old_child->title = "Original edition";
        old_child->loaded_preview = true;
        original_master->sub_releases.append_single(old_child);
        auto broader_master = std::make_shared<MasterRelease>("000410700");
        auto new_child = std::make_shared<Release>("410703");
        new_child->master_id = "410700";
        new_child->title = "Different edition";
        new_child->loaded_preview = true;
        broader_master->sub_releases.append_single(new_child);
        for (const char* alias_id : {"000410703", "000410702", "410701", "0"}) {
            auto duplicate = std::make_shared<Release>(alias_id);
            duplicate->master_id = "410700";
            broader_master->sub_releases.append_single(duplicate);
        }
        auto wrong_parent = std::make_shared<Release>("410704");
        wrong_parent->master_id = "410705";
        broader_master->sub_releases.append_single(wrong_parent);
        discogger_search::review_only_identity_filter provenance;
        discogger_search::remember_original_master(provenance, original_master);
        auto exact_artist = std::make_shared<Artist>("410710");
        exact_artist->name = "Synthetic exact artist";
        exact_artist->loaded_preview = exact_artist->loaded_releases = true;
        exact_artist->master_releases.append_single(original_master);
        exact_artist->search_order_master.append_single(true);
        auto broader_artist = std::make_shared<Artist>("0");
        broader_artist->name = discogger_search::review_only_group_name.data();
        broader_artist->loaded_preview = broader_artist->loaded_releases = true;
        const auto emit = [&](const Release_ptr& edition) {
            broader_artist->releases.append_single(edition);
            broader_artist->search_order_master.append_single(false);
        };
        discogger_search::collect_review_only_editions(provenance, broader_master, emit);
        discogger_search::collect_review_only_editions(provenance, broader_master, emit);
        pfc::array_t<Artist_ptr> exact_edition, other_edition, both;
        exact_edition.append_single(exact_artist);
        other_edition.append_single(broader_artist);
        both.append_single(exact_artist);
        both.append_single(broader_artist);
        const auto combined = combined_advanced_search_preview(both);
        if (combined->master_releases.get_count() != 1 ||
            combined->master_releases[0] != original_master ||
            combined->releases.get_count() != 1 ||
            combined->releases[0] != new_child ||
            new_child->master_id != "410700" ||
            original_master->sub_releases.get_count() != 1 ||
            original_master->sub_releases[0] != old_child)
            throw std::runtime_error("Native known-master edition projection failed.");
        CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_CHECKED);
        on_search_artist_done(exact_edition, other_edition, false);
        if (m_alist.Get_Artists().get_count() != 2 || m_dctree.Get_Size() < 2 ||
            IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_UNCHECKED)
            throw std::runtime_error("Native known-master edition visibility failed.");
        ShowArtistSearchResults(broader_artist);
        if (m_dctree.Get_Size() != 1)
            throw std::runtime_error("Native known-master edition was not selectable separately.");
        log_msg("DISCOGGER_NATIVE_REVIEW_II_F004_EDITION=PASS");
    }

    // Preserve the five cross-provider identities from the original fixture.
    Artist_ptr artist = std::make_shared<Artist>("0");
    artist->name = "Discogger synthetic search results";
    artist->loaded_preview = true;
    artist->loaded_releases = true;
    const std::pair<const char*, const char*> known[] = {
        {"38012673", "Via Balearia"},
        {"37332711", "1000 Years"},
        {"36397609", "Only You"},
        {"36819730", "Till You Let Go"},
        {"35534398", "Consciousness EP"}
    };
    for (const auto& record : known) {
        Release_ptr release = std::make_shared<Release>(record.first);
        release->title = record.second;
        release->loaded_preview = true;
        artist->releases.append_single(release);
        artist->search_order_master.append_single(false);
    }
    pfc::array_t<Artist_ptr> alternatives, exact;
    alternatives.append_single(artist);
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_CHECKED);
    on_search_artist_done(exact, alternatives, false);
    if (m_alist.Get_Artists().get_count() != 1 ||
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_UNCHECKED)
        throw std::runtime_error("Native populated alternative artist list/filter failed.");
    // No manual ShowArtistSearchResults call: callback must populate the real tree.
    const size_t initial_tree = m_dctree.Get_Size();
    if (initial_tree != 5)
        throw std::runtime_error("Native auto-preview did not publish five synthetic releases.");

    // Regression: a successful new query can return an artist identity but
    // zero versions. It must remove the previous five selectable releases,
    // and the next valid query must restore the real native preview tree.
    Artist_ptr empty_artist = std::make_shared<Artist>("301");
    empty_artist->name = "Artist without matching release versions";
    empty_artist->loaded_preview = true;
    empty_artist->loaded_releases = true;
    pfc::array_t<Artist_ptr> empty_artist_rows;
    empty_artist_rows.append_single(empty_artist);
    log_msg("DISCOGGER_NATIVE_EMPTY_VERSION_BEGIN");
    on_search_artist_done(exact, empty_artist_rows, false);
    log_msg("DISCOGGER_NATIVE_EMPTY_VERSION_CALLBACK_RETURNED");
    if (m_dctree.Get_Size() != 0 || m_alist.Get_Artists().get_count() != 1)
        throw std::runtime_error("Native empty-version search retained stale selectable release tree.");
    log_msg("DISCOGGER_NATIVE_EMPTY_VERSION_CLEARED");
    on_search_artist_done(exact, alternatives, false);
    log_msg("DISCOGGER_NATIVE_EMPTY_VERSION_RESTORED");
    if (m_dctree.Get_Size() != initial_tree)
        throw std::runtime_error("Native release tree failed to restore after empty-version search.");

    // Model the actual native GUI's successive review-only fallback phases:
    // an unrelated nonempty partner result, then a different relevant title
    // result. Both remain selectable suggestions; neither auto-tags media.
    Artist_ptr unrelated = std::make_shared<Artist>("201");
    unrelated->name = "Unrelated partner result";
    Release_ptr unrelated_release = std::make_shared<Release>("700001");
    unrelated_release->title = "Wrong Title";
    unrelated_release->loaded_preview = true;
    unrelated->releases.append_single(unrelated_release);
    unrelated->search_order_master.append_single(false);
    pfc::array_t<Artist_ptr> fallback_first;
    fallback_first.append_single(unrelated);
    on_search_artist_done(exact, fallback_first, false);
    if (m_dctree.Get_Size() != 1 || m_alist.Get_Artists().get_count() != 1)
        throw std::runtime_error("Native first nonempty fallback phase did not render.");
    Artist_ptr relevant = std::make_shared<Artist>("202");
    relevant->name = "Later title discovery";
    Release_ptr relevant_release = std::make_shared<Release>("700002");
    relevant_release->title = "A New Day";
    relevant_release->loaded_preview = true;
    relevant->releases.append_single(relevant_release);
    relevant->search_order_master.append_single(false);
    pfc::array_t<Artist_ptr> fallback_second;
    fallback_second.append_single(relevant);
    on_search_artist_done(exact, fallback_second, true);
    if (m_dctree.Get_Size() != 2 || m_alist.Get_Artists().get_count() != 2 ||
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_UNCHECKED)
        throw std::runtime_error("Native later fallback phase lost a review-only result.");

    // Multiple artist matches, mixed masters/releases, and duplicate IDs.
    Artist_ptr first = std::make_shared<Artist>("101");
    first->name = "First search match";
    Release_ptr first_release = std::make_shared<Release>("2844");
    first_release->title = "One More Time";
    first_release->loaded_preview = true;
    first->releases.append_single(first_release);
    first->search_order_master.append_single(false);
    MasterRelease_ptr first_master = std::make_shared<MasterRelease>("901");
    first_master->title = "Synthetic master";
    first_master->loaded_preview = true;
    first->master_releases.append_single(first_master);
    first->search_order_master.append_single(true);

    Artist_ptr second = std::make_shared<Artist>("102");
    second->name = "Second search match";
    Release_ptr duplicate_release = std::make_shared<Release>("2844");
    duplicate_release->title = "One More Time duplicate";
    duplicate_release->loaded_preview = true;
    second->releases.append_single(duplicate_release);
    second->search_order_master.append_single(false);
    Release_ptr second_release = std::make_shared<Release>("7809");
    second_release->title = "Hey Boy Hey Girl";
    second_release->loaded_preview = true;
    second->releases.append_single(second_release);
    second->search_order_master.append_single(false);
    MasterRelease_ptr duplicate_master = std::make_shared<MasterRelease>("901");
    duplicate_master->title = "Synthetic master duplicate";
    duplicate_master->loaded_preview = true;
    second->master_releases.append_single(duplicate_master);
    second->search_order_master.append_single(true);

    pfc::array_t<Artist_ptr> two_artists;
    two_artists.append_single(first);
    two_artists.append_single(second);
    second->name = first->name;
    on_search_artist_done(two_artists, exact, false);
    if (m_alist.Get_Artists().get_count() != 2 ||
        m_alist.Get_Artists()[0]->id.equals(m_alist.Get_Artists()[1]->id))
        throw std::runtime_error("R92 homonymous search artists lost independent identities");
    second->name = "Second search match";
    on_search_artist_done(two_artists, exact, false);
    if (m_alist.Get_Artists().get_count() != 2 || m_dctree.Get_Size() != 3)
        throw std::runtime_error("Multi-artist auto-preview did not deduplicate and display three releases/masters.");

    // Two provider phases can return artist 101 with DISJOINT payloads.
    // Both the automatic multi-artist tree and the manually chosen artist
    // must retain the union without changing the original cached objects.
    const size_t same_id_original_role =
        m_alist.Get_Artists()[0]->search_role_list_pos;
    Artist_ptr same_id_delta = std::make_shared<Artist>("101");
    same_id_delta->name = "Same artist, later provider page";
    Release_ptr same_id_release = std::make_shared<Release>("410001");
    same_id_release->title = "Late same-ID release";
    same_id_release->loaded_preview = true;
    same_id_delta->releases.append_single(same_id_release);
    same_id_delta->search_order_master.append_single(false);
    MasterRelease_ptr same_id_master = std::make_shared<MasterRelease>("410002");
    same_id_master->title = "Late same-ID master";
    same_id_master->loaded_preview = true;
    same_id_delta->master_releases.append_single(same_id_master);
    same_id_delta->search_order_master.append_single(true);
    pfc::array_t<Artist_ptr> same_id_delta_rows;
    same_id_delta_rows.append_single(same_id_delta);
    on_search_artist_done(same_id_delta_rows, exact, true);
    auto merged_same_id_rows = m_alist.Get_Artists();
    if (merged_same_id_rows.get_count() != 2 || m_dctree.Get_Size() != 5 ||
        merged_same_id_rows[0]->releases.get_count() != 2 ||
        merged_same_id_rows[0]->master_releases.get_count() != 2 ||
        merged_same_id_rows[0]->search_role_list_pos != same_id_original_role ||
        merged_same_id_rows[0]->loaded_releases ||
        first->releases.get_count() != 1 || first->master_releases.get_count() != 1 ||
        same_id_delta->releases.get_count() != 1 ||
        same_id_delta->master_releases.get_count() != 1)
        throw std::runtime_error("Native same-ID disjoint release/master union lost payload, role or cache isolation.");

    // Negative: repeat identical phase and same-ID duplicate with only old
    // IDs. Neither may add a tree node, change row identity, or grow arrays.
    on_search_artist_done(same_id_delta_rows, exact, true);
    Artist_ptr same_id_repeat = std::make_shared<Artist>("101");
    same_id_repeat->releases.append_single(first_release);
    same_id_repeat->search_order_master.append_single(false);
    same_id_repeat->master_releases.append_single(first_master);
    same_id_repeat->search_order_master.append_single(true);
    pfc::array_t<Artist_ptr> same_id_repeat_rows;
    same_id_repeat_rows.append_single(same_id_repeat);
    on_search_artist_done(same_id_repeat_rows, exact, true);
    merged_same_id_rows = m_alist.Get_Artists();
    if (merged_same_id_rows.get_count() != 2 || m_dctree.Get_Size() != 5 ||
        merged_same_id_rows[0]->releases.get_count() != 2 ||
        merged_same_id_rows[0]->master_releases.get_count() != 2 ||
        merged_same_id_rows[0]->search_role_list_pos != same_id_original_role)
        throw std::runtime_error("Native repeated same-ID payload duplicated rows or releases.");

    // Default_Action uses ShowArtistSearchResults on the selected partial
    // artist. Exercise its actual projection, not just the combined tree.
    ShowArtistSearchResults(merged_same_id_rows[0]);
    if (m_dctree.Get_Size() != 4)
        throw std::runtime_error("Native manually selected same-ID artist lost a late release or master.");

    // A later provider may use padded numeric aliases for the same artist,
    // release and master. Merge only the genuinely new typed child identities,
    // retain first-seen preview pointers, and reject malformed artist IDs.
    Artist_ptr padded_alias = std::make_shared<Artist>("000101");
    padded_alias->name = "Padded alias";
    Release_ptr padded_old_release = std::make_shared<Release>("00002844");
    padded_old_release->loaded_preview = true;
    padded_alias->releases.append_single(padded_old_release);
    padded_alias->search_order_master.append_single(false);
    Release_ptr padded_new_release = std::make_shared<Release>("000410003");
    padded_new_release->title = "New alias release";
    padded_new_release->loaded_preview = true;
    padded_alias->releases.append_single(padded_new_release);
    padded_alias->search_order_master.append_single(false);
    MasterRelease_ptr padded_old_master = std::make_shared<MasterRelease>("000901");
    padded_old_master->loaded_preview = true;
    padded_alias->master_releases.append_single(padded_old_master);
    padded_alias->search_order_master.append_single(true);
    MasterRelease_ptr padded_new_master = std::make_shared<MasterRelease>("000410004");
    padded_new_master->title = "New alias master";
    padded_new_master->loaded_preview = true;
    padded_alias->master_releases.append_single(padded_new_master);
    padded_alias->search_order_master.append_single(true);
    pfc::array_t<Artist_ptr> padded_rows;
    padded_rows.append_single(padded_alias);
    padded_rows.append_single(std::make_shared<Artist>("not-a-number"));
    on_search_artist_done(padded_rows, exact, true);
    auto alias_rows = m_alist.Get_Artists();
    if (alias_rows.get_count() != 2 ||
        alias_rows[0]->releases.get_count() != 3 ||
        alias_rows[0]->master_releases.get_count() != 3 ||
        alias_rows[0]->search_order_master.get_count() != 6 ||
        alias_rows[0]->search_role_list_pos != same_id_original_role ||
        alias_rows[0]->loaded_releases ||
        first->releases.get_count() != 1 || first->master_releases.get_count() != 1 ||
        padded_alias->releases.get_count() != 2 ||
        padded_alias->master_releases.get_count() != 2)
        throw std::runtime_error("Native padded artist aliases duplicated search rows or child identities.");
    // Exercise the actual native owner-data artist list with canonical IDs.
    if (m_alist.get_artist_id(0) != 101 ||
        discogger_ui::artist_id_or_invalid("000101") != 101 ||
        discogger_ui::artist_id_or_invalid("101junk") != pfc_infinite ||
        discogger_ui::artist_id_or_invalid("2147483648") != pfc_infinite ||
        discogger_ui::is_tracer_artist_id(discogger_ui::artist_id_or_invalid("0", true)))
        throw std::runtime_error("Native artist list numeric/tracer identity validation failed.");
    log_msg("DISCOGGER_NATIVE_ARTIST_ID_TRACER_QA=PASS");
    const Artist_ptr retained_alias_projection = alias_rows[0];
    on_search_artist_done(padded_rows, exact, true);
    alias_rows = m_alist.Get_Artists();
    if (alias_rows.get_count() != 2 ||
        alias_rows[0] != retained_alias_projection ||
        alias_rows[0]->releases.get_count() != 3 ||
        alias_rows[0]->master_releases.get_count() != 3 ||
        alias_rows[0]->search_role_list_pos != same_id_original_role)
        throw std::runtime_error("Native repeated padded artist aliases changed a stable search projection.");

    // Exact-only remains a distinct visible projection, including a late
    // same-ID exact update, without introducing alternative-only artists.
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_CHECKED);
    on_search_artist_done(two_artists, exact, false);
    on_search_artist_done(same_id_delta_rows, exact, true);
    if (m_alist.Get_Artists().get_count() != 2 ||
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_CHECKED ||
        m_dctree.Get_Size() != 5)
        throw std::runtime_error("Native exact-only same-ID union lost visibility or release tree.");
    if (!m_dctree.runner_qa_pending_expansion())
        throw std::runtime_error("Native parallel master expansion intents interfered.");
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_UNCHECKED);
    on_search_artist_done(two_artists, exact, false);
    if (m_dctree.Get_Size() != 3)
        throw std::runtime_error("Native new search did not reset previous same-ID union.");

    // Native regression: asynchronous updates append cumulative exact/other
    // buckets. Old code counted the visible alternatives as exact rows, lost
    // the newly appended exact artist, then appended old alternatives twice.
    Artist_ptr other_artist = std::make_shared<Artist>("105");
    other_artist->name = "Initial alternative";
    pfc::array_t<Artist_ptr> initial_others;
    initial_others.append_single(other_artist);
    on_search_artist_done(two_artists, initial_others, false);
    const auto first_rows = m_alist.Get_Artists();
    if (first_rows.get_count() != 3 || !first_rows[0] || !first_rows[1] ||
        !first_rows[2] || !first_rows[0]->id.equals("101") ||
        !first_rows[1]->id.equals("102") || !first_rows[2]->id.equals("105"))
        throw std::runtime_error("Native initial exact/other artist rows were incorrectly ordered.");
    const size_t original_first_role = first_rows[0]->search_role_list_pos;
    const size_t original_second_role = first_rows[1]->search_role_list_pos;
    const size_t original_other_role = first_rows[2]->search_role_list_pos;
    if (!original_first_role || !original_second_role || !original_other_role)
        throw std::runtime_error("Native initial artist rows have invalid search roles.");

    Artist_ptr added_exact = std::make_shared<Artist>("106");
    added_exact->name = "Late exact artist";
    Release_ptr late_exact_release = std::make_shared<Release>("32559");
    late_exact_release->title = "Joga (late exact)";
    late_exact_release->loaded_preview = true;
    added_exact->releases.append_single(late_exact_release);
    added_exact->search_order_master.append_single(false);
    pfc::array_t<Artist_ptr> late_exact;
    late_exact.append_single(added_exact);
    on_search_artist_done(late_exact, exact, true);
    auto appended_rows = m_alist.Get_Artists();
    if (appended_rows.get_count() != 4 ||
        !appended_rows[0]->id.equals("101") ||
        !appended_rows[1]->id.equals("102") ||
        !appended_rows[2]->id.equals("106") ||
        !appended_rows[3]->id.equals("105") ||
        appended_rows[0]->search_role_list_pos != original_first_role ||
        appended_rows[1]->search_role_list_pos != original_second_role ||
        appended_rows[3]->search_role_list_pos != original_other_role ||
        !appended_rows[2]->search_role_list_pos)
        throw std::runtime_error("Native append lost a new exact artist or changed an existing role.");
    if (m_dctree.Get_Size() != 4)
        throw std::runtime_error("Native late exact search results were not automatically added to the release tree.");

    Artist_ptr added_other = std::make_shared<Artist>("107");
    added_other->name = "Late alternative";
    Release_ptr late_other_release = std::make_shared<Release>("78731");
    late_other_release->title = "Late alternative release";
    late_other_release->loaded_preview = true;
    added_other->releases.append_single(late_other_release);
    added_other->search_order_master.append_single(false);
    pfc::array_t<Artist_ptr> late_other;
    late_other.append_single(added_other);
    on_search_artist_done(exact, late_other, true);
    on_search_artist_done(exact, pfc::array_t<Artist_ptr>(), true);
    appended_rows = m_alist.Get_Artists();
    if (appended_rows.get_count() != 5 ||
        !appended_rows[0]->id.equals("101") ||
        !appended_rows[1]->id.equals("102") ||
        !appended_rows[2]->id.equals("106") ||
        !appended_rows[3]->id.equals("105") ||
        !appended_rows[4]->id.equals("107") ||
        appended_rows[3]->search_role_list_pos != original_other_role ||
        !appended_rows[4]->search_role_list_pos)
        throw std::runtime_error("Native repeated append duplicated alternatives or lost artist roles.");
    if (m_dctree.Get_Size() != 5)
        throw std::runtime_error("Native late alternative results were not automatically added to the release tree.");

    // Same IDs may be returned by two phases, and failed async lookups may
    // contribute nulls. Neither may create a new visible row or change roles.
    pfc::array_t<Artist_ptr> duplicate_exact, duplicate_other, null_exact;
    duplicate_exact.append_single(added_exact);
    duplicate_other.append_single(other_artist);
    null_exact.append_single(Artist_ptr());
    on_search_artist_done(duplicate_exact, duplicate_other, true);
    on_search_artist_done(null_exact, exact, true);
    appended_rows = m_alist.Get_Artists();
    if (appended_rows.get_count() != 5 || m_dctree.Get_Size() != 5 ||
        appended_rows[0]->search_role_list_pos != original_first_role ||
        appended_rows[3]->search_role_list_pos != original_other_role)
        throw std::runtime_error("Native duplicate/null search updates created rows or changed roles.");

    // Exact-only is a separate visible projection: newly appended artist
    // objects previously retained their default role zero, and later row
    // selection could be confused with another search-result generation.
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_CHECKED);
    on_search_artist_done(two_artists, exact, false);
    auto exact_rows = m_alist.Get_Artists();
    if (exact_rows.get_count() != 2 ||
        !exact_rows[0]->id.equals("101") || !exact_rows[1]->id.equals("102") ||
        !exact_rows[0]->search_role_list_pos || !exact_rows[1]->search_role_list_pos)
        throw std::runtime_error("Native exact-only artist list initial projection failed.");
    // An append containing alternatives but no *new* exact matches must
    // not disable an exact-only filter while earlier exact matches exist.
    on_search_artist_done(exact, late_other, true);
    exact_rows = m_alist.Get_Artists();
    if (exact_rows.get_count() != 2 ||
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_CHECKED)
        throw std::runtime_error("Native late alternatives disabled an existing exact-only filter.");
    const size_t exact_role_one = exact_rows[0]->search_role_list_pos;
    const size_t exact_role_two = exact_rows[1]->search_role_list_pos;
    Artist_ptr exact_late_artist = std::make_shared<Artist>("108");
    exact_late_artist->name = "Late exact-only artist";
    pfc::array_t<Artist_ptr> exact_late;
    exact_late.append_single(exact_late_artist);
    on_search_artist_done(exact_late, exact, true);
    on_search_artist_done(exact, pfc::array_t<Artist_ptr>(), true);
    exact_rows = m_alist.Get_Artists();
    if (exact_rows.get_count() != 3 ||
        !exact_rows[0]->id.equals("101") ||
        !exact_rows[1]->id.equals("102") ||
        !exact_rows[2]->id.equals("108") ||
        exact_rows[0]->search_role_list_pos != exact_role_one ||
        exact_rows[1]->search_role_list_pos != exact_role_two ||
        !exact_rows[2]->search_role_list_pos ||
        exact_rows[2]->search_role_list_pos == exact_role_one ||
        exact_rows[2]->search_role_list_pos == exact_role_two)
        throw std::runtime_error("Native exact-only append lost or duplicated artist selection roles.");
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_UNCHECKED);

    // Same ID 0 preview sentinel, a new query result: must replace stale tree.
    Artist_ptr refreshed = std::make_shared<Artist>("103");
    Release_ptr new_release = std::make_shared<Release>("32559");
    new_release->title = "Joga";
    new_release->loaded_preview = true;
    refreshed->releases.append_single(new_release);
    refreshed->search_order_master.append_single(false);
    pfc::array_t<Artist_ptr> changed_artists;
    changed_artists.append_single(refreshed);
    changed_artists.append_single(std::make_shared<Artist>("104"));
    on_search_artist_done(changed_artists, exact, false);
    if (m_dctree.Get_Size() != 1)
        throw std::runtime_error("Repeated multi-artist search retained an obsolete preview tree.");

    on_search_artist_done(exact, alternatives, false);
    if (m_dctree.Get_Size() != 5)
        throw std::runtime_error("Returning to a single search bucket did not refresh results.");

    // A failed async exact lookup may return a null Artist_ptr. It must
    // never suppress real alternatives or masquerade as a valid exact hit.
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_CHECKED);
    on_search_artist_done(null_exact, alternatives, false);
    if (m_alist.Get_Artists().get_count() != 1 ||
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_UNCHECKED ||
        m_dctree.Get_Size() != 5)
        throw std::runtime_error("Native null-only exact result incorrectly hid valid alternatives.");
    on_search_artist_done(null_exact, exact, false);
    if (m_alist.Get_Artists().get_count() != 0 || m_dctree.Get_Size() != 0)
        throw std::runtime_error("Native null-only search retained stale visible results.");

    // An allocated-but-empty ID is as unusable as a null artist pointer.
    // Exact-only must fall back to valid alternatives; late empty-ID
    // notifications must neither add rows nor replace a correct preview.
    pfc::array_t<Artist_ptr> empty_id_exact;
    empty_id_exact.append_single(std::make_shared<Artist>(""));
    CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_CHECKED);
    on_search_artist_done(empty_id_exact, alternatives, false);
    if (m_alist.Get_Artists().get_count() != 1 ||
        !m_alist.Get_Artists()[0]->id.equals("0") ||
        IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_UNCHECKED ||
        m_dctree.Get_Size() != 5)
        throw std::runtime_error("Native empty-ID exact artist hid valid alternatives.");
    on_search_artist_done(empty_id_exact, empty_id_exact, true);
    if (m_alist.Get_Artists().get_count() != 1 || m_dctree.Get_Size() != 5)
        throw std::runtime_error("Native empty-ID append polluted rows or preview.");
    // A late modeless completion targeting the SAME HWND must not replace
    // a newer search's rows or release tree. The accepted ticket must still
    // use the real presentation path, not a synthetic state-only assertion.
    // Exercise the real status formatter, including an empty limited search
    // and a limited search with already usable candidates.
    const std::pair<size_t, size_t> empty_stats{0, 0};
    const discogger_search::optional_search_limit limited_result{1001};
    const auto empty_limit = search_query_run_message({}, SearchMode::AT, empty_stats, true, limited_result);
    const auto partial_limit = search_query_run_message({}, SearchMode::AT, empty_stats, false, limited_result);
    const auto genuinely_empty = search_query_run_message({}, SearchMode::AT, empty_stats, true);
    if (empty_limit.find_first("Search incomplete:") != 0 ||
        empty_limit.find_first("1001") == ~0 ||
        empty_limit.find_first("no entries found.") != ~0 ||
        partial_limit.find_first("Showing available results") == ~0 ||
        genuinely_empty.find_first("no entries found.") != 0)
        throw std::runtime_error("Native optional search limit status lost completeness information.");
    const discogger_search::optional_search_limit denied{0, true, 403};
    const discogger_search::optional_search_limit capped_rate{1001, true, 429};
    const discogger_search::optional_search_limit failed_preview{0, true, 0};
    const auto denied_status = search_query_run_message({}, SearchMode::AT, empty_stats, false, denied);
    const auto capped_rate_status = search_query_run_message({}, SearchMode::AT, empty_stats, false, capped_rate);
    const auto failed_preview_status = search_query_run_message({}, SearchMode::AT, empty_stats, true, failed_preview);
    if (denied_status.find_first("HTTP 403") == ~0 ||
        denied_status.find_first("Showing available results") == ~0 ||
        capped_rate_status.find_first("1001") == ~0 ||
        capped_rate_status.find_first("HTTP 429") == ~0 ||
        failed_preview_status.find_first("Search incomplete:") != 0 ||
        failed_preview_status.find_first("no entries found.") != ~0)
        throw std::runtime_error("Native optional discovery failure status lost partial-result evidence.");
    log_msg("DISCOGGER_NATIVE_REVIEW_II_PARTIAL_STATUS=PASS");
    const auto obsolete = m_search_request_epoch.begin();
    const auto latest = m_search_request_epoch.begin();
    std::pair<size_t, size_t> cap{0, 0};
    if (on_search_artist_done_if_current(obsolete, changed_artists, exact, false, cap, denied) ||
        m_alist.Get_Artists().get_count() != 1 ||
        !m_alist.Get_Artists()[0]->id.equals("0") ||
        m_dctree.Get_Size() != 5)
        throw std::runtime_error("Native stale search completion overwrote newer GUI results.");
    if (!on_search_artist_done_if_current(latest, changed_artists, exact, false, cap, capped_rate) ||
        m_dctree.Get_Size() != 1)
        throw std::runtime_error("Native current search completion was incorrectly discarded.");
    // Exercise the real status control without consuming Discogs quota.
    if (!::IsWindow(m_static_search_msg) ||
        pfc::string8(uGetWindowText(m_static_search_msg)).find_first("HTTP 429") == ~0)
        throw std::runtime_error("Rate-limit status missing from the native dialog.");
    HWND probe_tip = ::CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX,
        0, 0, 0, 0, m_hWnd, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    if (!probe_tip) throw std::runtime_error("Tooltip creation failed.");
    bool scaled = true;
    for (UINT dpi : {96u, 144u, 192u, 96u}) {
        discogger_help::size_help(m_hWnd, probe_tip, dpi);
        scaled = scaled && ::SendMessageW(probe_tip, TTM_GETMAXTIPWIDTH, 0, 0) == ::MulDiv(420,dpi,96);
    }
    ::DestroyWindow(probe_tip);
    if (!scaled) throw std::runtime_error("Tooltip width did not follow the requested DPI.");
    log_msg("DISCOGGER_NATIVE_RATE_AND_SCALE=PASS");
    on_search_artist_done(exact, alternatives, false);
    if (m_dctree.Get_Size() != 5)
        throw std::runtime_error("Native search epoch QA failed to restore preview.");
    // Real HWND + independent search/filter generations: a delayed filter
    // or master expansion must not repaint a newer search with the same text.
    const auto old_filter = m_filter_request_epoch.current();
    const auto new_filter = m_filter_request_epoch.begin();
    if (is_current_filter_request(old_filter) || !is_current_filter_request(new_filter) ||
        !::IsWindow(m_hWnd) || !::IsWindow(m_edit_filter))
        throw std::runtime_error("Native filter generation failed on live foobar controls.");
    const auto old_master_search = m_search_request_epoch.current();
    const auto new_master_search = m_search_request_epoch.begin();
    if (is_current_search_request(old_master_search) || !is_current_search_request(new_master_search))
        throw std::runtime_error("Native master expansion generation was not superseded.");
    // A master expansion bound to the original filter must not update the
    // same live HWND after the user edits the filter without changing artist.
    const auto pending_master_search = m_search_request_epoch.current();
    const auto pending_master_filter = m_filter_request_epoch.current();
    if (!is_current_search_request(pending_master_search) ||
        !is_current_filter_request(pending_master_filter))
        throw std::runtime_error("Native master request was not initially current.");
    const auto changed_master_filter = m_filter_request_epoch.begin();
    if (!is_current_search_request(pending_master_search) ||
        is_current_filter_request(pending_master_filter) ||
        !is_current_filter_request(changed_master_filter))
        throw std::runtime_error("Native master filter supersession failed.");
    // Native original-host test: a partial advanced-search master must be
    // completed on a staged object and published only to the exact live row.
    on_search_artist_done(two_artists, exact, false);
    if (m_dctree.Get_Size() != 3 || !m_dctree.runner_qa_staged_master_publication())
        throw std::runtime_error("Native staged master publish/stale denial failed.");
    for (int pass = 0; pass < 30; ++pass) {
        const auto start = discogger_timing::clock_type::now();
        on_search_artist_done(exact, alternatives, false);
        discogger_timing::publish.record(start);
        if (m_dctree.Get_Size() != 5 || !TreeView_GetCount(m_release_tree))
            throw std::runtime_error("Native staged master QA did not restore the search tree.");
    }
    // Real active release edit must supersede a pending autofill even when
    // its final text equals the original text (A -> B -> A).
    if (!::IsWindow(m_edit_release))
        throw std::runtime_error("Native release edit unavailable.");
    const pfc::string8 saved_release_edit = uGetWindowText(m_edit_release);
    uSetWindowText(m_edit_release, "410090");
    const auto release_ticket = current_release_edit_request();
    uSetWindowText(m_edit_release, "410091");
    const auto changed_release_ticket = current_release_edit_request();
    uSetWindowText(m_edit_release, "410090");
    if (release_ticket == changed_release_ticket ||
        changed_release_ticket == current_release_edit_request() ||
        !pfc::string8(uGetWindowText(m_edit_release)).equals("410090"))
        throw std::runtime_error("Native release edit epoch did not supersede pending autofill.");
    uSetWindowText(m_edit_release, saved_release_edit.get_ptr());
    log_msg("DISCOGGER_NATIVE_MASTER_STAGED_PUBLICATION_QA=PASS");
    if (!m_dctree.runner_qa_preview_child_filter())
        throw std::runtime_error("Native preview child filtering/master namespace collision failed.");
    log_msg("DISCOGGER_NATIVE_PREVIEW_CHILD_FILTER_QA=PASS");
    if (!m_dctree.runner_qa_autofill_identity())
        throw std::runtime_error("Native autofill accepted stale or malformed provider identity.");
    log_msg("DISCOGGER_NATIVE_AUTOFILL_IDENTITY_QA=PASS cases=12");
    if (!m_dctree.runner_qa_tracker_identity())
        throw std::runtime_error("Native tagged master/release tracker identity failed.");
    log_msg("DISCOGGER_NATIVE_TRACKER_IDENTITY_QA=PASS");
    if (!m_dctree.runner_qa_coordinate_identity())
        throw std::runtime_error("Native tree coordinate aliased another row identity.");
    log_msg("DISCOGGER_NATIVE_TREE_COORDINATE_QA=PASS cases=10");

    // Native Jansson/Discogs parser: the matching partial version is at
    // index 0 while the provider's page index is 1. Indexing the partial
    // array by the page index was an out-of-bounds read.
    MasterRelease partial_master("410077");
    Release_ptr partial_match = std::make_shared<Release>("410087");
    partial_master.sub_releases.append_single(partial_match);
    json_error_t versions_error{};
    json_t* versions_json = json_loads(
        "{\"versions\":[{\"id\":\"410088\",\"title\":\"Other version\"},"
        "{\"id\":\"410087\",\"title\":\"Matched synthetic version\"}]}",
        0, &versions_error);
    if (!versions_json)
        throw std::runtime_error("Native synthetic master versions JSON failed to parse.");
    try {
        Discogs::parseMasterVersions(versions_json, &partial_master, SearchMode::AT);
    } catch (...) {
        json_decref(versions_json);
        throw;
    }
    json_decref(versions_json);
    const Release_ptr parsed_match = discogs_interface->get_release(encode_mr(0, 410087));
    if (partial_master.sub_releases.get_count() != 1 ||
        partial_master.sub_releases[0] != partial_match ||
        !parsed_match || !parsed_match->loaded_preview ||
        !parsed_match->title.equals("Matched synthetic version"))
        throw std::runtime_error("Native partial-master version index/review isolation failed.");
    log_msg("DISCOGGER_NATIVE_PARTIAL_MASTER_INDEX_QA=PASS");
    log_msg("DISCOGGER_NATIVE_MASTER_FILTER_SUPERSESSION_QA=PASS");
    log_msg("DISCOGGER_NATIVE_FILTER_MASTER_EPOCH_QA=PASS");
    log_msg("DISCOGGER_NATIVE_STALE_SEARCH_QA=PASS");
    m_query_mode = previous_mode;
    return {1, initial_tree};
}
#endif

void CFindReleaseDialog::ShowArtistSearchResults(Artist_ptr artist) {
	cupdRelSrc cupdsrc(updRelSrc::ArtistSearchAT);
	m_dctree.on_get_artist_done(cupdsrc, artist);
}

bool CFindReleaseDialog::add_history(oplog_type optype, std::string cmd, pfc::string8 ff, pfc::string8 fs, pfc::string8 sf, pfc::string8 ss) {

	size_t inc_id = pfc_infinite;

	if (optype == oplog_type::artist) {

		// artist

		if (sf.equals("194")) {
			//..
			return false;
			//..
		}

		rppair row = std::pair(std::pair("", ""), std::pair(sf, ss));

		if (m_oplogger.add_history_row(optype, row)) {
			sqldb db;
			inc_id = db.insert_history(optype, cmd, row);
		}
	}
	else if (optype == oplog_type::query) {

		// search query

		rppair row = std::pair(std::pair("", ""), std::pair(sf, ss));

		if (m_oplogger.add_history_row(optype, row)) {
			sqldb db;
			inc_id = db.insert_history(optype, cmd, row);
		}
	}
	else if (optype == oplog_type::release) {

		// release

		rppair row = rppair(std::pair(ff, fs), std::pair(sf, ss));

		if (m_oplogger.add_history_row(optype, row)) {
			sqldb db;
			inc_id = db.insert_history(optype, cmd, row);
		}
	}
	else if (optype == oplog_type::filter) {

		// filter

		rppair row = rppair(std::pair(ff, fs), std::pair(sf, ss));

		if (m_oplogger.add_history_row(optype, row)) {
			sqldb db;
			inc_id = db.insert_history(optype, cmd, row);
		}
	}
	return inc_id;
}

bool CFindReleaseDialog::add_history(oplog_type optype, std::string cmd, rppair row) {
	return add_history(optype, cmd, row.first.first, row.first.second, row.second.first, row.second.second);
}

bool CFindReleaseDialog::SetConfigFlag(int ID, int flag, bool flagvalue) {

	FlgMng fv_stats;

	conf.GetFlagVar(ID, fv_stats);
	fv_stats.SetFlag(flag, flagvalue);

	return true;
}
