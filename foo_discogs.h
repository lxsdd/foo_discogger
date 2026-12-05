#pragma once

#pragma warning(disable:4996)

#include <cstdint>
#include "version.h"
#include "discogs.h"
#include "tags.h"
#include "error_manager.h"
#include "prompt_dialog.h"
#include "string_encoded_array.h"
#include "art_download_attribs.h"

using namespace Discogs;

const UINT WM_CUSTOM_ANV_CHANGED = WM_USER + 100;
const UINT WM_CUSTOM_VA_AS_MA_RESET = WM_USER + 101;


class foo_discogs_threaded_locked_process_callback;
class CFindReleaseDialog;
class CFindReleaseArtistDialog;
class CTrackMatchingDialog;
struct artwork_request_settings;
namespace discogger_write_safety { class artwork_journal; class artwork_batch_plan; }
class CPreviewTagsDialog;
class CPreviewLeadingTagDialog;
class CTagMappingDialog;
class CTagCreditDialog;
class CConfigurationDialog;
class CUpdateArtDialog;
class CUpdateTagsDialog;
class contextmenu_discogs;
class process_release_callback;
class get_artist_process_callback;
class get_multi_artists_process_callback;
class search_artist_process_callback;
class edit_complete;

inline HFONT g_hFont;
inline HFONT g_hFontTabs;

class foo_discogs : public ErrorManager
{
public:

	class ui_v2_config_callback : public ui_config_callback {
		ui_v2_config_callback(foo_discogs* pdiscogs) : p_discogs(pdiscogs) {};
		virtual void ui_fonts_changed() override;
		virtual void ui_colors_changed() override;

	private:
		foo_discogs* p_discogs/* = nullptr*/;

	friend class foo_discogs;
	};

	ui_v2_config_callback* ui_v2_cfg_callback = nullptr;
	void notify(const GUID& p_what, t_size p_param1, const void* p_param2, t_size p_param2size);

#ifdef CUI_CALLBACK
	//todo
	class cui_v2_common_callback : public cui::fonts::common_callback {
	public:
		virtual void on_font_changed(uint32_t changed_items_mask) const override;
	};

	service_ptr_t<cui::fonts::manager> m_cui_mng;
	cui_v2_common_callback* m_cui_v2_common_callback = nullptr;
#endif

	enum discog_web_page
	{
		ARTIST_PAGE,
		ARTIST_ART_PAGE,
		RELEASE_PAGE,
		MASTER_RELEASE_PAGE,
		LABEL_PAGE,
		ALBUM_ART_PAGE,
	};

	HICON icon = nullptr;

	CFindReleaseDialog *find_release_dialog = nullptr;
	CFindReleaseArtistDialog* find_release_artist_dialog = nullptr;
	CTrackMatchingDialog *track_matching_dialog = nullptr;
	CPreviewTagsDialog *preview_tags_dialog = nullptr;
	CPreviewLeadingTagDialog*preview_modal_tag_dialog = nullptr;
	CTagMappingDialog *tag_mappings_dialog = nullptr;
	CTagCreditDialog *tag_credit_dialog = nullptr;
	CConfigurationDialog *configuration_dialog = nullptr;

	std::mutex locked_tag_generation_rw_mutex;
	bool locked_tag_generation = false;

	size_t locked_operation = 0;
	std::mutex create_match_tracking_mutex;
	bool locked_create_match_tracking = false;
	std::map<std::string, foo_discogs_threaded_locked_process_callback*> vlocked;
	std::mutex locked_operation_rw_mutex;
	std::condition_variable condition_variable;
	std::mutex mx_cancel;

	foo_discogs_threaded_locked_process_callback* locked_process_callback = nullptr;

	size_t write_tag_locked_operation = 0;
	std::mutex write_tag_locked_operation_rw_mutex;
	std::vector<pfc::string8> vArtistLoadReleasesTasks;
	std::mutex  mx_vArtistLoadReleasesTasks;

	//tree, will crash locked and called from the same thread
	std::mutex tree_locked_mutex;

	void save_album_art(Release_ptr &release, metadb_handle_ptr item, art_download_attribs ada, pfc::array_t<GUID> album_art_ids, bit_array_bittable &saved_mask, pfc::array_t<pfc::string8> &done_files, std::map<pfc::string8, MemoryBlock> &done_fetches, threaded_process_status &p_status, abort_callback &p_abort, const artwork_request_settings& request, discogger_write_safety::artwork_journal* journal, discogger_write_safety::artwork_batch_plan* plan);
	void save_artist_art(Release_ptr &release, metadb_handle_ptr item, art_download_attribs ada, pfc::array_t<GUID> album_art_ids, bit_array_bittable& saved_mask, pfc::array_t<pfc::string8> &done_files, std::map<pfc::string8, MemoryBlock>& done_fetches, threaded_process_status &p_status, abort_callback &p_abort, const artwork_request_settings& request, discogger_write_safety::artwork_journal* journal, discogger_write_safety::artwork_batch_plan* plan);
	void save_artist_art(pfc::array_t<Artist_ptr> &artists, Release_ptr &release, metadb_handle_ptr item, art_download_attribs ada, pfc::array_t<GUID> album_art_ids, bit_array_bittable& saved_mask, pfc::array_t<pfc::string8> &done_files, std::map<pfc::string8, MemoryBlock>& done_fetches, threaded_process_status &p_status, abort_callback &p_abort, const artwork_request_settings& request, discogger_write_safety::artwork_journal* journal, discogger_write_safety::artwork_batch_plan* plan);

	void fetch_image(MemoryBlock &buffer, Image_ptr &image, abort_callback &p_abort);
	void write_image(const MemoryBlock &buffer, const pfc::string8 &full_path, abort_callback &p_abort, discogger_write_safety::artwork_journal* journal = nullptr);
	void embed_image(const MemoryBlock &buffer, metadb_handle_ptr item, GUID embed_guid, abort_callback &p_abort, discogger_write_safety::artwork_journal* journal = nullptr);

	bool gave_oauth_warning = false;

	foo_discogs();
	~foo_discogs();

	service_ptr_t<titleformat_object> release_name_script;

	service_ptr_t<titleformat_object> dc_artist_id_script;

	service_ptr_t<titleformat_object> dc_release_id_script;

	void item_display_web_page(const metadb_handle_ptr item, discog_web_page web_page);
	bool item_has_tag(const metadb_handle_ptr item, const char *tag, const char *backup_tag=nullptr);
	bool some_item_has_tag(const metadb_handle_list items, const char *tag);

	bool file_info_get_tag(const metadb_handle_ptr item, file_info &finfo, const char* tag, pfc::string8 &value, const char *backup_tag=nullptr);
	const ReleaseDisc_ptr& get_discogs_disc(const Release_ptr &release, size_t pos, size_t &track_num);
};

inline bool g_os_is_wine = false;

inline foo_discogs* g_discogs = nullptr;
inline CPromptDialog *g_pprompt_dlg = nullptr;

inline HICON g_hIcon_quian;
inline HBITMAP g_hIcon_rec;

enum class PreView :int { Normal = 0, Diff, Original, Dbg, Undef };
inline pfc::string8 preview_to_label(PreView pv) { return pv == PreView::Normal ? "Results" : pv == PreView::Diff ? "Difference" :
	pv == PreView::Original ? "Original" : pv == PreView::Dbg ? "Debug" : "Undefine"; }

enum class updRelSrc { Artist, Releases, Filter, ArtistList, ArtistListCheckExact, ArtistProfile, ArtistSearch, Undef, UndefFast, ArtistSearchAT };

class cupdRelSrc {

public:

	cupdRelSrc(updRelSrc src) : src(src), extended(false), oninit(false) {};

	friend bool operator == (const cupdRelSrc& lhs, const cupdRelSrc& rhs);
	friend bool operator == (const cupdRelSrc& lhs, const updRelSrc& rhs);
	// implicit conversion
	updRelSrc operator ()() const { return src; }
	operator updRelSrc() const { return src; }
	updRelSrc get_src() { return src; }

	std::uint64_t profile_ticket = 0;
	bool extended;
	bool oninit;

private:

	updRelSrc src;

};

inline bool operator==(const cupdRelSrc& lhs, const cupdRelSrc& rhs) { return lhs.src == rhs.src; }
inline bool operator==(const cupdRelSrc& lhs, const updRelSrc& rhs) { return lhs.src == rhs; }
inline bool operator!=(const cupdRelSrc& lhs, const cupdRelSrc& rhs) { return !(lhs == rhs); }
inline bool operator!=(const cupdRelSrc& lhs, const updRelSrc& rhs) { return !(lhs == rhs); }
