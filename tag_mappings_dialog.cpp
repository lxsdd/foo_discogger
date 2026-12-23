#include "stdafx.h"
#include "discogger_tooltips.h"
#include <fcntl.h>
#include <io.h>
#include <fstream>
#include <memory>
#include <cstring>
#include "discogger_mapping_snapshot.h"

#include "helpers/DarkMode.h"

#include "tags.h"
#include "db_fetcher_component.h"
#include "yesno_dialog.h"
#include "preview_dialog.h"
#include "utils_import_export_dialog.h"
#include "yesno_dialog.h"
#include "tag_mappings_dialog.h"

// {A84411C5-16F9-408D-A916-4DA40AC3196D}
static const GUID guid_cfg_dialog_position_tag_mapping_dlg = { 0xa84411c5, 0x16f9, 0x408d, { 0xa9, 0x16, 0x4d, 0xa4, 0xa, 0xc3, 0x19, 0x6d } };
static cfgDialogPosition cfg_dialog_position_tag_mapping_dlg(guid_cfg_dialog_position_tag_mapping_dlg);

#define WRITE_UPDATE_COL_WIDTH  85

inline void CTagMappingDialog::load_column_layout() {

	if (conf.edit_tags_dialog_col1_width != 0) {
		const SIZE DPI = QueryScreenDPIEx();
		m_tag_list.ResizeColumn(0, MulDiv(conf.edit_tags_dialog_col1_width, DPI.cx, 96), true);
		m_tag_list.ResizeColumn(1, MulDiv(conf.edit_tags_dialog_col2_width, DPI.cx, 96), true);
		m_tag_list.ResizeColumn(2, MulDiv(conf.edit_tags_dialog_col3_width, DPI.cx, 96), true);
	}
	else {
		update_list_width();
	}
}

inline bool CTagMappingDialog::build_current_cfg() {

	bool bres = false;

	int width1 = m_tag_list.GetColumnWidthF(0);
	int width2 = m_tag_list.GetColumnWidthF(1);
	int width3 = m_tag_list.GetColumnWidthF(2);

	if ((width1 != conf.edit_tags_dialog_col1_width ||
		width2 != conf.edit_tags_dialog_col2_width ||
		width3 != conf.edit_tags_dialog_col3_width)) {

		conf.edit_tags_dialog_col1_width = width1;
		conf.edit_tags_dialog_col2_width = width2;
		conf.edit_tags_dialog_col3_width = width3;
		bres |= true;
	}

	pfc::string8 hl_word;
	uGetDlgItemText(m_hWnd, IDC_EDIT_TAG_MATCH_HL, hl_word);
	if (stricmp_utf8(hl_word, conf.edit_tags_dlg_hl_keyword)) {
		conf.edit_tags_dlg_hl_keyword = hl_word;
		bres |= true;
	}
	return bres;
}

bool CTagMappingDialog::check_mapping_changed() {

	bool mapping_changed = cfg_tag_mappings.get_count() != m_ptag_map->get_count();
	if (!mapping_changed) {
		for (unsigned int i = 0; i < cfg_tag_mappings.get_count(); i++) {

			auto saved_mapping = cfg_tag_mappings[i]; // SDK cfg_objList returns a value snapshot.
			if (!saved_mapping.equals(m_ptag_map->get_item(i))) {
				mapping_changed = true;
				break;
			}
		}
	}
	return mapping_changed;
}

void CTagMappingDialog::on_mapping_changed(bool changed) {
	::EnableWindow(uGetDlgItem(IDC_APPLY), changed);
}

void CTagMappingDialog::pushcfg() {

	if (build_current_cfg()) {

		//todo:
		//ref (patch 1.0.21.1, CFG_ALT_WRITE_FLAGS) - applymapping
		//conf.alt_write_flags = CONF.alt_write_flags;

		conf.alt_write_flags = CONF.alt_write_flags;

		CONF.save(CConf::cfgFilter::TAG, conf);
		CONF.load();
	}
}

void CTagMappingDialog::UpdateAltMode(bool erase) {

	showtitle();

	if (g_discogs) {

		conf.alt_write_flags = awt_update_mod_flag(/*fromFlag*/true);
	}

	copy_tag_mappings(m_ptag_map);

	if (erase) {
		m_tag_list.ReloadItems(bit_array_true());
	}
}

LRESULT CTagMappingDialog::OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
    discogger_help::install(m_hWnd, IDD_DIALOG_TAG_MAPPINGS);

	SetIcon(g_discogs->icon);
	UpdateAltMode();

	conf = CONF;

	HWND hwnd_tag_credits = uGetDlgItem(IDC_SPLIT_BTN_TAG_CAT_CREDIT);
	HWND hwnd_tag_id3 = uGetDlgItem(IDC_SPLIT_BTN_TAG_ID3_ADD_NEW);

	::ShowWindow(hwnd_tag_id3, SW_SHOW);
	::ShowWindow(hwnd_tag_credits, SW_HIDE);
	//darkmode
	m_dark.AddDialog(m_hWnd);
	HWND listctrl = uGetDlgItem(IDC_TAG_LIST);

	m_tag_list.CreateInDialog(*this, IDC_TAG_LIST);
	m_tag_list.InitializeHeaderCtrl(HDS_DRAGDROP);

	const SIZE DPI = QueryScreenDPIEx();
	m_tag_list.AddColumn("Tag Name", 10);
	m_tag_list.AddColumn("Formatting String", 10);
	m_tag_list.AddColumn("Action", MulDiv(WRITE_UPDATE_COL_WIDTH, DPI.cx, 96) );
	m_tag_list.SetRowStyle(conf.list_style);

	HWND wnd_hledit = GetDlgItem(IDC_EDIT_TAG_MATCH_HL);
	cewb_highlight.SubclassWindow(wnd_hledit);
	cewb_highlight.SetEnterEscHandlers();

	uSetWindowText(wnd_hledit, conf.edit_tags_dlg_hl_keyword);

	subclass_hyper_link_help_syntax(m_help_link, GetDlgItem(IDC_SYNTAX_HELP), m_dark.IsDark());

	DlgResize_Init(mygripp.enabled, true); 
	cfg_dialog_position_tag_mapping_dlg.AddWindow(m_hWnd);

	//dark mode
	m_dark.AddControls(m_hWnd);

	CustomFont(m_hWnd, HIWORD(conf.custom_font));

	load_column_layout();
	show();

	on_mapping_changed(false);
	::uPostMessage(m_hWnd, WM_NEXTDLGCTL, (WPARAM)(HWND)GetDlgItem(IDC_APPLY), TRUE);

	return FALSE;
}

bool CTagMappingDialog::update_tag(int pos, const tag_mapping_entry *entry) {

	if (!(*m_ptag_map)[pos].equals(*entry)) {

		m_ptag_map->replace_item(pos, *entry);
		m_tag_list.InvalidateRect(m_tag_list.GetItemRect(pos), true);
		return true;
	}
	return false;
}

bool CTagMappingDialog::update_freezer(int pos, bool enable_write, bool enable_update) {

	bool bchanged = false;
	tag_mapping_entry& entry = (*m_ptag_map)[pos];

	if (!STR_EQUAL(TAG_RELEASE_ID, entry.tag_name.get_ptr())) {
		if (!(entry.enable_write == enable_write) &&
			!(entry.enable_update == enable_update)) {
			entry.enable_write = enable_write;
			entry.enable_update = enable_update;
			update_tag(pos, &entry);
			return true;
		}
		return false;
	}

	for (size_t walk = 0; walk < m_ptag_map->get_count(); walk++) {

		tag_mapping_entry& entry = (*m_ptag_map)[walk];

		bool bwalk_update = false;
		if (entry.freeze_tag_name) {
			if (STR_EQUAL(TAG_RELEASE_ID, entry.tag_name.get_ptr())) {
				if (!enable_write)
					break;
			}
			bwalk_update = entry.enable_write != enable_write;
			bwalk_update |= entry.enable_update != enable_update;

			if (bwalk_update) {
				entry.enable_write = enable_write;
				entry.enable_update = enable_update;
			}
		}

		if (bwalk_update) {
			m_tag_list.InvalidateRect(m_tag_list.GetItemRect(walk), true);
			bchanged |= bwalk_update;
		}
	}
	return bchanged;
}

void CTagMappingDialog::update_list_width() {
	CRect client_rectangle;
	::GetClientRect(m_tag_list, &client_rectangle);

	int c1, c2, c3;
	int width = client_rectangle.Width();

	width -= WRITE_UPDATE_COL_WIDTH;
	c1 = width / 3;
	c2 = width / 3 * 2 - GetSystemMetrics(SM_CXVSCROLL);;
	c3 = WRITE_UPDATE_COL_WIDTH;

	m_tag_list.ResizeColumn(0, c1, true);
	m_tag_list.ResizeColumn(1, c2, true);
	m_tag_list.ResizeColumn(2, c3, true);
}

void CTagMappingDialog::applymappings() {

	bool only_save_conf = false;

	{
		std::lock_guard<std::mutex> guard(g_discogs->locked_tag_generation_rw_mutex);
		if (g_discogs->locked_tag_generation) {
			log_msg("tag generation is busy, try applying the mapping later.");
			//return;
			only_save_conf = true;
		}
		else {
			set_cfg_tag_mappings(m_ptag_map);
		}
	}

	auto old_awf = CONF.alt_write_flags;
	auto new_awf = awt_update_mod_flag(false);

	if (old_awf != new_awf) {
		//todo:
		//ref (patch 1.0.21.1, CFG_ALT_WRITE_FLAGS) - pushcfg
		conf.alt_write_flags = new_awf;
		//
		CONF.save(CConf::cfgFilter::TAG, CONF, CFG_ALT_WRITE_FLAGS);
	}

	if (only_save_conf) {
		//
		return;
		//
	}

	if (g_discogs->preview_tags_dialog) {
		CPreviewTagsDialog* dlg = g_discogs->preview_tags_dialog;
		if (dlg->is_enabled()) {

			dlg->spawn_generate_tag_mappings();
		}
	}
}

void CTagMappingDialog::add_new_tag(size_t pos, tag_mapping_entry entry) {

	if (pos == ~0) {
		entry.guid_tag = pfc::createGUID();
		entry.tag_name = "[tag name]";
		entry.formatting_script = "[formatting string]";
		entry.enable_write = true;
		entry.enable_update = false;
		entry.freeze_tag_name = false;
		entry.freeze_update = false;
		entry.freeze_write = false;
	}

	size_t index = m_ptag_map->add_item(*entry.clone());

	m_tag_list.OnItemsInserted(index, 1, true);
	m_tag_list.EnsureItemVisible(index, true);
	on_mapping_changed(check_mapping_changed());

	return;
}

void CTagMappingDialog::showtitle() {
	if (CONF.awt_get_alt_mode()) { uSetWindowText(m_hWnd, "Tag Mapping (PWT)"); }
	else { uSetWindowText(m_hWnd, "Tag Mapping"); }
}

LRESULT CTagMappingDialog::OnOk(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
	applymappings();
	destroy();
	return TRUE;
}

LRESULT CTagMappingDialog::OnApply(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
	applymappings();
	on_mapping_changed(check_mapping_changed());

	return FALSE;
}

LRESULT CTagMappingDialog::OnCancel(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
	conf = CONF;
	destroy();
	return TRUE;
}

LRESULT CTagMappingDialog::OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/) {
	if (m_tag_list.TableEdit_IsActive()) {
		m_tag_list.TableEdit_Abort(false);
	}
	pushcfg();
	cfg_dialog_position_tag_mapping_dlg.RemoveWindow(m_hWnd);
	return FALSE;
}

LRESULT CTagMappingDialog::OnDefaults(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {

	CYesNoApiDialog yndlg;
	auto res = yndlg.query(m_hWnd, { "Tag mapping configuration", "Replace current configuration ?" });

	if (res) {

		switch (wID) {
		case 0:
			copy_default_tag_mappings(m_ptag_map);
			break;
		case 1:
			//all id3
			copy_id3_default_tag_mappings(m_ptag_map, false, false);
			break;
		case 2:
			//mp3 ms explorer set
			copy_id3_default_tag_mappings(m_ptag_map, true, false);
			break;
		}

		m_tag_list.OnItemsInserted(0, m_ptag_map->get_count(), false);
		m_tag_list.EnsureItemVisible(0, false);

		on_mapping_changed(check_mapping_changed());
	}
	return FALSE;
}

namespace {
using namespace discogger_mapping;
bool valid_utf8_mapping_text(const std::string& text) {
    // Jansson validates UTF-8 without changing bytes. Do not retain a
    // JSON object or a reference to an imported temporary string.
    json_t* value = json_string(text.c_str());
    if (!value) return false;
    json_decref(value);
    return text.find('\0') == std::string::npos;
}
bool import_json_rows(const std::string& bytes, std::vector<tag_mapping_entry>& rows) {
    json_error_t error = {};
    auto view = std::string_view(bytes);
    if (view.substr(0, 3) == "\xEF\xBB\xBF") view.remove_prefix(3);
    const auto release_json = [](json_t* v) { if (v) json_decref(v); };
    std::unique_ptr<json_t, decltype(release_json)> root(
        json_loadb(view.data(), view.size(), JSON_REJECT_DUPLICATES, &error), release_json);
    if (!root || !json_is_array(root.get()) || !json_array_size(root.get()) ||
        json_array_size(root.get()) > max_import_rows) return false;
    std::vector<tag_mapping_entry> staged;
    for (size_t i = 0; i < json_array_size(root.get()); ++i) {
        auto* obj = json_array_get(root.get(), i);
        if (!json_is_object(obj)) return false;
        const auto string_field = [&](const char* name) {
            return json_string_value(json_object_get(obj, name));
        };
        const auto guid = string_field("guid");
        const auto name = string_field("name");
        const auto script = string_field("script");
        if (!guid || !mapping_guid_shape(guid) || !name || !valid_mapping_name(name) ||
            !script || std::strlen(script) > max_mapping_script) return false;
        const auto id = pfc::GUID_from_text(pfc::string8(guid));
        if (pfc::guid_equal(id, pfc::guid_null)) return false;
        std::array<bool, 5> flags{};
        const char* labels[] = {"write", "update", "freeze write", "freeze update", "freeze name"};
        for (size_t j = 0; j < flags.size(); ++j) {
            const auto v = string_field(labels[j]);
            if (!v || (std::strcmp(v, "0") && std::strcmp(v, "1"))) return false;
            flags[j] = v[0] == '1';
        }
        // Historical exports include this derived value; older files can
        // omit it. Always derive the live setting from the current profile.
        if (json_object_get(obj, "multivalue")) {
            const auto value = string_field("multivalue");
            if (!value || (std::strcmp(value, "0") && std::strcmp(value, "1"))) return false;
        }
        const size_t expected_fields = json_object_get(obj, "multivalue") ? 9 : 8;
        if (json_object_size(obj) != expected_fields) return false;
        staged.emplace_back(id, name, flags[0], flags[1], flags[2], flags[3], flags[4], script);
    }
    rows.swap(staged);
    return true;
}
bool import_legacy_rows(const std::string& bytes, std::vector<tag_mapping_entry>& rows) {
    std::vector<legacy_mapping_row> decoded;
    if (!parse_legacy_mapping_rows(bytes, decoded)) return false;
    std::vector<tag_mapping_entry> staged;
    for (const auto& row : decoded) {
        if (!valid_utf8_mapping_text(row.name) || !valid_utf8_mapping_text(row.script)) return false;
        auto id = row.guid.empty() ? pfc::guid_null : pfc::GUID_from_text(pfc::string8(row.guid.c_str()));
        // The original pre-GUID and all-zero legacy rows acquire a fresh
        // identity. Modern JSON never permits an absent/null identity.
        if (pfc::guid_equal(id, pfc::guid_null)) id = pfc::createGUID();
        const auto& f = row.flags;
        staged.emplace_back(id, row.name.c_str(), f[0], f[1], f[2], f[3], f[4], row.script.c_str());
    }
    rows.swap(staged);
    return true;
}
}

bool CTagMappingDialog::StageMappingImport(const std::filesystem::path& path,
        const tag_mapping_list_type& existing, bool append,
        std::unique_ptr<tag_mapping_list_type>& output) {
    try {
        // Read a single bounded snapshot: no reopen, partial commit or
        // fallback from a malformed modern JSON document to binary.
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input) return false;
        const auto size = input.tellg();
        if (size <= 0 || size > static_cast<std::streamoff>(max_import_bytes)) return false;
        std::string bytes(static_cast<size_t>(size), '\0');
        input.seekg(0);
        if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) ||
            input.peek() != std::char_traits<char>::eof()) return false;
        std::vector<tag_mapping_entry> incoming;
        if (has_legacy_mapping_prefix(bytes)) {
            if (!import_legacy_rows(bytes, incoming)) return false;
        } else if (!import_json_rows(bytes, incoming)) return false;
        std::vector<tag_mapping_entry> current, merged;
        if (append) {
            if (existing.get_count() > max_import_rows) return false;
            for (size_t i = 0; i < existing.get_count(); ++i)
                current.push_back(existing.get_item_ref(i));
        }
        const auto key = [](const tag_mapping_entry& entry) {
            if (pfc::guid_equal(entry.guid_tag, pfc::guid_null)) return std::string();
            return std::string(pfc::print_guid(entry.guid_tag).c_str());
        };
        const auto equal = [](const tag_mapping_entry& a, const tag_mapping_entry& b) {
            return pfc::guid_equal(a.guid_tag, b.guid_tag) &&
                !std::strcmp(a.tag_name.c_str(), b.tag_name.c_str()) &&
                !std::strcmp(static_cast<const char*>(a.formatting_script),
                             static_cast<const char*>(b.formatting_script)) &&
                a.enable_write == b.enable_write && a.enable_update == b.enable_update &&
                a.freeze_write == b.freeze_write && a.freeze_update == b.freeze_update &&
                a.freeze_tag_name == b.freeze_tag_name;
        };
        if (!stage_import(current, incoming, append, key, equal, merged)) return false;
        auto replacement = std::make_unique<tag_mapping_list_type>();
        for (const auto& row : merged) replacement->add_item(row);
        output.swap(replacement);
        return true;
    } catch (...) {
        return false;
    }
}

LRESULT CTagMappingDialog::OnImport(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
    const pfc::string8 title = wID ? "Append from file..." : "Import from file...";
    std::wstring wfilename;
    pfc::stringcvt::string_wide_from_utf8 wtext(title.get_ptr());
    const TCHAR wfilter[255] = L"Tag Mapping Files (*.tm)\0*.tm\0All Files (*.*)\0*.*\0";
    if (!OpenImportDlg(m_hWnd, (LPCTSTR)const_cast<wchar_t*>(wtext.get_ptr()), wfilter, wfilename))
        return FALSE;
    std::unique_ptr<tag_mapping_list_type> replacement;
    if (!StageMappingImport(wfilename, *m_ptag_map, wID != 0, replacement)) {
        foo_discogs_exception ex("Tag mapping import rejected. The existing mapping list is unchanged.");
        add_error(ex);
        display_errors();
        clear_errors();
        return FALSE;
    }
    if (m_tag_list.TableEdit_IsActive()) m_tag_list.TableEdit_Abort(false);
    // Single ownership publication after full parsing, validation and
    // allocation. Import remains a preview until the user applies it.
    std::unique_ptr<tag_mapping_list_type> previous(m_ptag_map);
    m_ptag_map = replacement.release();
    m_tag_list.OnItemsInserted(0, m_ptag_map->get_count(), false);
    if (m_ptag_map->get_count()) m_tag_list.EnsureItemVisible(0, false);
    on_mapping_changed(check_mapping_changed());
    return TRUE;
}

namespace {
struct export_handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit export_handle(HANDLE h) : value(h) {}
    export_handle(const export_handle&) = delete;
    export_handle& operator=(const export_handle&) = delete;
    bool close() noexcept {
        if (value == INVALID_HANDLE_VALUE) return true;
        const HANDLE h = value;
        value = INVALID_HANDLE_VALUE;
        return CloseHandle(h) != FALSE;
    }
    ~export_handle() { close(); }
};
struct export_temp_file {
    std::filesystem::path path;
    bool owned = false;
    ~export_temp_file() { if (owned) DeleteFileW(path.c_str()); }
};
struct export_target_state {
    bool exists = false;
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
};
bool inspect_export_target(const std::filesystem::path& path, export_target_state& state) {
    export_target_state current;
    export_handle h(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (h.value == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        state = current;
        return true;
    }
    current.exists = true;
    if (GetFileType(h.value) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(h.value, &current.info) ||
        !GetFileInformationByHandleEx(h.value, FileBasicInfo, &current.basic, sizeof(current.basic)) ||
        (current.info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        current.info.nNumberOfLinks != 1) return false;
    state = current;
    return true;
}
bool same_export_target(const export_target_state& a, const export_target_state& b) {
    if (a.exists != b.exists) return false;
    if (!a.exists) return true;
    return a.info.dwVolumeSerialNumber == b.info.dwVolumeSerialNumber &&
        a.info.nFileIndexHigh == b.info.nFileIndexHigh &&
        a.info.nFileIndexLow == b.info.nFileIndexLow &&
        a.info.nFileSizeHigh == b.info.nFileSizeHigh &&
        a.info.nFileSizeLow == b.info.nFileSizeLow &&
        a.info.dwFileAttributes == b.info.dwFileAttributes &&
        a.info.nNumberOfLinks == b.info.nNumberOfLinks &&
        a.basic.LastWriteTime.QuadPart == b.basic.LastWriteTime.QuadPart &&
        a.basic.ChangeTime.QuadPart == b.basic.ChangeTime.QuadPart;
}
int bounded_mapping_dump(const char* buffer, size_t count, void* context) {
    auto& out = *static_cast<std::string*>(context);
    if (out.size() > max_import_bytes || count > max_import_bytes - out.size()) return -1;
    try { out.append(buffer, count); }
    catch (...) { return -1; }
    return 0;
}
bool encode_mapping_export(const tag_mapping_list_type& list, std::string& bytes) {
    if (!list.get_count() || list.get_count() > max_import_rows) return false;
    const auto release_json = [](json_t* v) { if (v) json_decref(v); };
    using json_owner = std::unique_ptr<json_t, decltype(release_json)>;
    json_owner root(json_array(), release_json);
    if (!root) return false;
    std::map<std::string, bool> ids;
    size_t input_bytes = 0;
    for (size_t i = 0; i < list.get_count(); ++i) {
        const auto& row = list.get_item_ref(i);
        const auto guid = std::string(pfc::print_guid(row.guid_tag).c_str());
        const auto name = std::string(row.tag_name.c_str());
        const auto script = std::string(static_cast<const char*>(row.formatting_script));
        if (pfc::guid_equal(row.guid_tag, pfc::guid_null) || !mapping_guid_shape(guid) ||
            !ids.emplace(guid, true).second || !valid_mapping_name(name) ||
            script.size() > max_mapping_script) return false;
        const auto length = guid.size() + name.size() + script.size();
        if (length > max_import_bytes - input_bytes) return false;
        input_bytes += length;
        json_owner object(json_object(), release_json);
        if (!object) return false;
        const auto field = [&](const char* key, const char* value) {
            json_owner text(json_string(value), release_json);
            return text && json_object_set(object.get(), key, text.get()) == 0;
        };
        if (!field("guid", guid.c_str()) || !field("name", name.c_str()) ||
            !field("script", script.c_str()) || !field("multivalue", discogger_is_multivalue_meta(row.tag_name) ? "1" : "0") ||
            !field("write", row.enable_write ? "1" : "0") ||
            !field("update", row.enable_update ? "1" : "0") ||
            !field("freeze write", row.freeze_write ? "1" : "0") ||
            !field("freeze update", row.freeze_update ? "1" : "0") ||
            !field("freeze name", row.freeze_tag_name ? "1" : "0") ||
            json_array_append(root.get(), object.get()) != 0) return false;
    }
    std::string staged;
    if (json_dump_callback(root.get(), bounded_mapping_dump, &staged, JSON_INDENT(5)) != 0) return false;
    std::vector<tag_mapping_entry> roundtrip;
    if (!import_json_rows(staged, roundtrip) || roundtrip.size() != list.get_count()) return false;
    for (size_t i = 0; i < roundtrip.size(); ++i) {
        const auto& original = list.get_item_ref(i);
        const auto& actual = roundtrip[i];
        if (!pfc::guid_equal(original.guid_tag, actual.guid_tag) ||
            std::strcmp(original.tag_name.c_str(), actual.tag_name.c_str()) ||
            std::strcmp(static_cast<const char*>(original.formatting_script),
                        static_cast<const char*>(actual.formatting_script)) ||
            original.enable_write != actual.enable_write ||
            original.enable_update != actual.enable_update ||
            original.freeze_write != actual.freeze_write ||
            original.freeze_update != actual.freeze_update ||
            original.freeze_tag_name != actual.freeze_tag_name) return false;
    }
    bytes.swap(staged);
    return true;
}
}

CTagMappingDialog::mapping_export_result CTagMappingDialog::ExportMappingFile(
        const std::filesystem::path& destination, const tag_mapping_list_type& mappings,
        const std::function<bool()>& confirm_overwrite) {
    using result = mapping_export_result;
    try {
        const auto path = std::filesystem::absolute(destination);
        if (path.filename().empty()) return result::failed;
        export_target_state expected;
        if (!inspect_export_target(path, expected)) return result::failed;
        if (expected.exists && (!confirm_overwrite || !confirm_overwrite())) return result::cancelled;
        std::string bytes;
        if (!encode_mapping_export(mappings, bytes)) return result::failed;
        // Never open the selected target for writing. Reserve our own sibling
        // exclusively, verify its bytes and only then publish with one rename.
        const std::string token = pfc::print_guid(pfc::createGUID()).c_str();
        if (!mapping_guid_shape(token)) return result::failed;
        export_temp_file stage{path.parent_path() / std::filesystem::u8path(".discogger-mapping-" + token + ".pending")};
        if (stage.path == path) return result::failed;
        export_handle file(CreateFileW(stage.path.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
            nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file.value == INVALID_HANDLE_VALUE) return result::failed;
        stage.owned = true;
        const DWORD size = static_cast<DWORD>(bytes.size());
        DWORD written = 0;
        if (!WriteFile(file.value, bytes.data(), size, &written, nullptr) ||
            written != size || !FlushFileBuffers(file.value)) return result::failed;
        LARGE_INTEGER zero{};
        if (!SetFilePointerEx(file.value, zero, nullptr, FILE_BEGIN)) return result::failed;
        std::string readback(bytes.size(), '\0');
        DWORD received = 0;
        if (!ReadFile(file.value, readback.data(), size, &received, nullptr) ||
            received != size || readback != bytes || !file.close()) return result::failed;
        export_target_state current;
        if (!inspect_export_target(path, current) || !same_export_target(expected, current))
            return result::failed;
        // No replace permission for a destination that was originally absent.
        // Existing-file identity checks reduce, but cannot eliminate, the
        // remaining external-writer race between validation and rename.
        const DWORD flags = MOVEFILE_WRITE_THROUGH | (expected.exists ? MOVEFILE_REPLACE_EXISTING : 0);
        if (!MoveFileExW(stage.path.c_str(), path.c_str(), flags)) return result::failed;
        stage.owned = false;
        return result::saved;
    } catch (...) {
        return result::failed;
    }
}

LRESULT CTagMappingDialog::OnExport(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
    std::wstring wfilename;
    const TCHAR filter[255] = L"Tag Mapping Files (*.tm)\0*.tm\0All Files(*.*)\0*.*\0\0";
    if (!OpenExportDlg(m_hWnd, filter, wfilename)) return FALSE;
    const auto result = ExportMappingFile(wfilename, *m_ptag_map, [&] {
        CYesNoApiDialog yndlg;
        return yndlg.query(m_hWnd, { "Export tag mappings", "Overwrite existing file ?" });
    });
    if (result == mapping_export_result::failed) {
        foo_discogs_exception ex("Tag mapping export failed. No replacement was published.");
        add_error(ex);
        display_errors();
        clear_errors();
    }
    return result == mapping_export_result::saved ? TRUE : FALSE;
}

LRESULT CTagMappingDialog::OnEditHLText(WORD wNotifyCode, WORD wID, HWND hWndCtl, BOOL& /*bHandled*/) {

	if (wNotifyCode == EN_CHANGE)
	{
		pfc::string8 hl_str = pfc::stringToLower(trim(pfc::string8(uGetWindowText(hWndCtl).c_str())));
		m_tag_list.SetHLString(hl_str, 1);
	}
	return FALSE;
}

LRESULT CTagMappingDialog::OnBtnRemoveTag(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/) {
	m_tag_list.RequestRemoveSelection();
	return FALSE;
}


LRESULT CTagMappingDialog::OnContextMenu(UINT uMsg, WPARAM wParam, LPARAM lParam) {
	if ((HWND)wParam == m_tag_list) {
		CPoint pt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		pfc::bit_array_bittable selmask = m_tag_list.GetSelectionMask();
		show_context_menu(pt, selmask);
	}
	return FALSE;
}

void CTagMappingDialog::show_context_menu(CPoint& pt, pfc::bit_array_bittable& selmask) {
	try {
		CMenu menu;
		bool bshift = (GetKeyState(VK_SHIFT) & 0x8000) == 0x8000;
		WIN32_OP(menu.CreatePopupMenu());
		enum
		{
			ID_SEL_COUNT = 1,
			ID_WRITE,
			ID_UPDATE,
			ID_UPDATE_AND_WRITE,
			ID_DISABLE,
			ID_RESTORE
		};

		size_t csel = m_tag_list.GetSelectedCount();
		size_t isel = selmask.find_first(true, 0, m_tag_list.GetItemCount());
		if (isel >= m_tag_list.GetItemCount()) return;
		bool ball_freezed = [this, selmask]()->bool
		{
			size_t sel = selmask.find_first(true, 0, m_tag_list.GetItemCount());
			do {
				tag_mapping_entry tmp_entry = m_ptag_map->get_item(sel);
				if (!tmp_entry.freeze_tag_name) {
					return false;
				}
				sel = selmask.find_next(true, sel, m_tag_list.GetItemCount());
			} while (sel < m_tag_list.GetItemCount());
			return true;
		}();

		if (csel >= 0 && isel < m_ptag_map->get_count()) {

			bool single_sel = (csel == 1);
			tag_mapping_entry entry = m_ptag_map->get_item(isel);
			bool sop_w, sop_u, sop_wu, sop_nwu;
			sop_w = sop_u = sop_wu = sop_nwu = single_sel; 
			sop_w &= entry.enable_write && !entry.enable_update;
			sop_u &= !entry.enable_write && entry.enable_update;
			sop_wu &= entry.enable_write && entry.enable_update;
			sop_nwu &= !entry.enable_write && !entry.enable_update;
			bool release_id_mod = single_sel && STR_EQUAL(TAG_RELEASE_ID, entry.tag_name.get_ptr());
			release_id_mod &= !CONF.awt_get_alt_mode();
			bool frozen_mod = single_sel && entry.freeze_tag_name;
			bool nfsop_w, nfsop_u, nfsop_wu, nfsop_nwu;
			nfsop_w = nfsop_u = nfsop_wu = nfsop_nwu = !bshift && (release_id_mod || frozen_mod);
			nfsop_u |= release_id_mod;
			nfsop_nwu |= release_id_mod;
			if (csel > 1) {
				const pfc::stringcvt::string_os_from_utf8 lbl(PFC_string_formatter() << csel << " items selected");
				menu.AppendMenu(MF_STRING | MF_DISABLED | MF_GRAYED, ID_SEL_COUNT, lbl);
				menu.AppendMenu(MF_SEPARATOR);
			}
			menu.AppendMenu(MF_STRING | (sop_w ? MF_CHECKED : 0) | (nfsop_w ? MF_DISABLED | MF_GRAYED : 0), ID_WRITE, TEXT("&Write\tW"));
			menu.AppendMenu(MF_STRING | (sop_u ? MF_CHECKED : 0) | (nfsop_u ? MF_DISABLED | MF_GRAYED : 0), ID_UPDATE, TEXT("&Update\tU"));
			menu.AppendMenu(MF_STRING | (sop_wu ? MF_CHECKED : 0) |	(nfsop_wu ? MF_DISABLED | MF_GRAYED : 0), ID_UPDATE_AND_WRITE, TEXT("Write and upd&ate\tA"));
			menu.AppendMenu(MF_STRING | (sop_nwu ? MF_CHECKED : 0) | (nfsop_nwu ? MF_DISABLED | MF_GRAYED : 0), ID_DISABLE, TEXT("&Disable\tD"));

			//restore item default titleformat menu option
			if (single_sel && !entry.freeze_tag_name) {
				pfc::string8 default_value = get_default_tag(entry.tag_name);
				if (default_value.get_length()) {
					menu.AppendMenu(MF_SEPARATOR);
					menu.AppendMenu(MF_STRING | ((csel == 1) && (STR_EQUAL(default_value, entry.formatting_script))  ? MF_DISABLED | MF_GRAYED : 0),
						ID_RESTORE, TEXT("&Restore default item script\tR"));
				}
			}

			int cmd;
			CMenuDescriptionMap receiver(*this);
			receiver.Set(ID_WRITE, "Write tag.");
			receiver.Set(ID_UPDATE, "Update tag.");
			receiver.Set(ID_UPDATE_AND_WRITE, "Write and update tag.");
			receiver.Set(ID_DISABLE, "Do not write or update tag.");

			cmd = menu.TrackPopupMenu(TPM_LEFTBUTTON | TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, pt.x, pt.y, receiver);

			bool bchanged = false;
			bool bloop, bl_write, bl_update;
			bloop = bl_write = bl_update = false;

			switch (cmd) {
			case ID_RESTORE:
				if (entry.freeze_tag_name) { ; }
				else {
					pfc::string8 default_value = get_default_tag(entry.tag_name);
					if (default_value.get_length()) {
						entry.formatting_script = default_value;
						bchanged = update_tag(isel, &entry);
					}
				}
				break;
			case ID_WRITE:
				bloop = true;
				bl_write = true;
				bl_update = false;
				break;
			case ID_UPDATE:
				bloop = true;
				bl_write = false;
				bl_update = true;
				break;
			case ID_UPDATE_AND_WRITE:
				bloop = true;
				bl_write = true;
				bl_update = true;
				break;
			case ID_DISABLE:
				bloop = true;
				bl_write = false;
				bl_update = false;
				break;
			}
			if (bloop && !(cmd == ID_RESTORE && (csel >= 1))) {

				do {
					entry = m_ptag_map->get_item(isel);
					release_id_mod = STR_EQUAL(TAG_RELEASE_ID, entry.tag_name.get_ptr()) && !bl_write;
					release_id_mod &= !CONF.awt_get_alt_mode();

					if ((entry.freeze_tag_name && bshift && !release_id_mod) || !entry.freeze_tag_name) {

						entry.enable_write = bl_write;
						entry.enable_update = bl_update;
						bchanged |= update_tag(isel, &entry);
					}
					else {
						if (bshift && release_id_mod) {
							entry.enable_write = true;
							entry.enable_update = false;
							bchanged |= update_tag(isel, &entry);
						}
					}
					isel = selmask.find_next(true, isel, m_tag_list.GetItemCount());
				} while (isel < m_tag_list.GetItemCount());
			}

			if (bchanged) {
				on_mapping_changed(check_mapping_changed());
			}
		}
	}
	catch (std::exception const& e) {
		console::complain("Context menu failure", e);
	}
}

LRESULT CTagMappingDialog::OnSplitDropDown(WORD wNotifyCode, WORD wID, HWND hWndCtl, BOOL& /*bHandled*/) {

	CRect rcButton;
	::GetWindowRect(hWndCtl, rcButton);
	if (wID == IDC_SPLIT_BTN_TAG_FILE_DEF)
	{
		POINT pt{0};
		pt.x = rcButton.left;
		pt.y = rcButton.bottom;

		enum { MENU_DEFAULT = 1, MENU_MORE, MENU_EXPORT , MENU_IMPORT, MENU_APPEND, MENU_MORE_ALL_ID3_23 = 10, MENU_MORE_ID3_23_MSEXPLORER };
		HMENU hSplitMenu = CreatePopupMenu();
		HMENU hSplitMenuMore = CreatePopupMenu();

		AppendMenu(hSplitMenu, MF_STRING, MENU_DEFAULT, L"Restore defaults");

		MENUITEMINFO menu_more_info;
		menu_more_info = {};
		menu_more_info.cbSize = sizeof(MENUITEMINFO);
		menu_more_info.fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
		menu_more_info.hSubMenu = hSplitMenuMore;
		wchar_t menu_more_text[] = L"Other defaults...";
		menu_more_info.dwTypeData = menu_more_text;
		menu_more_info.wID = MENU_MORE;
		InsertMenuItem(hSplitMenu, MENU_MORE, true, &menu_more_info);

		const size_t iSubs = 2;
		HMENU submenu_other[iSubs] = {};
		wchar_t submenus_data[iSubs][64] = {
		_T("ID3 template"), _T("ID3 MS Explorer"), };

		MENUITEMINFO submenus_infos[iSubs] = {};
		for (size_t walk_sub = 0; walk_sub < iSubs; walk_sub++) {
			AppendMenu(hSplitMenuMore, MF_STRING, MENU_MORE_ALL_ID3_23 + walk_sub, submenus_data[walk_sub]);
		}

		AppendMenu(hSplitMenu, MF_STRING, MENU_EXPORT, L"Export...");
		AppendMenu(hSplitMenu, MF_STRING, MENU_IMPORT, L"Import...");
		AppendMenu(hSplitMenu, MF_STRING, MENU_APPEND, L"Append from ...");

		int cmd = TrackPopupMenu(hSplitMenu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, m_hWnd, NULL);
		DestroyMenu(hSplitMenu);

		switch (cmd)
		{
		BOOL bDummy;
		case MENU_DEFAULT:
			OnDefaults(0, 0, NULL, bDummy);
			break;
		case MENU_IMPORT:
			OnImport(0, 0, NULL, bDummy);
			break;
		case MENU_EXPORT:
			OnExport(0, 0, NULL, bDummy);
			break;
		case MENU_APPEND:
			OnImport(0, 1, NULL, bDummy);
			break;
		default:
			if (cmd >= MENU_MORE_ALL_ID3_23 && cmd <= MENU_MORE_ID3_23_MSEXPLORER) {
				OnDefaults(0, cmd - MENU_MORE_ALL_ID3_23 + 1, NULL, bDummy);
			}
			break;
		}
	}
	else if (wID == IDC_SPLIT_BTN_TAG_ADD_NEW) {

		POINT pt = {0};
		pt.x = rcButton.left;
		pt.y = rcButton.bottom;

		enum {
			MENU_ADD_NEW = 1,
			MENU_SUB_A = 100, MENU_SUB_B = 200,
			MENU_SUB_C = 300, MENU_SUB_D = 400,
			MENU_SUB_E = 500, MENU_SUB_F = 600,
			MENU_SUB_G = 700, MENU_SUB_H = 800,
		};

		HMENU hSplitMenu = CreatePopupMenu();
		AppendMenu(hSplitMenu, MF_STRING, MENU_ADD_NEW, L"<Add new>");
		size_t csubmenus = 8;
		wchar_t submenus_data[8][64] = {
			_T("Basic"), _T("Label"),
			_T("Id"), _T("Format and series"),
			_T("Community"), _T("Artist"),
			_T("Notes and credit"), _T("Track")
		};
		UINT submenus_ids[8] = {
			MENU_SUB_A, MENU_SUB_B,
			MENU_SUB_C, MENU_SUB_D,
			MENU_SUB_E, MENU_SUB_F,
			MENU_SUB_G, MENU_SUB_H
		};
		pfc::array_t<HMENU> submenus; submenus.resize(csubmenus);
		pfc::array_t<MENUITEMINFO> submenu_infos; submenu_infos.resize(csubmenus);
		for (size_t n = 0; n < csubmenus; n++) {
			submenus[n] = CreatePopupMenu();
			submenu_infos[n] = { 0 };
			submenu_infos[n].cbSize = sizeof(MENUITEMINFO);
			submenu_infos[n].fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
			submenu_infos[n].hSubMenu = submenus[n];
			submenu_infos[n].dwTypeData = submenus_data[n];
			submenu_infos[n].wID = submenus_ids[n];
		}

		pfc::list_t<tag_mapping_entry> tmp_def_mappings;
		copy_default_tag_mappings(&tmp_def_mappings);
		tag_mapping_entry* entry;

		//A BASIC
		size_t item = 0;
		for (size_t n = 0; n < 14; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//B LABEL
		++item;
		for (size_t n = 14; n < 17; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//C IDS
		++item;
		for (size_t n = 17; n < 21; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING | MF_DISABLED | MF_GRAYED, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//D FORMAT, SERIES
		++item;
		for (size_t n = 21; n < 29; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//E COMMUNITY
		++item;
		for (size_t n = 29; n < 36; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//F ARTISTS
		++item;
		for (size_t n = 36; n < 43; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//G NOTES, CREDITS
		++item;
		for (size_t n = 43; n < 52; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//H TRACK
		++item;
		for (size_t n = 52; n < tmp_def_mappings.get_count(); n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		int cmd = TrackPopupMenu(hSplitMenu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, m_hWnd, NULL);
		DestroyMenu(hSplitMenu);

		if (cmd) {
			tag_mapping_entry entry;
			size_t index  = 0;
			bool addnew = cmd == 1;
			if (cmd > 1) { //submenu or <add new>?
				pfc::string8 strcmd = std::to_string(cmd).c_str();
				strcmd = strcmd.subString(strcmd.length() - 2);
				index = atoi(strcmd);
				if (tmp_def_mappings.get_count()) {
					entry = tmp_def_mappings.get_item(index);
					entry.enable_write = true;
				}
			}
			add_new_tag(addnew ? ~0 : index, entry);
		}
	}
	//ID3V23 template
	else if (wID == IDC_SPLIT_BTN_TAG_ID3_ADD_NEW) {

		POINT pt = { 0 };
		pt.x = rcButton.left;
		pt.y = rcButton.bottom;

		enum {
			MENU_ADD_NEW = 1,
			MENU_SUB_A = 100, MENU_SUB_B = 200,
			MENU_SUB_C = 300, MENU_SUB_D = 400,
			MENU_SUB_E = 500, MENU_SUB_F = 600,
			MENU_SUB_G = 700, MENU_SUB_H = 800,
			MENU_SUB_I = 900, MENU_SUB_J = 1000,
		};

		HMENU hSplitMenu = CreatePopupMenu();
		AppendMenu(hSplitMenu, MF_STRING, MENU_ADD_NEW, L"<Add new>");
		size_t csubmenus = 10;
		wchar_t submenus_data[10][64] = {
			_T("Titles"), _T("People && Organization"),
			_T("Counts and Indexes"), _T("Dates"),
			_T("Identifiers"), _T("Flags"),
			_T("Ripping && Encoding"), _T("URL"),
			_T("Style"), _T("Misc")
		};
		UINT submenus_ids[10] = {
			MENU_SUB_A, MENU_SUB_B,
			MENU_SUB_C, MENU_SUB_D,
			MENU_SUB_E, MENU_SUB_F,
			MENU_SUB_G, MENU_SUB_H,
			MENU_SUB_I, MENU_SUB_J
		};
		pfc::array_t<HMENU> submenus; submenus.resize(csubmenus);
		pfc::array_t<MENUITEMINFO> submenu_infos; submenu_infos.resize(csubmenus);
		for (size_t n = 0; n < csubmenus; n++) {
			submenus[n] = CreatePopupMenu();
			submenu_infos[n] = { 0 };
			submenu_infos[n].cbSize = sizeof(MENUITEMINFO);
			submenu_infos[n].fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
			submenu_infos[n].hSubMenu = submenus[n];
			submenu_infos[n].dwTypeData = submenus_data[n];
			submenu_infos[n].wID = submenus_ids[n];
		}

		pfc::list_t<tag_mapping_entry> tmp_def_mappings;
		copy_id3_default_tag_mappings(&tmp_def_mappings, false, true);
		tag_mapping_entry* entry;

		//A TITLES
		size_t item = 0;
		for (size_t n = 0; n < 9; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//B PEOPLE ORGANIZATION
		++item;
		for (size_t n = 9; n < 24; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//C COUNTS INDEXES
		++item;
		for (size_t n = 24; n < 31; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//D DATES
		++item;
		for (size_t n = 31; n < 35; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//E IDENTIFIERS
		++item;
		/*for (size_t n = 24; n < 28; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings->get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}*/
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//F FLAGS
		++item;
		for (size_t n = 35; n < 36; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//G RIPPING ENCODING
		++item;
		for (size_t n = 36; n < 39; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//H URL
		++item;
		for (size_t n = 39; n < 48; n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//I STYLE
		++item;
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		//J MISC
		++item;
		for (size_t n = 48; n < tmp_def_mappings.get_count(); n++) {
			entry = (tag_mapping_entry*)&(tmp_def_mappings.get_item_ref(n));
			uAppendMenu(submenus[item], MF_STRING, submenus_ids[item] + n, entry->tag_name);
		}
		InsertMenuItem(hSplitMenu, submenus_ids[item], true, &submenu_infos[item]);

		int cmd = TrackPopupMenu(hSplitMenu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, m_hWnd, NULL);
		DestroyMenu(hSplitMenu);

		if (cmd) {
			bool addnew = cmd == 1;
			tag_mapping_entry entry;
			size_t index = 0;

			if (cmd > 1) { //submenu or <add new>?
				pfc::string8 strcmd = std::to_string(cmd).c_str();
				strcmd = strcmd.subString(strcmd.length() - 2);
				index = atoi(strcmd);
				if (tmp_def_mappings.get_count()) {
					entry = tmp_def_mappings.get_item(index);
					entry.enable_write = true;
				}
			}
			add_new_tag(addnew ? -1 : index, entry);
		}
	}

	return FALSE;
}
