#include "stdafx.h"
#include "discogger_tooltips.h"
#include "discogger_win32_workspace.h"
#include "discogger_result_alignment.h"
#include <tuple>
#include <vector>

#include <GdiPlus.h>
#pragma comment(lib, "gdiplus.lib")

#include "libPPUI\clipboard.h"

#include "discogs_interface.h"
#include "utils_menu.h"
#include "string_encoded_array.h"
#include "tasks.h"
#include "tag_mappings_dialog.h"
#include "track_matching_dialog.h"
#include "configuration_dialog.h"
#include "preview_leading_tag_dialog.h"
#include "preview_dialog.h"

#define DISABLED_RGB	RGB(150, 150, 150)
#define CHANGE_NOT_APPROVED_RGB	RGB(150, 100, 100)
#define CHANGE_USR_APPROVED_RGB	RGB(50, 180, 50)

// {07B5BC84-9798-4AD5-B8D9-E36C10E98F41}
static const GUID guid_cfg_dialog_position_preview_dlg = { 0x7b5bc84, 0x9798, 0x4ad5, { 0xb8, 0xd9, 0xe3, 0x6c, 0x10, 0xe9, 0x8f, 0x41 } };
static cfgDialogPosition cfg_dialog_position_preview_dlg(guid_cfg_dialog_position_preview_dlg);

using namespace Gdiplus;

struct cfg_preview_column_type {
	int ndx = 0;
	int id = 0;
	int icol = 0;
	pfc::string8 name = "";
	pfc::string8 titleformat = "";
	float width = 0.0f;
	int celltype = 1;
	int custtype = 0;
	bool factory = false;
	bool is_default = false;
	bool enabled = true;
	bool defuser = false;
};

using cfg_preview_column_map = std::map<std::int32_t, cfg_preview_column_type>;

const int COL_DEF_NCOLS = 6;
const int COL_STAT_NCOLS = 4;
const int COL_STATS_FIRST_COL = 2;

cfg_preview_column_type column_configs[COL_DEF_NCOLS] = {
	//#, ndx, icol, name, tf, width, celltype, factory, default, enabled, defuser
	{1, 1, 0,"Tag Name", "",	20.0f, 0x0000, 0, true, true, false, false},
	{2, 2, 1,"Value(s)", "",	40.0f, 0x0000, 0, true, true, false, false},
	{3, 3, 2,"Write", "",		40.0f, 0x0000, 0, true, false, false, false},
	{4, 4, 3,"Update", "",		40.0f, 0x0000, 0, true, false, false, false},
	{5, 5, 4,"Skip W/U", "",	40.0f, 0x0000, 0, true,false, false, false},
	{6, 6, 5,"Equal", "",		40.0f, 0x0000, 0, true, false, false, false},
};

struct cfg_preview_listview_type {
	bool autoscale = false;
	cfg_preview_column_map colmap = {};
	uint32_t flags = 0;

	void init() {
		autoscale = false;
		colmap.clear();
		for (int it = 0; it < PFC_TABSIZE(column_configs); it++) {
			if (!column_configs[it].name.has_prefix("---")) {
				cfg_preview_column_type tmp_cfgcol{
					column_configs[it].id,
					column_configs[it].ndx,
					column_configs[it].icol,
					column_configs[it].name,
					column_configs[it].titleformat,
					column_configs[it].width,
					column_configs[it].celltype,
					column_configs[it].custtype,
					column_configs[it].factory,
					column_configs[it].is_default,
					column_configs[it].enabled,
					column_configs[it].defuser,
				};
				colmap.emplace((int32_t)colmap.size(), tmp_cfgcol);
			}
		}
	}
} cfg_listview;

void CPreviewTagsDialog::load_column_layout() {

	bool bshowstats = conf.edit_tags_dlg_show_tm_stats;
	int min_cols = COL_STATS_FIRST_COL + (bshowstats ? COL_STAT_NCOLS : 0);
	bool wrong_layout = !conf.preview_tags_dialog_col1_width;

	reset_default_columns(wrong_layout, bshowstats);
}

bool CPreviewTagsDialog::build_current_cfg() {

	bool bres = false;
	bool local_replace_ANV = IsDlgButtonChecked(IDC_CHK_REPLACE_ANV);
	if (CONF.replace_ANVs != conf.replace_ANVs &&
		conf.replace_ANVs != local_replace_ANV) {
		bres |= true;
	}

	//preview mode
	int current_preview_mode = (int)get_preview_mode();
	if (current_preview_mode != conf.preview_mode) {
		conf.preview_mode = current_preview_mode;
		bres |= true;
	}

	int colwidth1 = m_uilist.GetColumnWidthF(0);
	int colwidth2 = m_uilist.GetColumnWidthF(1);

	//columns
	if (colwidth1 != conf.preview_tags_dialog_col1_width || colwidth2 != conf.preview_tags_dialog_col2_width) {
		conf.preview_tags_dialog_col1_width = colwidth1;
		conf.preview_tags_dialog_col2_width = colwidth2;
		bres |= true;
	}

	//stats
	const bool bstats_checked = uButton_GetCheck(m_hWnd, IDC_CHK_PREV_DLG_SHOW_STATS);

	if (bstats_checked) {

		int colw = m_uilist.GetColumnWidthF(2);
		int colu = m_uilist.GetColumnWidthF(3);
		int cols = m_uilist.GetColumnWidthF(4);
		int cole = m_uilist.GetColumnWidthF(5);

		if (conf.preview_tags_dialog_w_width != colw ||
			conf.preview_tags_dialog_u_width != colu ||
			conf.preview_tags_dialog_s_width != cols ||
			conf.preview_tags_dialog_e_width != cole) {

			conf.preview_tags_dialog_w_width = colw;
			conf.preview_tags_dialog_u_width = colu;
			conf.preview_tags_dialog_s_width = cols;
			conf.preview_tags_dialog_e_width = cole;

			bres |= true;
		}
	}

	if (conf.edit_tags_dlg_show_tm_stats != bstats_checked) {
		conf.edit_tags_dlg_show_tm_stats = bstats_checked;
		bres |= true;
	}

	//skip artwork
	int hi, lo;
	hi = HIWORD(CONF.album_art_skip_default_cust);
	lo = LOWORD(CONF.album_art_skip_default_cust);

	const int skip_tristate = ::IsDlgButtonChecked(m_hWnd, IDC_CHK_SKIP_ARTWORK);

#pragma warning( push )
#pragma warning( disable : 26819 )
	switch (skip_tristate) {
	case (BST_CHECKED):
		hi |= ARTSAVE_SKIP_USER_FLAG;
		break;
	case (BST_INDETERMINATE):
		[[fallthrough]];
	case (BST_UNCHECKED):
		hi &= ~(ARTSAVE_SKIP_USER_FLAG);
		break;
	default:
		;
	}
#pragma warning( pop )

	conf.album_art_skip_default_cust = MAKELPARAM(lo, hi);

	if (CONF.album_art_skip_default_cust != conf.album_art_skip_default_cust) {

		bres |= true;
	}

	//bind tags panel
	size_t attach_flagged = (IsDlgButtonChecked(IDC_CHK_BIND_TAGS_DLG) == BST_CHECKED) ? FLG_TAGMAP_DLG_ATTACHED : 0;
	size_t open_flagged = g_discogs->tag_mappings_dialog ? FLG_TAGMAP_DLG_OPENED : 0;

	conf.edit_tags_dlg_flags &= ~(FLG_TAGMAP_DLG_ATTACHED | FLG_TAGMAP_DLG_OPENED);
	conf.edit_tags_dlg_flags |= (attach_flagged | open_flagged);

	bres |= (CONF.edit_tags_dlg_flags != conf.edit_tags_dlg_flags);

	return bres;
}
inline bool get_diff_release_name(TagWriter_ptr tag_writer, pfc::string8& rel_desc, pfc::string8& diff_rel_id) {

	bool bdiffid = false;
	file_info_impl finfo;
	metadb_handle_ptr item = tag_writer->m_finfo_manager->items[0];
	item->get_info(finfo);

	pfc::string8 local_release_id;

	const char* ch_local_rel = finfo.meta_get("DISCOGS_RELEASE_ID", 0);
	if (ch_local_rel) {
		local_release_id = ch_local_rel;
	}

	auto tw_release = tag_writer->GetRelease();

	bdiffid = (local_release_id.get_length() && tw_release && !STR_EQUAL(tag_writer->GetRelease()->id, local_release_id));

	pfc::string8 compact_release;
	pfc::string8 tag_writer_rel_id;
	playable_location_impl location;
	file_info_impl info;

	if (tw_release) {
		titleformat_hook_impl_multiformat hook;
		hook.set_release(&tw_release);
		CONF.search_master_sub_format_string->run_hook(location, &info, &hook, compact_release, nullptr);
		tag_writer_rel_id = tw_release->id;
	}

	if (bdiffid) diff_rel_id = "";
    else diff_rel_id = tag_writer_rel_id;
	rel_desc = bdiffid ? "!! " : "";
	rel_desc << ltrim(compact_release);

	return bdiffid;

}

CPreviewTagsDialog::~CPreviewTagsDialog() {
    m_preview_owner.close();

    if (g_discogs && g_discogs->preview_tags_dialog == this)
	    awt_update_mod_flag(/*fromFlag*/false);

	if (::IsWindow(m_uilist.m_hWnd)) {
		m_uilist.SetSelection(bit_array_true(), bit_array_false());

		if (m_uilist.TableEdit_IsActive()) {
			m_uilist.TableEdit_Abort(g_discogs && g_discogs->preview_tags_dialog == this);
		}
		ListView_SetItemCount(m_uilist.m_hWnd, 0);
	}

    if (g_discogs && g_discogs->preview_tags_dialog == this) {
        auto* dlg = g_discogs->preview_modal_tag_dialog;
        if (dlg && ::IsWindow(dlg->m_hWnd) && dlg->IsForWriter(m_tag_writer))
            dlg->destroy();
    }
	DeleteObject(m_preview_bitmap);
    // Detail destruction may pump messages and create a replacement.
    if (g_discogs && g_discogs->preview_tags_dialog == this)
        g_discogs->preview_tags_dialog = nullptr;
}

LRESULT CPreviewTagsDialog::OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    discogger_help::install(m_hWnd, IDD_DIALOG_PREVIEW_TAGS);

	showtitle();
	SetIcon(g_discogs->icon);

	conf = CConf(CONF);

	cfg_listview.init();

	cfg_listview.colmap.at(0).width = static_cast<float>(conf.preview_tags_dialog_col1_width);
	cfg_listview.colmap.at(1).width = static_cast<float>(conf.preview_tags_dialog_col2_width);

	cfg_listview.colmap.at(2).width = static_cast<float>(conf.preview_tags_dialog_w_width);
	cfg_listview.colmap.at(3).width = static_cast<float>(conf.preview_tags_dialog_u_width);
	cfg_listview.colmap.at(4).width = static_cast<float>(conf.preview_tags_dialog_s_width);
	cfg_listview.colmap.at(5).width = static_cast<float>(conf.preview_tags_dialog_e_width);

	if (conf.edit_tags_dlg_show_tm_stats) {
		cfg_listview.colmap.at(2).enabled =
			cfg_listview.colmap.at(3).enabled =
			cfg_listview.colmap.at(4).enabled =
			cfg_listview.colmap.at(5).enabled = true;
	}
	if (!cfg_listview.colmap.at(2).width) {
			auto dpiX = QueryScreenDPIEx(m_hWnd).cx;
			auto sbwitch = GetSystemMetrics(SM_CXVSCROLL);
			int fw = MulDiv(sbwitch, dpiX, USER_DEFAULT_SCREEN_DPI);

			cfg_listview.colmap.at(2).width =
				cfg_listview.colmap.at(3).width =
				cfg_listview.colmap.at(4).width =
				cfg_listview.colmap.at(5).width = 2 * fw;
			if (conf.edit_tags_dlg_show_tm_stats) {
				cfg_listview.colmap.at(1).width -= (2 * fw * 4);
			}
	}

	m_results_list = GetDlgItem(IDC_PREVIEW_LIST);

	m_uilist.CreateInDialog(m_hWnd, IDC_PREVIEW_LIST, m_results_list);
	m_results_list = m_uilist.m_hWnd;

	m_uilist.InitializeHeaderCtrl(HDS_FULLDRAG);
	m_uilist.SetRowStyle(conf.list_style);

	HWND hwndHeader = ListView_GetHeader(m_results_list);
	hwndHeader = ListView_GetHeader(m_results_list);

	::ShowWindow(uGetDlgItem(IDC_BTN_TAG_MAPPINGS), true);
	::ShowWindow(uGetDlgItem(IDC_BTN_BACK), true);
	::ShowWindow(uGetDlgItem(IDC_BTN_SKIP), false);
	::ShowWindow(uGetDlgItem(IDCANCEL), true);

	CustomFont(m_hWnd, HIWORD(conf.custom_font));

	// dlg resize and dimensions

	DlgResize_Init(mygripp.enabled, true);
	cfg_dialog_position_preview_dlg.AddWindow(m_hWnd);

	load_column_layout();
	set_preview_mode((PreView)conf.preview_mode);

	init_other_controls_and_results();

	init_scroolbars(m_uilist);

	//add rec icon to write tags button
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

	HWND hwndSmallPreview = GetDlgItem(IDC_ALBUM_ART);

	LPARAM stl = ::uGetWindowLong(hwndSmallPreview, GWL_STYLE);
	stl |= SS_GRAYFRAME;
	::uSetWindowLong(hwndSmallPreview, GWL_STYLE, stl);

	pfc::string8 rel_desc, rel_diff_id;
	get_diff_release_name(m_tag_writer, rel_desc, rel_diff_id);
	uSetDlgItemText(m_hWnd, IDC_STATIC_MATCH_TRACKING_REL_NAME, rel_desc);

	if (conf.edit_tags_dlg_show_tm_stats) {

		uButton_SetCheck(m_hWnd, IDC_CHK_PREV_DLG_SHOW_STATS, true);
	}

    const auto workspace_owner = preview_owner_ticket();
    const auto workspace_window = m_hWnd;
    const auto workspace_writer = m_tag_writer;
    const auto workspace_origin = m_matching_origin;
    const auto workspace_live = [&] {
        return !workspace_owner.expired() && g_discogs &&
            g_discogs->preview_tags_dialog == this && ::IsWindow(workspace_window) &&
            m_hWnd == workspace_window && m_tag_writer == workspace_writer;
    };
    const auto workspace_current = [&] {
        return workspace_live() && !workspace_origin.ticket.expired() && workspace_origin.dialog &&
            g_discogs->track_matching_dialog == workspace_origin.dialog &&
            ::IsWindow(workspace_origin.window) && workspace_origin.dialog->m_hWnd == workspace_origin.window &&
            workspace_origin.dialog->IsForWriter(workspace_writer);
    };
    // Place before a pinned tag-mapping panel derives its location.
    if (workspace_current())
        discogger_ui::align_workspace_page(workspace_origin.window, workspace_window, workspace_current);
    if (!workspace_live()) return FALSE;

	if (conf.edit_tags_dlg_flags & FLG_TAGMAP_DLG_ATTACHED) {
		uButton_SetCheck(m_hWnd, IDC_CHK_BIND_TAGS_DLG, true);

		if (conf.edit_tags_dlg_flags & FLG_TAGMAP_DLG_OPENED) {
			BOOL bdummy = false;
			OnButtonEditTagMappings(0, 0, NULL, bdummy);
		}
	}

	bool buser_skip_artwork = (HIWORD(conf.album_art_skip_default_cust) & ARTSAVE_SKIP_USER_FLAG) != 0;
	bool save_artwork = conf.save_album_art || conf.save_artist_art || conf.embed_album_art || conf.embed_artist_art;

	if (!save_artwork) {
		m_tristate.Init(buser_skip_artwork ? BST_CHECKED : BST_UNCHECKED, FALSE);
	}
	else
	{
		//skip start
		bool managed_artwork = !(CONF_MULTI_ARTWORK == multi_uartwork(CONF, m_tag_writer->GetRelease()));
		LPARAM lpskip = conf.album_art_skip_default_cust;

		bool user_skip_artwork = HIWORD(lpskip) & ARTSAVE_SKIP_USER_FLAG;
		bool ind_skip_artwork = HIWORD(lpskip) & BST_INDETERMINATE;

		if (user_skip_artwork) {

			::CheckDlgButton(m_hWnd, IDC_CHK_SKIP_ARTWORK, BST_CHECKED);
		}
		else {

			if (ind_skip_artwork) {
				::CheckDlgButton(m_hWnd, IDC_CHK_SKIP_ARTWORK, BST_INDETERMINATE);;
			}
			else {
				::CheckDlgButton(m_hWnd, IDC_CHK_SKIP_ARTWORK, BST_UNCHECKED);;
			}
		}

		m_tristate.SetBistate();
	}

	bool write_button_enabled = check_write_tags_status();
	::EnableWindow(GetDlgItem(IDC_BTN_WRITE_TAGS), write_button_enabled);

	HWND hwndDefaultControl;
	if (write_button_enabled)
		hwndDefaultControl = GetDlgItem(IDC_BTN_WRITE_TAGS);
	else
		hwndDefaultControl = GetDlgItem(IDCANCEL);

	SendMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)hwndDefaultControl, TRUE);

	//darkmode
	m_dark.AddDialog(m_hWnd);
	m_dark.AddControls(m_hWnd);

	show();
	return FALSE;
}

LRESULT CPreviewTagsDialog::OnContextMenu(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled) {

	HWND hwndCtrl = (HWND)wParam;
	size_t iItem = m_uilist.GetFirstSelected();

	m_uilist.GetContextMenuPoint(lParam);

	context_menu_show(hwndCtrl, iItem, lParam);
	return FALSE;
}

bool CPreviewTagsDialog::context_menu_show(HWND wnd, size_t isel, LPARAM lParamPos) {

    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const HWND owner_window = m_hWnd;
    const auto current = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->preview_tags_dialog == this &&
            m_hWnd == owner_window && ::IsWindow(owner_window) && m_tag_writer == writer;
    };
    if (!current() || !writer || !writer->GetRelease()) return false;
    const auto release = writer->GetRelease();
    const bool ready = !g_discogs->locked_tag_generation && writer->ResultsReady();
    const auto mode = get_preview_mode();
    const auto item_count = m_uilist.GetItemCount();
    // TrackPopupMenu pumps messages. The index/selection is only meaningful
    // in the exact result generation observed when the menu opened.
    struct reviewed_row {
        tag_result_ptr source, draft;
        std::vector<size_t> approvals;
    };
    const auto flags = [](const tag_result& r) {
        std::vector<size_t> out{r.changed, r.result_approved, r.r_approved.get_count(),
            r.r_usr_approved.size(), r.r_usr_modded.size()};
        for (size_t i = 0; i < r.r_approved.get_count(); ++i) out.push_back(r.r_approved[i]);
        for (size_t i = 0; i < r.r_usr_approved.size(); ++i) out.push_back(r.r_usr_approved.get(i));
        for (size_t i = 0; i < r.r_usr_modded.size(); ++i) out.push_back(r.r_usr_modded.get(i));
        return out;
    };
    std::vector<reviewed_row> rows;
    if (ready) {
        for (size_t i = 0; i < writer->tag_results.get_count(); ++i) {
            const auto row = writer->tag_results[i];
            rows.push_back({row, make_tag_value_draft(row), row ? flags(*row) : std::vector<size_t>{}});
        }
    }

	bool bvk_apps = lParamPos == -1;
	bit_array_bittable selmask = m_uilist.GetSelectionMask();
    const auto original_selection = selmask;
	isel = m_uilist.GetSingleSel();
	bool bsingle_selection = isel != ~0;
	size_t csel = m_uilist.GetSelectedCount();

	POINT point;

	if (bvk_apps) {
		CRect rect;
		CWindow(wnd).GetWindowRect(&rect);
		point = rect.CenterPoint();
	}
	else {
		point.x = GET_X_LPARAM(lParamPos);
		point.y = GET_Y_LPARAM(lParamPos);
	}

	auto tw_release = m_tag_writer->GetRelease();
	pfc::string8 discogs_release_id(tw_release->id);
	pfc::string8 master_release_id(tw_release->master_id);
	pfc::string8 artist_id;
    if (tw_release->artists.get_count() && tw_release->artists[0] &&
        tw_release->artists[0]->full_artist)
        artist_id = tw_release->artists[0]->full_artist->id;

	bool hasRelease = discogs_release_id.get_length();
	bool hasMasterRelease = master_release_id.get_length();
	bool hasArtist = artist_id.get_length();
	std::vector<std::pair<std::string, std::string>>vartists;
	bool bmultiartist = hasArtist &&
        discogs_interface->artists_vid(tw_release, vartists);
	//..

	try {

		HMENU menu = CreatePopupMenu();
		HMENU _childmenuAlign = CreatePopupMenu();

		bool b_result_list = wnd == uGetDlgItem(IDC_PREVIEW_LIST);
		// add menu options

		uAppendMenu(menu, MF_STRING | (!is_enabled() ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_BACK, "&Back");
		uAppendMenu(menu, MF_SEPARATOR, 0, 0);

		if (b_result_list) {
			if (bsingle_selection) {

				bool binplace = ready && is_result_editable(isel);
				uAppendMenu(menu, MF_STRING | (ready &&
                    ::IsWindowEnabled(m_uilist.m_hWnd) ? 0 : MF_DISABLED | MF_GRAYED),
                    ID_PREVIEW_CMD_EDIT_RESULT_TAG, "&Review / edit by track");
				uAppendMenu(menu, MF_STRING | (binplace && is_enabled() ? 0 : MF_DISABLED | MF_GRAYED), ID_PREVIEW_CMD_EDIT_RESULT_TAGINP, "E&dit (in-place)");
				uAppendMenu(menu, MF_STRING | (ready ? 0 : MF_DISABLED | MF_GRAYED), ID_PREVIEW_CMD_COPY, "&Copy");

				uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			}
		}

		bool bskip = IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK);
		bool bshowstats = IsDlgButtonChecked(IDC_CHK_PREV_DLG_SHOW_STATS);

		bool bnormal = IsDlgButtonChecked(IDC_VIEW_NORMAL);
		bool bdiff = IsDlgButtonChecked(IDC_VIEW_DIFFERENCE);
		bool bori = IsDlgButtonChecked(IDC_VIEW_ORIGINAL);

		uAppendMenu(menu, MF_STRING | (bskip? MF_CHECKED : 0), ID_PREVIEW_CMD_SKIP_ARTWORK, "&skip artwork");
		uAppendMenu(menu, MF_STRING | (bshowstats ? MF_CHECKED : 0), ID_PREVIEW_CMD_SHOW_STATS, "s&how stats");

		uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		uAppendMenu(menu, MF_STRING | (bnormal ? MF_CHECKED : 0), ID_PREVIEW_CMD_RESULTS_VIEW, "&Results view");
		uAppendMenu(menu, MF_STRING | (bdiff ? MF_CHECKED : 0), ID_PREVIEW_CMD_DIFF_VIEW, "Di&fference view");
		uAppendMenu(menu, MF_STRING | (bori ? MF_CHECKED : 0), ID_PREVIEW_CMD_ORI_VIEW, "&Original view");
		if (!b_result_list) {
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			uAppendMenu(menu, MF_STRING | (!hasRelease ? MF_DISABLED | MF_GRAYED : 0), ID_URL_RELEASE, "Web &release page");
			uAppendMenu(menu, MF_STRING | (!hasMasterRelease ? MF_DISABLED | MF_GRAYED : 0), ID_URL_MASTER_RELEASE, "Web mas&ter release page");
			uAppendMenu(menu, MF_STRING | (!hasArtist ? MF_DISABLED | MF_GRAYED | MF_GRAYED : 0), ID_URL_ARTIST, "Web &artist page");
			if (bmultiartist) {
				build_sub_menu(menu, ID_URL_ARTISTS, vartists, _T("Web release artist&s page"), 16);
			}
		}

		if (csel && ready) {

			PreView pv = get_preview_mode();

			auto citems = m_uilist.GetItemCount();
			size_t fpos = 0;
			while ((fpos = selmask.find_first(true, fpos, citems)) < citems) {

				if (pv == PreView::Diff || pv == PreView::Normal) {
					auto tmpdif = ((ILOD_preview*)this)->GetListRow(fpos, pv);
					selmask.set(fpos, (bool)tmpdif.get_length());
					if (!selmask.get(fpos)) {
						--csel;
					}
				}
				fpos++;
			}

			pfc::string8 str, str_force_wu;
			str << "Write se&lected tag" << (csel > 1 ? "s" : "");
			str_force_wu << "&Force Write && Update selected tag" << (csel > 1 ? "s" : "");

			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			const bool can_write = is_enabled() && ready;
            uAppendMenu(menu, MF_STRING | (csel && can_write ? 0 : MF_DISABLED | MF_GRAYED), ID_PREVIEW_CMD_WRITE_TAGS_MASK, str);
			uAppendMenu(menu, MF_STRING | (csel && can_write ? 0 : MF_DISABLED | MF_GRAYED), ID_PREVIEW_CMD_WRITE_TAGS_MASK_FORCE_WU, str_force_wu);
		}
		uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		uAppendMenu(menu, MF_STRING | (!(is_enabled() && ready) ? MF_DISABLED | MF_GRAYED : 0), ID_PREVIEW_CMD_WRITE_TAGS, "&Write all tags");

		int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, point.x, point.y, 0, wnd, 0);
		DestroyMenu(menu);

        if (!cmd || !current() || writer->GetRelease() != release ||
            !::IsWindow(wnd)) return false;
        // A mode change, busy/ready transition, reordering or same-size
        // replacement invalidates the displayed selection. Never apply
        // an old index/mask or copy a different row after reentry.
        if (ready != (!g_discogs->locked_tag_generation && writer->ResultsReady()) ||
            mode != get_preview_mode() || item_count != m_uilist.GetItemCount()) return false;
        const auto now_selection = m_uilist.GetSelectionMask();
        if (now_selection.size() != original_selection.size()) return false;
        for (size_t i = 0; i < original_selection.size(); ++i)
            if (now_selection.get(i) != original_selection.get(i)) return false;
        if (ready) {
            if (rows.size() != writer->tag_results.get_count()) return false;
            for (size_t i = 0; i < rows.size(); ++i) {
                const auto row = writer->tag_results[i];
                const auto& original = rows[i];
                if (row != original.source) return false;
                if (row && (!original.draft || row->tag_entry != original.draft->tag_entry ||
                    !tag_preview_values_equal(*row, *original.draft) || original.approvals != flags(*row))) return false;
            }
        }
        else if (cmd == ID_PREVIEW_CMD_EDIT_RESULT_TAG || cmd == ID_PREVIEW_CMD_EDIT_RESULT_TAGINP ||
            cmd == ID_PREVIEW_CMD_COPY || cmd == ID_PREVIEW_CMD_WRITE_TAGS ||
            cmd == ID_PREVIEW_CMD_WRITE_TAGS_MASK || cmd == ID_PREVIEW_CMD_WRITE_TAGS_MASK_FORCE_WU)
            return false;
		context_menu_switch(wnd, point, cmd, selmask, vartists);
	}
	catch (...) {}
	return false;
}

bool CPreviewTagsDialog::context_menu_switch(HWND wnd, POINT point, int cmd, bit_array_bittable selmask, std::vector<std::pair<std::string, std::string>>vartists) {

	UINT att_id = 0;
	pfc::string8 url;

	switch (cmd)
	{

#pragma warning( push )
#pragma warning( disable :26816 )

	// WRITE TAGS
	case ID_PREVIEW_CMD_WRITE_TAGS: {
        if (!g_discogs || !m_tag_writer || !m_tag_writer->ResultsReady() || !is_enabled() ||
            g_discogs->locked_tag_generation || discogger_write_safety::physical_write_gate().busy())
            return TRUE;
		m_tag_writer->ResetMask();

		//todo: param 1 to stick or crash
		BOOL bDummy;
		return OnButtonWriteTags(0, 1, NULL, bDummy);
		break;
	}

	// WRITE TAGS FORCE WRITE AND UPDATE
	case ID_PREVIEW_CMD_WRITE_TAGS_MASK_FORCE_WU:
	// WRITE SELECTED TAGS
	case ID_PREVIEW_CMD_WRITE_TAGS_MASK: {
        if (!g_discogs || !m_tag_writer || !m_tag_writer->ResultsReady() || !is_enabled() ||
            g_discogs->locked_tag_generation || discogger_write_safety::physical_write_gate().busy())
            return TRUE;
        // Use the visible result generation, not subsequently modified TAGS.
        // Only a valid explicit nonempty selection may replace the mask.
        const size_t count = m_tag_writer->tag_results.get_count();
        pfc::bit_array_bittable tag_mask(bit_array_false(), count);
        size_t fpos = 0, selected = 0;
        while ((fpos = selmask.find_first(true, fpos, selmask.size())) < selmask.size()) {
            if (fpos >= count) return TRUE;
            tag_mask.set(fpos, true);
            ++selected;
            ++fpos;
        }
        if (!selected) return TRUE;
        // Every selected-write intent explicitly chooses force or ordinary;
        // never inherit force from a cancelled prior selection.
        m_tag_writer->ResetMask();
        m_tag_writer->tag_results_mask_force_wu = cmd == ID_PREVIEW_CMD_WRITE_TAGS_MASK_FORCE_WU;
		m_vstats_mask = selmask;
		m_tag_writer->tag_results_mask = tag_mask;
		m_tag_writer->tag_results_mask_mode = get_preview_mode();

		BOOL bDummy;
		return OnButtonWriteTags(0, 1, NULL, bDummy);
		break;
	}
#pragma warning( pop )

	case ID_PREVIEW_CMD_BACK: {

		BOOL bDummy;
		return OnButtonBack(0, 0, NULL, bDummy);
	}
	case ID_PREVIEW_CMD_SKIP_ARTWORK: {

		bool prev = IsDlgButtonChecked(IDC_CHK_SKIP_ARTWORK);
		uButton_SetCheck(m_hWnd, IDC_CHK_SKIP_ARTWORK, !prev);
		::SendMessage(m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_CHK_SKIP_ARTWORK, BN_CLICKED), 0);
		return true;
	}
	case ID_PREVIEW_CMD_SHOW_STATS: {
		bool prev = IsDlgButtonChecked(IDC_CHK_PREV_DLG_SHOW_STATS);
		uButton_SetCheck(m_hWnd, IDC_CHK_PREV_DLG_SHOW_STATS, !prev);
		::SendMessage(m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_CHK_PREV_DLG_SHOW_STATS, BN_CLICKED), 0);
		return true;
	}
	case ID_PREVIEW_CMD_RESULTS_VIEW: {
		uButton_SetCheck(m_hWnd, IDC_VIEW_NORMAL, true);
		uButton_SetCheck(m_hWnd, IDC_VIEW_DIFFERENCE, false);
		uButton_SetCheck(m_hWnd, IDC_VIEW_ORIGINAL, false);
		uButton_SetCheck(m_hWnd, IDC_VIEW_DEBUG, false);

		::SendMessage(m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_VIEW_NORMAL, BN_CLICKED), 0);
		return true;
	}
	case ID_PREVIEW_CMD_DIFF_VIEW: {
		uButton_SetCheck(m_hWnd, IDC_VIEW_NORMAL, false);
		uButton_SetCheck(m_hWnd, IDC_VIEW_DIFFERENCE, true);
		uButton_SetCheck(m_hWnd, IDC_VIEW_ORIGINAL, false);
		uButton_SetCheck(m_hWnd, IDC_VIEW_DEBUG, false);

		::SendMessage(m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_VIEW_DIFFERENCE, BN_CLICKED), 0);
		return true;
	}
	case ID_PREVIEW_CMD_ORI_VIEW: {
		uButton_SetCheck(m_hWnd, IDC_VIEW_NORMAL, false);
		uButton_SetCheck(m_hWnd, IDC_VIEW_DIFFERENCE, false);
		uButton_SetCheck(m_hWnd, IDC_VIEW_ORIGINAL, true);
		uButton_SetCheck(m_hWnd, IDC_VIEW_DEBUG, false);

		::SendMessage(m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_VIEW_ORIGINAL, BN_CLICKED), 0);
		return true;
	}
	case ID_PREVIEW_CMD_EDIT_RESULT_TAGINP: {

		size_t isel = selmask.find_first(true, 0, selmask.size());
		if (isel < selmask.size()) {
			if (is_result_editable(isel)) {
				m_uilist.TableEdit_Start(isel, 1);
			}
		}
		break;
	}
	case ID_PREVIEW_CMD_EDIT_RESULT_TAG: {

		size_t isel = selmask.find_first(true, 0, selmask.size());
		//open result item dlg

        if (!g_discogs || g_discogs->preview_tags_dialog != this ||
            g_discogs->locked_tag_generation || !::IsWindowEnabled(m_uilist.m_hWnd)) return true;
		if (isel < selmask.size() && m_tag_writer && m_tag_writer->ResultsReady() &&
            isel < m_tag_writer->tag_results.get_count() && m_tag_writer->tag_results[isel] &&
            m_tag_writer->tag_results[isel]->tag_entry) {
			if (!g_discogs->preview_modal_tag_dialog) {
				fb2k::newDialog <CPreviewLeadingTagDialog>(core_api::get_main_window(), m_tag_writer, isel, get_preview_mode());
			}
			else {
                auto* detail = g_discogs->preview_modal_tag_dialog;
                if (!::IsWindow(detail->m_hWnd) || !detail->IsForWriter(m_tag_writer)) {
                    uMessageBox(m_hWnd, "Close the other tag detail before opening this result.",
                        "Discogger - Review changes", MB_OK | MB_ICONWARNING);
                    return true;
                }
                // ReloadItem itself posts focus after rendering. Avoid a
                // synchronous SetFocus before dereferencing the detail.
                detail->ReloadItem(core_api::get_main_window(), isel, get_preview_mode());
			}
		}
		return true;
	}
	case ID_PREVIEW_CMD_COPY: {

		HWND hwndList = uGetDlgItem(IDC_PREVIEW_LIST);
		auto isel = m_uilist.GetSingleSel();
		if (isel != ~0) {
			pfc::string8 out;
			m_uilist.GetSubItemText(isel, 1, out);

			ClipboardHelper::OpenScope scope;
			scope.Open(core_api::get_main_window());
			ClipboardHelper::SetString(out);
			scope.Close();
		}
		return true;
	}
	case ID_URL_RELEASE:
	{
		url << "https://www.discogs.com/release/" << m_tag_writer->GetRelease()->id;
		break;
	}
	case ID_URL_MASTER_RELEASE: {
		url << "https://www.discogs.com/master/" << m_tag_writer->GetRelease()->master_id;
		break;
	}
	case ID_URL_ARTIST: {
        const auto current = m_tag_writer ? m_tag_writer->GetRelease() : Release_ptr{};
        if (!current || !current->artists.get_count() || !current->artists[0] ||
            !current->artists[0]->full_artist) return false;
		url << "https://www.discogs.com/artist/" << current->artists[0]->full_artist->id;
		break;
	}
	default: {
		if (cmd >= ID_URL_ARTISTS && cmd < ID_URL_ARTISTS + 100 &&
            static_cast<size_t>(cmd - ID_URL_ARTISTS) < vartists.size()) {
			pfc::string8 artist_id = vartists.at(cmd - ID_URL_ARTISTS).first.c_str();
			url << "https://www.discogs.com/artist/" << artist_id;
		}
		else {
			return false;
		}

	}
	} //end switch

	if (url.get_length()) display_url(url);

	return false;
}

bool CPreviewTagsDialog::check_write_tags_status() {
    if (m_tag_writer && m_tag_writer->PreviewReloadRequired())
        return true; // button is read-only Reload, not Write
    if (!m_tag_writer || !m_tag_writer->ResultsReady() ||
        discogger_write_safety::physical_write_gate().busy()) return false;

	auto checkstate = m_tristate.GetState();
	bool skip_art = checkstate == BST_CHECKED;

	bool bres = m_tag_writer->Staging_Results();
	bres |= !skip_art && (CONF.save_album_art || CONF.save_artist_art || CONF.embed_album_art || CONF.embed_artist_art);
	return bres;
}

void CPreviewTagsDialog::refresh_cover_from_cache() {
    const auto ticket=preview_owner_ticket();
    const auto writer=m_tag_writer;
    const HWND window=m_hWnd;
    const auto live=[&]() {
        return !ticket.expired()&&g_discogs&&g_discogs->preview_tags_dialog==this&&
            ::IsWindow(window)&&m_hWnd==window&&m_tag_writer==writer;
    };
    if(!live()||!writer||!writer->GetRelease())return;
    const auto paths=Offline::get_thumbnail_cache_path_filenames(
        writer->GetRelease()->id,art_src::alb,LVSIL_NORMAL,true,0);
    if(!paths.get_count())return;
    const auto path=std::filesystem::u8path(paths[0].c_str());
    Bitmap bitmap(path.wstring().c_str());
    HBITMAP replacement=nullptr;
    if(bitmap.GetHBITMAP(Color::Black,&replacement)!=Ok||!replacement){
        if(replacement)DeleteObject(replacement);
        return;
    }
    if(!live()){DeleteObject(replacement);return;}
    HBITMAP previous=m_preview_bitmap;
    m_preview_bitmap=replacement;
    uSendDlgItemMessage(IDC_ALBUM_ART,STM_SETIMAGE,IMAGE_BITMAP,(LPARAM)replacement);
    // Detached previous bitmap is ours even if the native call reentered and
    // destroyed the dialog; its destructor owns only the replacement.
    if(previous)DeleteObject(previous);
}

bool CPreviewTagsDialog::init_other_controls_and_results() {
	if (!m_tag_writer) {
		return false;
	}

	auto tw_release = m_tag_writer->GetRelease();

	bool release_has_anv = tw_release ? tw_release->has_anv() : false;

	CheckDlgButton(IDC_CHK_REPLACE_ANV, release_has_anv && conf.replace_ANVs);

    refresh_cover_from_cache();

	refresh_ui_tag_results(true);

	enable(true, true);
	return true;
}

bool CPreviewTagsDialog::replace_tag_result(size_t item, tag_result_ptr result, const tag_result_ptr& expected) {
    if (discogger_write_safety::physical_write_gate().busy() ||
        !m_tag_writer || !m_tag_writer->ResultsReady() ||
        item >= m_tag_writer->tag_results.get_count() || !expected || !result ||
        m_tag_writer->tag_results[item] != expected || !expected->tag_entry ||
        result->tag_entry != expected->tag_entry || expected->tag_entry->freeze_tag_name)
        return false;
    size_t enabled = 0;
    for (const auto& mapping : m_tag_writer->m_track_mappings)
        if (mapping.enabled) ++enabled;
    if (!discogger_result_alignment::valid_result_shape(enabled,
            expected->r_approved.get_count(), result->value.get_count(), expected->old_value.get_count()))
        return false;
    expected->value = result->value;
    return true;
}

void CPreviewTagsDialog::refresh_ui_tag_results(bool computestat, pfc::bit_array_bittable tag_mask) {
    if (!m_tag_writer || !m_tag_writer->ResultsReady() ||
        discogger_write_safety::physical_write_gate().busy()) return;
	if (computestat) {
		compute_stats(tag_mask);
	}
	SetResults(m_tag_writer, get_preview_mode(), m_vstats);
}

void CPreviewTagsDialog::refresh_write_action() {
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    if (owner.expired() || !writer || !g_discogs || g_discogs->preview_tags_dialog != this ||
        !::IsWindow(m_hWnd)) return;
    const auto window = m_hWnd;
    ::SetWindowTextW(GetDlgItem(IDC_BTN_WRITE_TAGS),
        writer->PreviewReloadRequired() ? L"&Reload review" : L"&Write tags");
    if (owner.expired() || !g_discogs || g_discogs->preview_tags_dialog != this ||
        !::IsWindow(window) || m_hWnd != window || m_tag_writer != writer) return;
    ::EnableWindow(GetDlgItem(IDC_BTN_WRITE_TAGS), check_write_tags_status());
}

void CPreviewTagsDialog::spawn_generate_tag_mappings() {
	if (discogger_write_safety::physical_write_gate().busy() || !is_enabled()) {
		return;
	}

	try {
		service_ptr_t<generate_tags_task> task = new service_impl_t<generate_tags_task>(this, m_tag_writer);
		task->start();
	}
	catch (locked_task_exception e)
	{
		log_msg(e.what());
	}
}

void CPreviewTagsDialog::GlobalReplace_ANV(bool state) {
	CONF.replace_ANVs = state;
	if (g_discogs->configuration_dialog) {
		SendMessage(g_discogs->configuration_dialog->m_hWnd, WM_CUSTOM_ANV_CHANGED, 0, state);
	}
}

LRESULT CPreviewTagsDialog::OnCheckReplaceANVs(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

    if (discogger_write_safety::physical_write_gate().busy() ||
        (m_tag_writer && m_tag_writer->PreviewReloadRequired())) {
        CheckDlgButton(IDC_CHK_REPLACE_ANV, CONF.replace_ANVs);
        return FALSE;
    }
	bool enabled = IsDlgButtonChecked(IDC_CHK_REPLACE_ANV);

	if (CONF.replace_ANVs != enabled) {
		conf.replace_ANVs = enabled;
		GlobalReplace_ANV(enabled);

		spawn_generate_tag_mappings();
	} 
	return FALSE;
}

LRESULT CPreviewTagsDialog::OnCheckSkipArtwork(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	m_tristate.SetBistate();
	return FALSE;
}

LRESULT CPreviewTagsDialog::OnCheckAttachMappingPanel(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	bool state = IsDlgButtonChecked(IDC_CHK_BIND_TAGS_DLG);
	conf.edit_tags_dlg_flags = state ?
		conf.edit_tags_dlg_flags | (FLG_TAGMAP_DLG_ATTACHED)
		: conf.edit_tags_dlg_flags & ~(FLG_TAGMAP_DLG_ATTACHED);

	return FALSE;
}

LRESULT CPreviewTagsDialog::OnButtonEditTagMappings(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
	if (!g_discogs->tag_mappings_dialog) {
		g_discogs->tag_mappings_dialog = fb2k::newDialog<CTagMappingDialog>(core_api::get_main_window(), IDC_APPLY);
	}
	else
	{
		::SetFocus(g_discogs->tag_mappings_dialog->m_hWnd);
		::uPostMessage(g_discogs->tag_mappings_dialog->m_hWnd, WM_NEXTDLGCTL, (WPARAM)(HWND)GetDlgItem(IDC_APPLY), TRUE);
	}
	return FALSE;
}

void CPreviewTagsDialog::set_preview_mode(PreView mode) {
	CheckRadioButton(IDC_VIEW_NORMAL, IDC_VIEW_DEBUG, mode == PreView::Normal ? IDC_VIEW_NORMAL :
		mode == PreView::Diff ? IDC_VIEW_DIFFERENCE :
		mode == PreView::Original ? IDC_VIEW_ORIGINAL :
		IDC_VIEW_DEBUG);
}

PreView CPreviewTagsDialog::get_preview_mode() {
	return IsDlgButtonChecked(IDC_VIEW_NORMAL) ? PreView::Normal :
		IsDlgButtonChecked(IDC_VIEW_DIFFERENCE) ? PreView::Diff :
		IsDlgButtonChecked(IDC_VIEW_ORIGINAL) ? PreView::Original :
		PreView::Dbg;
}

LRESULT CPreviewTagsDialog::OnChangePreviewMode(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const HWND list = m_results_list;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->preview_tags_dialog == this &&
            ::IsWindow(m_hWnd) && ::IsWindow(list) && m_results_list == list && m_uilist.m_hWnd == list;
    };
    const auto ready = [&]() {
        return live() && writer && m_tag_writer == writer && writer->ResultsReady() &&
            !g_discogs->locked_tag_generation;
    };
    if (!ready()) return FALSE;
    const int top = ListView_GetTopIndex(list);
    if (!ready()) return FALSE;
    // The owner-data control already owns its selection. A selection mark
    // of -1 is not an item; ListView_SetItemState(-1, SELECTED, ...) selects
    // every native item. Never reconstruct selection from a focus marker.
    // Switching the rendering mode must not issue a selection command.
    ::SendMessage(list, WM_SETREDRAW, FALSE, 0);
    const auto redraw = [&]() {
        if (live()) {
            ::SendMessage(list, WM_SETREDRAW, TRUE, 0);
            if (live()) m_uilist.Invalidate(1);
        }
    };
    try {
        if (ready()) {
            refresh_ui_tag_results(false);
            if (ready()) {
                const auto count = m_uilist.GetItemCount();
                if (ready() && count > 0 && top >= 0 && static_cast<size_t>(top) < static_cast<size_t>(count))
                    ::SendMessage(list, LVM_ENSUREVISIBLE, static_cast<WPARAM>(top), TRUE);
            }
        }
    } catch (...) {
        redraw();
        throw;
    }
    redraw();
    return FALSE;
}

LRESULT CPreviewTagsDialog::OnButtonWriteTags(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const auto window = m_hWnd;
    const auto current = [this, owner, writer, window]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->preview_tags_dialog == this &&
            ::IsWindow(window) && m_hWnd == window && m_tag_writer == writer;
    };
    const auto ready = [&]() {
        return current() && writer && !writer->PreviewReloadRequired() && !g_discogs->locked_tag_generation &&
            !discogger_write_safety::physical_write_gate().busy() &&
            is_enabled() && check_write_tags_status();
    };
    try {
        if (current() && writer && writer->PreviewReloadRequired()) {
            if (wID != IDC_BTN_WRITE_TAGS && wID) return TRUE;
            if (discogger_write_safety::physical_write_gate().busy()) {
                uMessageBox(m_hWnd, "The tag or artwork operation is still finishing. Reload the review after it completes.", "Discogger - Reload review", MB_OK | MB_ICONINFORMATION);
                return TRUE;
            }
            if (!g_discogs->locked_tag_generation && is_enabled()) spawn_generate_tag_mappings();
            return TRUE;
        }
        if (!ready()) return TRUE;
        // Primary Write means all approved tags, not a stale force/selected
        // mask left by a declined or failed context-menu request.
        // Never mutate a writer already owned by an active physical task.
        if (wID == IDC_BTN_WRITE_TAGS || !wID) writer->ResetMask();
        // Commit the active editor while it still belongs to this review.
        // Never index a selection that vanished during commit/repaint.
        if (m_uilist.TableEdit_IsActive()) {
            m_uilist.TableEdit_Abort(true);
            if (!current()) return TRUE;
            const int row = m_uilist.GetSingleSel();
            if (row >= 0 && static_cast<size_t>(row) < static_cast<size_t>(m_uilist.GetItemCount()))
                m_uilist.UpdateItem(row);
        }
        if (!ready()) return TRUE;
        pushcfg();
        if (!ready()) return TRUE;

        // A modal warning can pump messages. Bind the actual visible result
        // generation, edited content, approval bits and relevant write options.
        const auto options = [&]() {
            return std::make_tuple(CONF.tag_save_flags, bool(CONF.remove_other_tags), bool(CONF.save_album_art),
                bool(CONF.album_art_overwrite), bool(CONF.save_artist_art), bool(CONF.artist_art_overwrite),
                bool(CONF.embed_album_art), bool(CONF.embed_artist_art),
                static_cast<int>(CONF.album_art_skip_default_cust),
                static_cast<unsigned>(m_tristate.GetState()),
                writer->tag_results_mask_force_wu, writer->tag_results_mask_mode);
        };
        const auto reviewed_options = options();
        const auto reviewed_release = writer->GetRelease();
        if (!reviewed_release) return TRUE;
        const auto reviewed_artwork = capture_artwork_request();
        const auto reviewed_artwork_skip = CONF.album_art_skip_default_cust;
        const bool skip_art = ((LOWORD(reviewed_artwork_skip) | HIWORD(reviewed_artwork_skip)) &
            ARTSAVE_SKIP_USER_FLAG) != 0;
        const bool ask_removal = CONF.remove_other_tags && !(CONF.tag_save_flags & TAGSAVE_NO_REMOVE_PROMPT);
        const bool replacing_images = artwork_replacement_confirmation_required(*reviewed_artwork,
            writer->GetRelease(), skip_art, writer->tag_results_mask.size() != 0,
            (CONF.tag_save_flags & TAGSAVE_NO_ART_PROMPT) != 0);
        bool artwork_confirmed = false;
        if (ask_removal || replacing_images) {
            struct reviewed_row {
                tag_result_ptr source, draft;
                std::vector<size_t> flags;
            };
            const auto flags = [](const tag_result& r) {
                std::vector<size_t> out{r.changed, r.result_approved, r.r_approved.get_count(),
                    r.r_usr_approved.size(), r.r_usr_modded.size()};
                for (size_t i = 0; i < r.r_approved.get_count(); ++i) out.push_back(r.r_approved[i]);
                for (size_t i = 0; i < r.r_usr_approved.size(); ++i) out.push_back(r.r_usr_approved.get(i));
                for (size_t i = 0; i < r.r_usr_modded.size(); ++i) out.push_back(r.r_usr_modded.get(i));
                return out;
            };
            const auto mask = [&]() {
                std::vector<bool> out;
                for (size_t i = 0; i < writer->tag_results_mask.size(); ++i)
                    out.push_back(writer->tag_results_mask.get(i));
                return out;
            };
            const auto reviewed_mask = mask();
            std::vector<reviewed_row> reviewed;
            for (size_t i = 0; i < writer->tag_results.get_count(); ++i) {
                const auto row = writer->tag_results[i];
                auto draft = make_tag_value_draft(row);
                if (!row || !draft) return TRUE;
                reviewed.push_back({row, std::move(draft), flags(*row)});
            }
            std::wstring warning;
            if (ask_removal) warning += L"Unmapped tags such as BPM, KEY or custom fields may be deleted.\n";
            if (replacing_images) warning += L"Existing embedded artwork or image files may be replaced.\n";
            warning += L"Continue with these settings?";
            if (::MessageBoxW(m_hWnd, warning.c_str(), L"Discogger - Review changes",
                MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) return TRUE;
            if (!ready()) return TRUE;
            bool unchanged = reviewed_options == options() && reviewed_mask == mask() &&
                reviewed.size() == writer->tag_results.get_count();
            for (size_t i = 0; unchanged && i < reviewed.size(); ++i) {
                const auto row = writer->tag_results[i];
                unchanged = row && reviewed[i].source == row && row->tag_entry == reviewed[i].draft->tag_entry &&
                    tag_preview_values_equal(*row, *reviewed[i].draft) && reviewed[i].flags == flags(*row);
            }
            if (!unchanged || reviewed_artwork_skip != CONF.album_art_skip_default_cust ||
                !same_artwork_request(*reviewed_artwork, *capture_artwork_request())) {
                uMessageBox(m_hWnd, "The preview or write options changed. Review the current results before writing.",
                    "Discogger - Review changes", MB_OK | MB_ICONWARNING);
                return TRUE;
            }
            artwork_confirmed = replacing_images;
        }
        if (!ready()) return TRUE;
        if (reviewed_release != writer->GetRelease() || reviewed_options != options() ||
            reviewed_artwork_skip != CONF.album_art_skip_default_cust ||
            !same_artwork_request(*reviewed_artwork, *capture_artwork_request())) {
            uMessageBox(m_hWnd, "The preview or write options changed. Review the current results before writing.",
                "Discogger - Review changes", MB_OK | MB_ICONWARNING);
            return TRUE;
        }

        service_ptr_t<write_tags_task> task = new service_impl_t<write_tags_task>(
            writer, this, reviewed_artwork, artwork_confirmed);
        if (!(CONF.tag_save_flags & TAGSAVE_PREVIEW_STICKY_FLAG) && (wID == IDC_BTN_WRITE_TAGS || !wID)) {
            const auto completion_skip = m_tristate.GetState();
            const auto completion_anv = IsDlgButtonChecked(IDC_CHK_REPLACE_ANV);
            task->workflow_complete = [this, current, writer, reviewed_release, reviewed_artwork,
                reviewed_artwork_skip, completion_skip, completion_anv]() {
                // The original result mask was intentionally reset by the
                // writer. Material UI/options changes must still keep the
                // current draft visible rather than closing a changed view.
                if (current() && writer->GetRelease() == reviewed_release &&
                    reviewed_artwork_skip == CONF.album_art_skip_default_cust &&
                    completion_skip == m_tristate.GetState() &&
                    completion_anv == IsDlgButtonChecked(IDC_CHK_REPLACE_ANV) &&
                    same_artwork_request(*reviewed_artwork, *capture_artwork_request()) &&
                    current() && !(CONF.tag_save_flags & TAGSAVE_PREVIEW_STICKY_FLAG))
                    destroy_all();
            };
        }
        task->start();
    } catch (...) {
        log_msg("exception executing write tags task");
        if (current())
            uMessageBox(m_hWnd, "The write task could not be confirmed as started. Your preview remains open. Check the task status before retrying.",
                "Discogger - Write not confirmed", MB_OK | MB_ICONWARNING);
        return TRUE;
    }

    // A successful task launch is not a successful physical commit.
    // Owner-bound closure is dispatched only by verified workflow completion.
    return TRUE;
}

void CPreviewTagsDialog::cb_refresh_ui_tag_results(pfc::bit_array_bittable tag_mask) {
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const auto window = m_hWnd;
    const auto current = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->preview_tags_dialog == this &&
            ::IsWindow(window) && m_hWnd == window && m_tag_writer == writer;
    };
    if (!current()) return;
	refresh_ui_tag_results(true, tag_mask);
    if (!current()) return;
	enable(true, true);
    if (current()) refresh_write_action();
}

LRESULT CPreviewTagsDialog::OnButtonBack(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
	go_back();
	return TRUE;
}

void CPreviewTagsDialog::pushcfg() {
	if (build_current_cfg()) {
		CONF.save(CConf::cfgFilter::PREVIEW, conf);
		CONF.save(CConf::cfgFilter::CONF, conf, CFG_REPLACE_ANVS);
		CONF.save(CConf::cfgFilter::TRACK, conf, CFG_ALBUM_ART_SKIP_DEFAULT_CUST);
		CONF.load();
	}
}

LRESULT CPreviewTagsDialog::OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    const bool current = g_discogs && g_discogs->preview_tags_dialog == this;
    auto* attached = current ? g_discogs->tag_mappings_dialog : nullptr;
    m_preview_owner.close();
    if (current) pushcfg();

    if (attached && g_discogs && g_discogs->preview_tags_dialog == this &&
        g_discogs->tag_mappings_dialog == attached &&
        (conf.edit_tags_dlg_flags & (FLG_TAGMAP_DLG_ATTACHED | FLG_TAGMAP_DLG_OPENED)) == (FLG_TAGMAP_DLG_ATTACHED | FLG_TAGMAP_DLG_OPENED)) {
        attached->destroy();
    }
	cfg_dialog_position_preview_dlg.RemoveWindow(m_hWnd);
	return 0;
}

LRESULT CPreviewTagsDialog::OnCancel(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
    const auto owner = preview_owner_ticket();
    if (!g_discogs || g_discogs->preview_tags_dialog != this) {
        if (!owner.expired() && ::IsWindow(m_hWnd)) destroy();
        return TRUE;
    }
	if (m_uilist.TableEdit_IsActive()) {
		m_uilist.TableEdit_Abort(false);
	}
    if (!owner.expired() && ::IsWindow(m_hWnd)) {
        if (g_discogs && g_discogs->preview_tags_dialog == this) destroy_all();
        else destroy(); // close this obsolete window, never the replacement matching view
    }
	return TRUE;
}

LRESULT CPreviewTagsDialog::OnListDoubleClick(LPNMHDR lParam) {

	if (lParam->idFrom == IDC_PREVIEW_LIST) {

		NMITEMACTIVATE* info = reinterpret_cast<NMITEMACTIVATE*>(lParam);

		if (info->iItem != -1 && info->iSubItem != 1) {
			const int isel = m_uilist.GetSingleSel();
			const int icount = m_uilist.GetItemCount();
            // The notification may outlive the selected row (keyboard or
            // regeneration). It must refer to the current single selection.
            if (isel < 0 || isel >= icount || info->iItem != isel) return FALSE;

			bit_array_bittable selmask(icount);
			selmask.set(isel, true);

			context_menu_switch(info->hdr.hwndFrom, info->ptAction, ID_PREVIEW_CMD_EDIT_RESULT_TAG, selmask, {});
		}
	}
	return FALSE;
}

bool CPreviewTagsDialog::delete_selection() {

	const int isel = m_uilist.GetSingleSel();
	if (!is_result_editable(isel)) {
		return false;
	}

	ListView_DeleteItem(m_results_list, isel);
	erase(m_tag_writer->tag_results, isel);

	int total = ListView_GetItemCount(m_results_list);
	if (isel < total) {
		m_uilist.SelectSingle(isel);
	}
	else if (total > 0) {
		m_uilist.SelectSingle(total-1);
	}
	return true;
}

LRESULT CPreviewTagsDialog::OnListKeyDown(LPNMHDR lParam) {

	NMLVKEYDOWN * info = reinterpret_cast<NMLVKEYDOWN*>(lParam);

	switch (info->wVKey) {
	case VK_DELETE:
		delete_selection();
		break;
	case VK_F2:	{
		int isel = m_uilist.GetSingleSel();

		if (this->is_result_editable(isel)) {
			m_uilist.TableEdit_Start(isel, 1);
		}
		break;
	}
	}
	return FALSE;
}

void CPreviewTagsDialog::compute_stats(pfc::bit_array_bittable list_mask) {
	compute_stats_track_map(list_mask);
}

void CPreviewTagsDialog::compute_stats_track_map(pfc::bit_array_bittable list_mask) {

	int createdtags = 0;
	int updatedtags = 0;

	if (!m_vstats_mask.size()) {
		m_vstats.clear();
	}

	const size_t tagcount = m_tag_writer->tag_results.get_count();

	for (unsigned int walk_tag = 0; walk_tag < tagcount; walk_tag++)
	{

		if (m_vstats_mask.size()) {
			if (!m_vstats_mask.get(walk_tag)) {
				continue;
			}
		}

		preview_stats stats;

        const tag_result_ptr res = m_tag_writer->tag_results[walk_tag];
        const size_t tk_count = res ? res->r_approved.get_count() : 0;
        // Stats are observational, not a license to read stale preview
        // rows or approve physical changes. Preserve vector indexing even
        // when the editor was closed or a generator produced partial data.
        if (!res || !res->tag_entry ||
            !discogger_result_alignment::valid_result_shape(
                tk_count, tk_count, res->value.get_count(),
                res->old_value.get_count())) {
            if (m_vstats_mask.size()) {
                if (walk_tag >= m_vstats.size()) m_vstats.resize(walk_tag + 1);
                m_vstats[walk_tag] = preview_stats{};
            } else {
                m_vstats.emplace_back(preview_stats{});
            }
            continue;
        }
        const tag_mapping_entry* entry = res->tag_entry;
        int subwrites = 0, subupdates = 0, subskips = 0, wereequal = 0;

		preview_stats before_tag_loop_stats = stats;

		for (size_t walk_tk = 0; walk_tk < tk_count; walk_tk++) {

			const bool r_approved = res->r_approved[walk_tk];
			string_encoded_array* oldvalue;
			string_encoded_array* value;

			if (res->old_value.get_size() == 1) {
				oldvalue = &(res->old_value[0]);
			}
			else {
				oldvalue = &(res->old_value[walk_tk]);
			}

			if (res->value.get_size() == 1) {
				value = &(res->value[0]);
			}
			else {
				value = &(res->value[walk_tk]);
			}

			const bool r_changed = oldvalue->has_diffs(*value);

			if (r_changed) {

				int old_value_cv_length = oldvalue->get_cvalue().get_length();

				if (old_value_cv_length == 0) {
					if (entry->enable_write && r_approved) {
						subwrites++;
					}
					else
						if (entry->enable_update)
							subskips++;
				}
				else {
					if (entry->enable_update && r_approved) {
						subupdates++;
					}
					else {
						subskips++;
					}
				}
				if (!r_approved) {
					bool usr_approved = false;
					if (old_value_cv_length == 0 && entry->enable_write) {
						usr_approved = true;
						subwrites++; subskips > 0 ? subskips-- : 0;
					} else if (entry->enable_update && old_value_cv_length != 0) {
						usr_approved = true;
						subupdates++; subskips > 0 ? subskips-- : 0;
					}
					if (usr_approved) {
						tag_result_ptr usr_res = m_tag_writer->tag_results[walk_tag];
						usr_res->result_approved = true;
						usr_res->r_usr_approved.resize(walk_tk + 1); usr_res->r_usr_approved.set(walk_tk, usr_approved);
						usr_res->r_usr_modded.resize(walk_tk + 1); usr_res->r_usr_modded.set(walk_tk, usr_approved);
					}
				}
				else {
					tag_result_ptr usr_res = m_tag_writer->tag_results[walk_tag];
					usr_res->r_usr_modded.resize(walk_tk + 1); usr_res->r_usr_modded.set(walk_tk, false);
				}
			}
			else {

				if (r_approved) {
					tag_result_ptr usr_res = m_tag_writer->tag_results[walk_tag];
					usr_res->r_usr_approved.resize(walk_tk + 1); usr_res->r_usr_approved.set(walk_tk, false);
					usr_res->r_usr_modded.resize(walk_tk + 1); usr_res->r_usr_modded.set(walk_tk, true);
				}
				else {
					tag_result_ptr usr_res = m_tag_writer->tag_results[walk_tag];
					usr_res->r_usr_modded.resize(walk_tk + 1); usr_res->r_usr_modded.set(walk_tk, false);
				}

				//no need to update old val = new val for this tag/track
				stats.totalequal++;
			}

			if (subwrites) {
				stats.totalsubwrites += subwrites;
				stats.m_totalwrites++;
				subwrites = 0;
			}
			if (subupdates) {
				stats.totalsubupdates += subupdates;
				stats.m_totalupdates++;
				subupdates = 0;
			}
			if (subskips) {
				stats.totalskips += subskips;
				subskips = 0;
			}
			if (wereequal) {
				stats.totalequal += wereequal;
				wereequal = 0;
			}
		} // track tag loop

		if (before_tag_loop_stats.m_totalwrites != stats.m_totalwrites)
			createdtags++;
		if (before_tag_loop_stats.m_totalupdates != stats.m_totalupdates)
			updatedtags++;

		if (m_vstats_mask.size()) {
            if (walk_tag >= m_vstats.size()) m_vstats.resize(walk_tag + 1);
			m_vstats[walk_tag] = stats;
		}
		else {
			m_vstats.emplace_back(stats);
		}

	} // tag loop

	m_vstats_mask = {};
}

LRESULT CPreviewTagsDialog::OnCustomDraw(int idCtrl, LPNMHDR lParam, BOOL& bHandled) {

	if (!m_tag_writer || !m_tag_writer->ResultsReady()) {
		return CDRF_DODEFAULT;
	}
	LPNMLVCUSTOMDRAW lplvcd = (LPNMLVCUSTOMDRAW)lParam;
	int sub_item;
	bool bresults = m_tag_writer->tag_results.size();
    // CDDS_PREPAINT has no valid row. Only a subitem notification
    // provides the index, and the previous generation can still repaint.

	switch (lplvcd->nmcd.dwDrawStage) {

	case CDDS_PREPAINT: {
		auto ctrl = uGetDlgItem(IDC_BTN_WRITE_TAGS);
		ctrl.EnableWindow(check_write_tags_status());
		ctrl = uGetDlgItem(IDC_CHK_REPLACE_ANV);
		ctrl.EnableWindow(bresults && m_tag_writer->GetRelease()->has_anv());
		ctrl = uGetDlgItem(IDC_VIEW_NORMAL);
		ctrl.EnableWindow(bresults);
		ctrl = uGetDlgItem(IDC_VIEW_DIFFERENCE);
		ctrl.EnableWindow(bresults);
		ctrl = uGetDlgItem(IDC_VIEW_ORIGINAL);
		ctrl.EnableWindow(bresults);
		ctrl = uGetDlgItem(IDC_VIEW_DEBUG);
		ctrl.EnableWindow(bresults);
		return CDRF_NOTIFYITEMDRAW;
	}

	case CDDS_ITEMPREPAINT:
		return CDRF_NOTIFYSUBITEMDRAW;

	case CDDS_SUBITEM | CDDS_ITEMPREPAINT: {
		const size_t pos = lplvcd->nmcd.dwItemSpec;
        if (pos >= m_tag_writer->tag_results.get_count()) return CDRF_DODEFAULT;
        const auto row = m_tag_writer->tag_results[pos];
        if (!row || !row->tag_entry) return CDRF_DODEFAULT;
        const auto* entry = row->tag_entry;
        sub_item = lplvcd->iSubItem;
		if (entry && (sub_item == 0 || sub_item == 1)) {
			bool bresview = get_preview_mode() == PreView::Normal;
			bool bchgdiscarded = false && !m_tag_writer->tag_results[pos]->result_approved &&
				m_tag_writer->tag_results[pos]->changed;

			size_t c_usr_modded = m_tag_writer->tag_results[pos]->r_usr_modded.size();

			size_t c_usr_approved = m_tag_writer->tag_results[pos]->r_usr_approved.size();
			size_t first_usr_modded = m_tag_writer->tag_results[pos]->r_usr_modded.find_first(true, 0, c_usr_modded);
			size_t first_usr_approved = m_tag_writer->tag_results[pos]->r_usr_approved.find_first(true, 0, c_usr_approved);
			if (m_tag_writer->tag_results[pos]->r_usr_modded.find_first(true, 0, c_usr_modded) < c_usr_modded) {
				lplvcd->clrText = CHANGE_USR_APPROVED_RGB;
				return CDRF_NEWFONT;
			}

			if (entry->freeze_tag_name) {
				if (bchgdiscarded && bresview)
					lplvcd->clrText = CHANGE_NOT_APPROVED_RGB;
				else
					lplvcd->clrText = DISABLED_RGB;
				return CDRF_NEWFONT;
			}
			else if (bchgdiscarded) {
				if (bresview) {
					lplvcd->clrText = CHANGE_NOT_APPROVED_RGB;
					return CDRF_NEWFONT;
				}
			}
		}
		if (entry && m_cfg_bshow_stats &&
			(sub_item > 1 && sub_item < 6)) {

			return CDRF_NEWFONT;

		}
		break;
	}
	case CDDS_POSTPAINT:

		return CDRF_DODEFAULT;
	}
	return CDRF_DODEFAULT;
}

void CPreviewTagsDialog::enable(bool is_enabled, bool change_focus) {
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const HWND window = m_hWnd;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->preview_tags_dialog == this &&
            m_hWnd == window && ::IsWindow(window) && m_tag_writer == writer;
    };
    if (!live()) return;
    HWND hwndWriteTags = GetDlgItem(IDC_BTN_WRITE_TAGS);
    ::uEnableWindow(hwndWriteTags, is_enabled && check_write_tags_status());
    if (!live()) return;
    HWND hwndANV = GetDlgItem(IDC_CHK_REPLACE_ANV);
    ::uEnableWindow(hwndANV, is_enabled && writer && writer->GetRelease() &&
        writer->tag_results.size() && writer->GetRelease()->has_anv());
    if (!live()) return;

    for (HWND walk = ::GetWindow(window, GW_CHILD); walk != NULL; ) {
        HWND next = ::GetWindow(walk, GW_HWNDNEXT);
        if (walk != hwndWriteTags && walk != hwndANV)
            ::uEnableWindow(walk, is_enabled);
        if (!live()) return;
        walk = next;
    }

    auto* dlg = g_discogs->preview_modal_tag_dialog;
    if (dlg && ::IsWindow(dlg->m_hWnd) && dlg->IsForWriter(writer))
        dlg->enable(is_enabled);
}

bool CPreviewTagsDialog::is_enabled() {
	return ::IsWindowEnabled(GetDlgItem(IDC_BTN_WRITE_TAGS));
}

void CPreviewTagsDialog::destroy_all() {
    const auto owner = preview_owner_ticket();
    const auto window = m_hWnd;
    const auto writer = m_tag_writer;
    const auto origin = m_matching_origin;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->preview_tags_dialog == this &&
            ::IsWindow(window) && m_hWnd == window && m_tag_writer == writer;
    };
    const auto original = [&]() noexcept {
        return live() && !origin.ticket.expired() && origin.dialog &&
            g_discogs->track_matching_dialog == origin.dialog && ::IsWindow(origin.window) &&
            origin.dialog->m_hWnd == origin.window && origin.dialog->IsForWriter(writer);
    };
    if (!live()) return;
    if (original()) {
        HWND hwndTri = ::GetDlgItem(origin.window, IDC_CHK_SKIP_ARTWORK);
        const bool btri = m_tristate.IsTri();
        const bool benabled = ::IsWindowEnabled(hwndTri);
        const auto state = m_tristate.GetState();
        if (original()) origin.dialog->set_tristate(btri, state, benabled);
        if (original()) origin.dialog->destroy_all();
    }
    if (live()) destroy();
}

void CPreviewTagsDialog::go_back() {
    discogger_ui::workspace_navigation_scope navigation;
    if (!navigation.acquired()) return;
    const auto owner = preview_owner_ticket();
    const auto window = m_hWnd;
    const auto writer = m_tag_writer;
    const auto origin = m_matching_origin;
    const auto live = [&]() noexcept {
        return !owner.expired() && g_discogs && g_discogs->preview_tags_dialog == this &&
            ::IsWindow(window) && m_hWnd == window && m_tag_writer == writer;
    };
    const auto original = [&]() noexcept {
        return !origin.ticket.expired() && origin.dialog && g_discogs &&
            g_discogs->track_matching_dialog == origin.dialog && ::IsWindow(origin.window) &&
            origin.dialog->m_hWnd == origin.window && origin.dialog->IsForWriter(writer);
    };
    if (!live()) return;
    if (m_uilist.TableEdit_IsActive()) {
        m_uilist.TableEdit_Abort(true);
        if (!live()) return;
    }
    const bool may_restore = original();
    if (may_restore) {
        const auto transition_current = [&] { return live() && original(); };
        discogger_ui::align_workspace_page(window, origin.window, transition_current);
        if (!live()) return;
    }
    destroy();
    // Destruction may open another preview or replace the matching page.
    // Never reveal a page belonging to another workflow or hide its preview.
    if (may_restore && original() && !g_discogs->preview_tags_dialog) {
        HWND hwndButton = ::GetDlgItem(origin.window, IDC_BTN_PREVIEW_TAGS);
        ::PostMessage(origin.window, WM_NEXTDLGCTL, (WPARAM)hwndButton, TRUE);
        if (original() && !g_discogs->preview_tags_dialog) origin.dialog->show();
    }
}

void CPreviewTagsDialog::reset_default_columns(bool breset, bool bshowstats) {

	cfg_preview_column_map::iterator it;

	auto ccols = m_uilist.GetColumnCount();

	if (breset && !bshowstats && ccols > COL_STATS_FIRST_COL && conf.preview_tags_dialog_w_width != 0) {

		int acc_stats_width = 0;

		for (int walk_stat_ndx = COL_STATS_FIRST_COL; walk_stat_ndx < COL_STATS_FIRST_COL + COL_STAT_NCOLS; walk_stat_ndx++) {

			if (walk_stat_ndx < ccols) {

				cfg_listview.colmap.at(walk_stat_ndx).enabled = false;
				cfg_listview.colmap.at(walk_stat_ndx).width = (int)m_uilist.GetColumnWidthF(walk_stat_ndx);
				acc_stats_width += cfg_listview.colmap.at(walk_stat_ndx).width;
			}
		}
		cfg_listview.colmap.at(1).width += acc_stats_width;
	}

	fix_sorted_icol_map(breset, bshowstats);
	m_uilist.DeleteColumns(pfc::bit_array_true());

	for (auto walk_subitem :  m_vcol_data_subitems) {

		auto & walk_cfg = cfg_listview.colmap.at(walk_subitem.first);

		if (breset) {

			auto dpiX = QueryScreenDPIEx(m_hWnd).cx;
			CRect rc;	m_uilist.GetClientRect(&rc);
			auto rcwidth = rc.Width();
			rcwidth -= GetSystemMetrics(SM_CXVSCROLL);

			int fw = MulDiv(rcwidth, dpiX, USER_DEFAULT_SCREEN_DPI);
			int c0 =  fw / 3; int c1 = fw / 3 * 2;

			if (walk_cfg.enabled) {

				if (walk_cfg.icol == 0) walk_cfg.width = c0;
				if (walk_cfg.icol == 1) walk_cfg.width = c1;

				//stat cols:
				if (walk_cfg.icol >= COL_STATS_FIRST_COL) {

					int def_fieldwidth = cfg_listview.colmap.at(0).width;

					CRect rc;
					m_uilist.GetClientRect(&rc);
					int sbwidth = GetSystemMetrics(SM_CXVSCROLL);

					int delta = rc.Width() - (2 * sbwidth * COL_STAT_NCOLS) - sbwidth;
					delta = MulDiv(delta, dpiX, USER_DEFAULT_SCREEN_DPI);
					delta -= def_fieldwidth;

					if (delta < 0) {

						m_uilist.ResizeColumn(1, delta, 0);
						m_uilist.ResizeColumn(0, def_fieldwidth, 0);
					}
					else {
						auto kk = m_uilist.GetColumnCount();
						m_uilist.ResizeColumn(1, delta, 0);
					}
					walk_cfg.width = MulDiv(2 * sbwidth, dpiX, USER_DEFAULT_SCREEN_DPI);
				}
				auto kk = m_uilist.GetColumnCount();
				m_uilist.AddColumnEx(walk_cfg.name, walk_cfg.width, LVCFMT_LEFT);
			}
		}
		else {
			if (walk_cfg.is_default || (walk_cfg.enabled && bshowstats && walk_cfg.icol >= COL_STATS_FIRST_COL)) {
				//insert column
				m_uilist.AddColumnEx(walk_cfg.name, walk_cfg.width, LVCFMT_LEFT);
			}
		}
	}
}

void CPreviewTagsDialog::fix_sorted_icol_map(bool reset, bool bshowstats) {

	m_vcol_data_subitems.clear();

	for (auto & walk_col : cfg_listview.colmap)	{

		if (reset) {
			if (walk_col.second.is_default || (walk_col.second.icol >= COL_STATS_FIRST_COL && bshowstats)) {
				walk_col.second.enabled = true;
				m_vcol_data_subitems.push_back(std::make_pair(walk_col.first, walk_col.second.icol));
			}
			else {
				walk_col.second.enabled = false;
			}
		}
		else {
			//restore
			if (walk_col.second.is_default || walk_col.second.enabled) {
				m_vcol_data_subitems.push_back(std::make_pair(walk_col.first, walk_col.second.icol));
			}
			else {
				//..
			}
		}
	}

	std::sort(m_vcol_data_subitems.begin(), m_vcol_data_subitems.end(), sortByVal);
}

LRESULT CPreviewTagsDialog::OnCheckPreviewShowStats(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	bool old_bshow_stats = m_cfg_bshow_stats;
	m_cfg_bshow_stats = ::IsDlgButtonChecked(m_hWnd, IDC_CHK_PREV_DLG_SHOW_STATS);
	bool bshowstats_changed = old_bshow_stats != m_cfg_bshow_stats;

	// update layout
	reset_default_columns(bshowstats_changed, m_cfg_bshow_stats);

	refresh_ui_tag_results(true);

	return FALSE;
}

void CPreviewTagsDialog::showtitle() {
	if (CONF.awt_get_alt_mode()) { uSetWindowText(m_hWnd, "Preview Tags (PWT)"); }
	else { uSetWindowText(m_hWnd, "Preview Tags"); }
}
