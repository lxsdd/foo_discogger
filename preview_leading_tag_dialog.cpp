#include "stdafx.h"
#include "discogger_tooltips.h"

#include "libPPUI/clipboard.h"
#include "preview_dialog.h"
#include "preview_leading_tag_dialog.h"
#include <string>
#include <algorithm>
#include <stdexcept>
#include "discogger_result_alignment.h"
#include "discogger_async_write_lease.h"

// {7924918F-1A18-4873-AB52-8E2CC3C3C1F6}
static const GUID guid_cfg_dialog_position_preview_modal_tag_dlg = { 0x7924918f, 0x1a18, 0x4873, { 0xab, 0x52, 0x8e, 0x2c, 0xc3, 0xc3, 0xc1, 0xf6 } };
static cfgDialogPosition cfg_dialog_position_preview_modal_tag_dlg(guid_cfg_dialog_position_preview_modal_tag_dlg);

static t_uint32 st_preview_current_tab;
size_t CPreviewLeadingTagDialog::get_current_tab_index() { return st_preview_current_tab; }

LRESULT CPreviewLeadingTagDialog::OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    const bool current = g_discogs && g_discogs->preview_modal_tag_dialog == this;
    m_preview_owner.close();
    if (current) pushcfg();
	cfg_dialog_position_preview_modal_tag_dlg.RemoveWindow(m_hWnd);
	return 0;
}

CPreviewLeadingTagDialog::~CPreviewLeadingTagDialog() {

	if (g_discogs && g_discogs->preview_modal_tag_dialog == this)
        g_discogs->preview_modal_tag_dialog = nullptr;
}

void CPreviewLeadingTagDialog::init_results() {

    if (!m_tag_writer || !m_tag_writer->ResultsReady() ||
        !m_tag_writer->m_finfo_manager || m_isel >= m_tag_writer->tag_results.get_count())
        throw foo_discogs_exception("Tag review unavailable: generate a current preview.");
    const auto source = m_tag_writer->tag_results[m_isel];
    if (!source || !source->tag_entry)
        throw foo_discogs_exception("Tag review unavailable: missing result.");
    auto draft = make_tag_value_draft(source);
    auto pfinfo_mng = m_tag_writer->m_finfo_manager;
    std::vector<pfc::string8> descriptions;
    for (const auto& tm : m_tag_writer->m_track_mappings) {
        if (!tm.enabled) continue;
        if (tm.file_index >= pfinfo_mng->items.get_count() || !pfinfo_mng->items[tm.file_index])
            throw foo_discogs_exception("Tag review unavailable: stale file mapping.");
        pfc::string8 track_desc;
        pfinfo_mng->items[tm.file_index]->format_title(nullptr, track_desc, m_track_desc_script, nullptr);
        descriptions.emplace_back(track_desc);
    }
    if (!discogger_result_alignment::valid_result_shape(descriptions.size(),
            source->r_approved.get_count(), source->value.get_count(), source->old_value.get_count()))
        throw foo_discogs_exception("Tag review unavailable: incomplete result.");
    m_source_result = source;
    m_ptag_result = std::move(draft);
    m_vtracks_desc = std::move(descriptions);
    PullDlgResult();
}

void CPreviewLeadingTagDialog::init_tabs_defs() {

	m_tab_table.append_single(tab_entry("Proposed", nullptr, -1));
	m_tab_table.append_single(tab_entry("Difference", nullptr, -1));
	m_tab_table.append_single(tab_entry("Original", nullptr, -1));
}

void CPreviewLeadingTagDialog::enable(bool is_enabled, bool change_focus) {
	for (HWND walk = ::GetWindow(m_hWnd, GW_CHILD); walk != NULL; ) {
		HWND next = ::GetWindow(walk, GW_HWNDNEXT);
		::uEnableWindow(next, is_enabled);
		walk = next;
	}
}

bool CPreviewLeadingTagDialog::is_enabled() {
	return ::IsWindowEnabled(GetDlgItem(IDC_APPLY));
}
//from libPPUI\CDialogResizeHelper.cpp
static BOOL GetChildWindowRect(HWND wnd, UINT id, RECT* child)
{
	RECT temp;
	HWND wndChild = GetDlgItem(wnd, id);
	if (wndChild == NULL) return FALSE;
	if (!GetWindowRect(wndChild, &temp)) return FALSE;
	if (!MapWindowPoints(0, wnd, (POINT*)&temp, 2)) return FALSE;
	*child = temp;
	return TRUE;
}
//

LRESULT CPreviewLeadingTagDialog::OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    discogger_help::install(m_hWnd, IDD_DIALOG_PREVIEW_LEADING_TAG);

	init_tabs_defs();

	DlgResize_Init(mygripp.enabled, true);
	cfg_dialog_position_preview_modal_tag_dlg.AddWindow(m_hWnd);

	HWND hWndTab = uGetDlgItem(IDC_TAB_PREVIEW_MODAL);

	// insert tab items
	uTCITEM item = { 0 };
	item.mask = TCIF_TEXT;
	for (size_t n = 0; n < MY_NUM_TABS; n++) {
		PFC_ASSERT(m_tab_table[n].m_pszName != nullptr);
		std::string tab_text(m_tab_table[n].m_pszName);
		item.pszText = tab_text.data(); // Win32 requires a writable buffer during insertion.
		uTabCtrl_InsertItem(hWndTab, n, &item);
	}

	// inner part of the tab control
	RECT rcTab;
	GetChildWindowRect(m_hWnd, IDC_TAB_PREVIEW_MODAL, &rcTab);
	uSendMessage(hWndTab, TCM_ADJUSTRECT, FALSE, (LPARAM)&rcTab);

	// set tag name textbox
	uSetDlgItemText(m_hWnd, IDC_PREVIEW_LEADING_TAG_NAME, m_ptag_result->tag_entry->tag_name);
    uSetDlgItemText(m_hWnd, IDC_PREVIEW_LEADING_TAG_RULE,
        static_cast<const char*>(m_ptag_result->tag_entry->formatting_script));

	//todo: rev column creation and ILO
	HWND hWndTabDlgList = GetDlgItem(IDC_LEADING_TAG_LIST);
	const SIZE DPI = QueryScreenDPIEx();
    m_layout_dpi_x = DPI.cx > 0 ? DPI.cx : 96;
	m_ui_list.CreateInDialog(*this, IDC_LEADING_TAG_LIST);

	//darkmode
	m_dark.AddDialog(m_hWnd);
	m_dark.AddControls(m_hWnd);

	CustomFont(m_hWnd, HIWORD(CONF.custom_font));

	m_ui_list.AddColumn("#", MulDiv(25, m_layout_dpi_x, 96), HDF_RIGHT, false);
	m_ui_list.AddColumn("Track", MulDiv(150, m_layout_dpi_x, 96), 0, false);
	m_ui_list.AddColumn("Proposed / view", MulDiv(145, m_layout_dpi_x, 96), 0, false);
    m_ui_list.AddColumn("Original value", MulDiv(145, m_layout_dpi_x, 96), 0, false);
    m_ui_list.AddColumn("Write-all plan", MulDiv(155, m_layout_dpi_x, 96), 0, false);
	// cols width
	load_column_layout();

	show();

	//set active tab (debug/undefined parent modes are not detail tabs).
    st_preview_current_tab = m_parent_preview_mode == PreView::Diff ? 1 :
        m_parent_preview_mode == PreView::Original ? 2 : 0;
    SetMode(static_cast<PreView>(st_preview_current_tab));
	uSendMessage(hWndTab, TCM_SETCURSEL, st_preview_current_tab, 0);

	//set next control focus
	::uPostMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)(HWND)GetDlgItem(IDD_TAB_CTRL), TRUE);

	return FALSE;
}

void CPreviewLeadingTagDialog::ReloadItem(HWND p_parent, size_t item, PreView parent_preview_mode, bool generation_publish) {

    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const HWND detail_window = m_hWnd;
    auto* parent = g_discogs ? g_discogs->preview_tags_dialog : nullptr;
    const auto parent_owner = parent ? parent->preview_owner_ticket() : discogger_ui::preview_owner_ticket{};
    const auto live = [&]() noexcept {
        return !owner.expired() && !parent_owner.expired() && g_discogs &&
            g_discogs->preview_modal_tag_dialog == this && g_discogs->preview_tags_dialog == parent &&
            m_hWnd == detail_window && ::IsWindow(detail_window) && ::IsWindow(parent->m_hWnd) &&
            m_tag_writer == writer && parent->IsForWriter(writer);
    };
    // The existing successful generate_tags_task owns the generation lock
    // while publishing its uniquely matched detail row. All interactive
    // reloads remain blocked during generation.
    const auto generation_ready = [&]() {
        return !g_discogs->locked_tag_generation ||
            (generation_publish && parent_preview_mode == PreView::Undef);
    };
    if (!live() || !writer || !generation_ready() || !writer->ResultsReady() ||
        item >= writer->tag_results.get_count()) return;
    const auto target = writer->tag_results[item];
    const auto from_source = m_source_result;
    const auto from_draft = m_ptag_result;
    const auto from_item = m_isel;
    const auto ready = [&]() {
        return live() && generation_ready() && writer->ResultsReady() &&
            item < writer->tag_results.get_count() && writer->tag_results[item] == target && target &&
            target->tag_entry;
    };
    const auto unchanged = [&]() {
        return ready() && m_isel == from_item && m_source_result == from_source && m_ptag_result == from_draft;
    };
    if (!unchanged()) return;
    if (m_ui_list.TableEdit_IsActive()) m_ui_list.TableEdit_Abort(true);
    if (!unchanged()) return;
    if (ilo_get_committed_result() && m_ptag_result &&
        !tag_preview_values_equal(*m_source_result, *m_ptag_result)) {
        const auto reviewed_draft = make_tag_value_draft(m_ptag_result);
        const auto reviewed_source = make_tag_value_draft(m_source_result);
        if (!reviewed_draft || !reviewed_source ||
            ::MessageBoxW(detail_window, L"Discard unapplied edits and open the selected tag?",
                L"Discogger", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;
        // The confirmation applies to the original detail and requested
        // target, not a new preview or a nested reload during the dialog.
        if (!unchanged() || !ilo_get_committed_result() ||
            !tag_preview_values_equal(*m_ptag_result, *reviewed_draft) ||
            !tag_preview_values_equal(*m_source_result, *reviewed_source)) return;
    }
    if (!unchanged()) return;
	m_isel = item;

	if (parent_preview_mode != PreView::Undef) {
		m_parent_preview_mode = parent_preview_mode;
        st_preview_current_tab = parent_preview_mode == PreView::Diff ? 1 :
            parent_preview_mode == PreView::Original ? 2 : 0;
        SetMode(static_cast<PreView>(st_preview_current_tab));
        if (!ready() || m_isel != item) return;
        uSendMessage(uGetDlgItem(IDC_TAB_PREVIEW_MODAL), TCM_SETCURSEL, st_preview_current_tab, 0);
	}

    if (!ready() || m_isel != item) return;
    try {
        init_results();
    } catch (const foo_discogs_exception&) {
        // A regeneration may invalidate the previous detail row; do not
        // continue rendering or applying the old draft.
        if (live()) ::DestroyWindow(detail_window);
        return;
    }

    if (!ready() || m_isel != item || m_source_result != target || !m_ptag_result) return;
	// set tag name textbox
	uSetDlgItemText(m_hWnd, IDC_PREVIEW_LEADING_TAG_NAME, m_ptag_result->tag_entry->tag_name);
    if (!ready() || m_isel != item || m_source_result != target || !m_ptag_result) return;
    uSetDlgItemText(m_hWnd, IDC_PREVIEW_LEADING_TAG_RULE,
        static_cast<const char*>(m_ptag_result->tag_entry->formatting_script));
	if (!ready() || m_isel != item || m_source_result != target || !m_ptag_result) return;
	dynamic_cast<ILOD_preview_leading*>(this)->PullDlgResult();
    if (!ready() || m_isel != item || m_source_result != target) return;

	CRect rc_visible;
	m_ui_list.GetClientRect(&rc_visible);
	::RedrawWindow(m_ui_list.m_hWnd, &rc_visible, 0, RDW_INVALIDATE);

	//set next control focus
	if (ready() && m_isel == item && m_source_result == target) ::uPostMessage(detail_window, WM_NEXTDLGCTL, (WPARAM)(HWND)GetDlgItem(IDD_TAB_CTRL), TRUE);
}

bool CPreviewLeadingTagDialog::push_updates() {
    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const HWND detail_window = m_hWnd;
    auto* dlg = g_discogs ? g_discogs->preview_tags_dialog : nullptr;
    const auto parent_owner = dlg ? dlg->preview_owner_ticket() : discogger_ui::preview_owner_ticket{};
    const auto live = [&]() noexcept {
        return !owner.expired() && !parent_owner.expired() && g_discogs &&
            g_discogs->preview_modal_tag_dialog == this && g_discogs->preview_tags_dialog == dlg &&
            m_hWnd == detail_window && ::IsWindow(detail_window) && ::IsWindow(dlg->m_hWnd) &&
            m_tag_writer == writer && dlg->IsForWriter(writer);
    };
    if (!live() || !writer || g_discogs->locked_tag_generation ||
        discogger_write_safety::physical_write_gate().busy()) return false;
    const auto item = m_isel;
    const auto source_before = m_source_result;
    const auto draft = m_ptag_result;
    const auto current = [&]() {
        return live() && !g_discogs->locked_tag_generation &&
            !discogger_write_safety::physical_write_gate().busy() &&
            m_isel == item && m_source_result == source_before && m_ptag_result == draft;
    };
    if (m_ui_list.TableEdit_IsActive()) m_ui_list.TableEdit_Abort(true);
    if (!current()) return false;
    const auto source = ilo_get_committed_result();
    if (!source || !draft) {
        ::MessageBoxW(detail_window, L"The preview has changed. Close this detail window and review the current results.",
            L"Discogger", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (tag_preview_values_equal(*source, *draft)) return true;
    if (!dlg->replace_tag_result(item, draft, source)) {
        if (live()) ::MessageBoxW(detail_window, L"The proposed edits no longer match the current tag preview.",
            L"Discogger", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (!current() || ilo_get_committed_result() != source) return false;
    pfc::bit_array_bittable tag_mask(bit_array_false(), writer->tag_results.get_count());
    tag_mask.set(item, true);
    dlg->cb_refresh_ui_tag_results(tag_mask);
    if (!current() || ilo_get_committed_result() != source) return false;
    m_ptag_result = make_tag_value_draft(source);
    PullDlgResult();
    if (!live() || m_isel != item || ilo_get_committed_result() != source) return false;
    m_ui_list.UpdateItemsAll();
    return live() && m_isel == item && ilo_get_committed_result() == source;
}

LRESULT CPreviewLeadingTagDialog::OnOK(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	const auto owner = preview_owner_ticket();
	if (push_updates() && !owner.expired() && g_discogs && g_discogs->preview_modal_tag_dialog == this) destroy();
	return TRUE;
}

LRESULT CPreviewLeadingTagDialog::OnApply(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	push_updates();
	return TRUE;
}

LRESULT CPreviewLeadingTagDialog::OnCancel(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

    const auto owner = preview_owner_ticket();
    if (!g_discogs || g_discogs->preview_modal_tag_dialog != this) {
        if (!owner.expired() && ::IsWindow(m_hWnd)) destroy();
        return TRUE;
    }
    if (m_ui_list.TableEdit_IsActive()) m_ui_list.TableEdit_Abort(false);
    if (!owner.expired() && ::IsWindow(m_hWnd)) destroy();
	return TRUE;
}

LRESULT CPreviewLeadingTagDialog::OnChangingTab(WORD /*wNotifyCode*/, LPNMHDR /*lParam*/, BOOL& /*bHandled*/) {

	//or crash
	if (m_ui_list.TableEdit_IsActive()) {
		m_ui_list.TableEdit_Abort(true);
	}
	return FALSE;
}

LRESULT CPreviewLeadingTagDialog::OnChangeTab(WORD /*wNotifyCode*/, LPNMHDR /*lParam*/, BOOL& /*bHandled*/) {

	//set new current tab
	st_preview_current_tab = (t_uint32)::SendDlgItemMessage(m_hWnd, IDD_TAB_CTRL, TCM_GETCURSEL, 0, 0);

	//set mode
	PreView pv_curr = (PreView)st_preview_current_tab;
	static_cast<ILOD_preview_leading*>(this)->SetMode(pv_curr);

	//redraw
	CRect rc_visible;
	m_ui_list.GetClientRect(&rc_visible);
	::RedrawWindow(m_ui_list.m_hWnd, &rc_visible, 0, RDW_INVALIDATE);

	return FALSE;
}

bool CPreviewLeadingTagDialog::context_menu_show(HWND wnd, size_t isel, LPARAM lParamPos) {

    const auto owner = preview_owner_ticket();
    const auto writer = m_tag_writer;
    const HWND detail_window = m_hWnd;
    auto* parent = g_discogs ? g_discogs->preview_tags_dialog : nullptr;
    const auto parent_owner = parent ? parent->preview_owner_ticket() : discogger_ui::preview_owner_ticket{};
    const auto live = [&]() noexcept {
        return !owner.expired() && !parent_owner.expired() && g_discogs &&
            g_discogs->preview_modal_tag_dialog == this && g_discogs->preview_tags_dialog == parent &&
            m_hWnd == detail_window && ::IsWindow(detail_window) && ::IsWindow(parent->m_hWnd) &&
            m_tag_writer == writer && parent->IsForWriter(writer);
    };
    if (!live() || !writer || g_discogs->locked_tag_generation ||
        discogger_write_safety::physical_write_gate().busy()) return false;
    const auto source = ilo_get_committed_result();
    const auto draft = m_ptag_result;
    const auto source_copy = make_tag_value_draft(source);
    const auto draft_copy = make_tag_value_draft(draft);
    if (!source_copy || !draft_copy) return false;
    const auto tag_index = m_isel;
    const auto tab = st_preview_current_tab;
    const size_t count = m_ui_list.GetItemCount();
    const size_t selected = m_ui_list.GetSelectedCount();
    const size_t first = m_ui_list.GetFirstSelected();
    if (isel != first) return false;
    // Source and draft can change in-place while the popup pumps messages.
    const auto flags = [](const tag_result& r) {
        std::vector<size_t> out{r.changed, r.result_approved, r.r_approved.get_count(),
            r.r_usr_approved.size(), r.r_usr_modded.size()};
        for (size_t i = 0; i < r.r_approved.get_count(); ++i) out.push_back(r.r_approved[i]);
        for (size_t i = 0; i < r.r_usr_approved.size(); ++i) out.push_back(r.r_usr_approved.get(i));
        for (size_t i = 0; i < r.r_usr_modded.size(); ++i) out.push_back(r.r_usr_modded.get(i));
        return out;
    };
    const auto approvals = flags(*source);
    const auto same_original = [](const tag_result& a, const tag_result& b) {
        if (a.old_value.get_count() != b.old_value.get_count()) return false;
        for (size_t i = 0; i < a.old_value.get_count(); ++i) {
            auto av = a.old_value[i], bv = b.old_value[i];
            if (!av.get_cvalue().equals(bv.get_cvalue())) return false;
        }
        return true;
    };
	bool bvk_apps = lParamPos == -1;
	bool bselected = selected != 0 && first < count;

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

	try {

		HMENU menu = CreatePopupMenu();

		bool b_leadin = st_preview_current_tab == 0;
		bool b_original = st_preview_current_tab == 2;
		int csel = -1;
		size_t citems = 0;
		bit_array_bittable selmask(0);

		bool is_results = wnd == m_ui_list.m_hWnd;

		uAppendMenu(menu, MF_STRING | (bselected ? 0 : MF_DISABLED | MF_GRAYED), ID_CMD_COPY, "Copy\tCtrl+C");
		uAppendMenu(menu, MF_STRING | (b_original && is_enabled() && ilo_get_committed_result() &&
            m_ptag_result && m_ptag_result->tag_entry && !m_ptag_result->tag_entry->freeze_tag_name ?
            0 : MF_DISABLED | MF_GRAYED), ID_CMP_COPY_ORI, "Keep original values (all tracks)");
		uAppendMenu(menu, MF_STRING | (bselected && b_leadin && is_enabled() ? 0 : MF_DISABLED | MF_GRAYED), ID_CMD_EDIT, "&Edit");
		uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		uAppendMenu(menu, MF_STRING | (is_enabled() ? 0 : MF_DISABLED | MF_GRAYED), ID_CMD_APPLY, "&Apply");
		int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, point.x, point.y, 0, wnd, 0);
		DestroyMenu(menu);

        if (!cmd || !live() || !::IsWindow(wnd) || g_discogs->locked_tag_generation ||
            discogger_write_safety::physical_write_gate().busy() ||
            m_isel != tag_index || st_preview_current_tab != tab ||
            ilo_get_committed_result() != source || m_ptag_result != draft ||
            m_ui_list.GetItemCount() != count || m_ui_list.GetSelectedCount() != selected ||
            m_ui_list.GetFirstSelected() != first ||
            source->tag_entry != source_copy->tag_entry || draft->tag_entry != draft_copy->tag_entry ||
            !tag_preview_values_equal(*source, *source_copy) ||
            !tag_preview_values_equal(*draft, *draft_copy) ||
            !same_original(*source, *source_copy) || !same_original(*draft, *draft_copy) ||
            approvals != flags(*source)) return false;
		context_menu_switch(wnd, point, is_results, cmd, selmask /*,ilist*/);
	}
	catch (...) {}
	return false;
}

bool CPreviewLeadingTagDialog::context_menu_switch(HWND wnd, POINT point, bool is_files, int cmd, bit_array_bittable selmask /*, CListControlOwnerData* ilist*/ ) {

    const auto owner = preview_owner_ticket();
    auto* parent = g_discogs ? g_discogs->preview_tags_dialog : nullptr;
    const auto parent_owner = parent ? parent->preview_owner_ticket() : discogger_ui::preview_owner_ticket{};
    const auto writer = m_tag_writer;
    const auto live = [&]() noexcept {
        return !owner.expired() && !parent_owner.expired() && g_discogs &&
            g_discogs->preview_modal_tag_dialog == this && g_discogs->preview_tags_dialog == parent &&
            ::IsWindow(m_hWnd) && ::IsWindow(parent->m_hWnd) && m_tag_writer == writer &&
            parent->IsForWriter(writer);
    };
    if (!cmd || !live() || !writer || g_discogs->locked_tag_generation ||
        discogger_write_safety::physical_write_gate().busy()) return false;
    const auto source = ilo_get_committed_result();
    const auto draft = m_ptag_result;
    if (!source || !draft || !draft->tag_entry) return false;
	size_t isel = m_ui_list.GetFirstSelected();
    const bool valid_selection = m_ui_list.GetSelectedCount() != 0 && isel < m_ui_list.GetItemCount();
    const auto row = m_isel;
    const auto tab = st_preview_current_tab;

	switch (cmd)
	{

	case ID_CMD_EDIT:
        if (!valid_selection || !is_enabled() || tab != 0 || draft->tag_entry->freeze_tag_name) return false;
		static_cast<ILOD_preview_leading*>(this)->TriggerAction();
		return true;

	case ID_CMD_COPY: {
        if (!valid_selection) return false;
		pfc::string8 out;
		m_ui_list.GetSubItemText(isel, 2, out);
        if (!live() || m_isel != row || st_preview_current_tab != tab ||
            m_ui_list.GetFirstSelected() != isel ||
            ilo_get_committed_result() != source || m_ptag_result != draft) return false;

		ClipboardHelper::OpenScope scope;
		scope.Open(core_api::get_main_window());
		ClipboardHelper::SetString(out);
		scope.Close();

		return true;
	}
	case ID_CMD_APPLY:
        if (!is_enabled()) return false;
		push_updates();
		return true;

	case ID_CMP_COPY_ORI: {
        if (!is_enabled() || tab != 2 || draft->tag_entry->freeze_tag_name) return false;
		static_cast<ILOD_preview_leading*>(this)->CopyFromOriginal();
		return true;
	}

	default: {
		//..
	}
	}
	return false;
}

LRESULT CPreviewLeadingTagDialog::OnContextMenu(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled) {

	HWND hwndCtrl = (HWND)wParam;
	size_t iItem = m_ui_list.GetFirstSelected();

	context_menu_show(hwndCtrl, iItem, lParam);
	return FALSE;
}

namespace {
int review_logical_width(int width, int minimum, int fallback) {
    if (width <= 0) return fallback;
    return (std::min)(4096, (std::max)(minimum, width));
}
int review_pixel_width(int logical, int dpi, int minimum, int fallback) {
    return MulDiv(review_logical_width(logical, minimum, fallback), dpi, 96);
}
int review_saved_width(int pixels, int dpi, int minimum, int fallback) {
    return review_logical_width(MulDiv(pixels, 96, dpi), minimum, fallback);
}
}

void CPreviewLeadingTagDialog::update_list_width() {
    CRect rc;
    ::GetClientRect(m_ui_list, &rc);
    const int logical_width = MulDiv(rc.Width(), 96, m_layout_dpi_x);
    const int track_width = (std::min)(260, (std::max)(150, (logical_width - ORD_COL_DEF_WITH) / 3));
    m_ui_list.ResizeColumn(0, review_pixel_width(ORD_COL_DEF_WITH, m_layout_dpi_x, 25, 40), true);
    m_ui_list.ResizeColumn(1, review_pixel_width(track_width, m_layout_dpi_x, 80, 150), true);
}

inline void CPreviewLeadingTagDialog::load_column_layout() {
    if (CONF.preview_leading_tags_dlg_cols_width != 0) {
        m_ui_list.ResizeColumn(0, review_pixel_width(LOWORD(CONF.preview_leading_tags_dlg_cols_width),
            m_layout_dpi_x, 25, 40), true);
        m_ui_list.ResizeColumn(1, review_pixel_width(HIWORD(CONF.preview_leading_tags_dlg_cols_width),
            m_layout_dpi_x, 80, 150), true);
    } else {
        update_list_width();
    }
}

inline bool CPreviewLeadingTagDialog::build_current_cfg(int& out) {
    if (!::IsWindow(m_ui_list.m_hWnd)) return false;
    const int first = m_ui_list.GetHeaderItemWidth(0);
    const int track = m_ui_list.GetHeaderItemWidth(1);
    if (first <= 0 || track <= 0) return false;
    // The existing loader treats the packed widths as 96-DPI units.
    // Normalize on save too, using the same DPI as the initial layout.
    out = static_cast<int>(MAKELPARAM(review_saved_width(first, m_layout_dpi_x, 25, 40),
        review_saved_width(track, m_layout_dpi_x, 80, 150)));
    return out != CONF.preview_leading_tags_dlg_cols_width;
}

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
void CPreviewLeadingTagDialog::runner_qa_layout() {
    const auto check = [](bool ok) {
        if (!ok) throw std::runtime_error("Native tag review column scale regression failed.");
    };
    for (int dpi : {96, 120, 144, 192}) {
        for (int width : {25, 40, 80, 150, 260, 4096}) {
            const int pixels = review_pixel_width(width, dpi, 25, 40);
            check(review_saved_width(pixels, dpi, 25, 40) == width);
        }
        check(review_pixel_width(0, dpi, 25, 40) == MulDiv(40, dpi, 96));
        check(review_pixel_width(65535, dpi, 80, 150) == MulDiv(4096, dpi, 96));
        check(review_saved_width(1, dpi, 80, 150) == 80);
    }
}
#endif

void CPreviewLeadingTagDialog::pushcfg() {
	int newwidths = 0;
	if (build_current_cfg(newwidths)) {
		CONF.save_preview_modal_tab_widths(newwidths);
	}
}
