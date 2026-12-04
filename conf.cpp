#include "stdafx.h"

#include <filesystem>

#include "discogs_interface.h"

#include "conf.h"
#include "cfg_snapshot_ops.h"
#include "discogger_profile_seed.h"
#include "ol_cache.h"
#include "discogger_cache_expiry.h"
#include "utils.h"
#include "utils_path.h"
#include "utils_db.h"

static const GUID guid_cfg_bool_values =
{ 0x22c5b65e, 0x84e8, 0x4d73, { 0xb3, 0xff, 0x34, 0x95, 0x1d, 0x2c, 0x8a, 0x65 } };
static const GUID guid_cfg_int_values =
{ 0x918de111, 0xa72a, 0x4215, { 0xaf, 0xa9, 0x49, 0x7f, 0x42, 0x71, 0x1d, 0x6b } };
static const GUID guid_cfg_string_values =
{ 0x945598de, 0x4895, 0x4894, { 0xb6, 0x88, 0xa6, 0x6f, 0xdb, 0xe1, 0x5, 0xf9 } };

cfg_objList<conf_bool_entry> cfg_bool_entries(guid_cfg_bool_values);
cfg_objList<conf_int_entry> cfg_int_entries(guid_cfg_int_values);
cfg_objList<conf_string_entry> cfg_string_entries(guid_cfg_string_values);

conf_bool_entry make_conf_entry(int i, bool v) {
	conf_bool_entry result = {0};
	result.id = i;
	result.value = v;
	return result;
}

conf_int_entry make_conf_entry(int i, int v) {
	conf_int_entry result = {0};
	result.id = i;
	result.value = v;
	return result;
}

conf_string_entry make_conf_entry(int i, const pfc::string8& v) {
	conf_string_entry result;
	result.id = i;
	result.value = v;
	return result;
}

bool copy_dbf_file(pfc::string8 src_dbpath, pfc::string8 dst_dbpath) {
	try {
		const auto source = std::filesystem::u8path(src_dbpath.c_str());
		const auto destination = std::filesystem::u8path(dst_dbpath.c_str());
		const auto state = discogger_profile_seed::ensure(source, destination);
		if (state == discogger_profile_seed::result::existing) {
			log_msg("existing Discogger profile database preserved");
			return true;
		}
		if (state == discogger_profile_seed::result::installed) return true;
	} catch (...) {
		// Report only the operation, never private profile paths.
	}
	log_msg("Discogger profile database unavailable or invalid; existing data not replaced");
	return false;
}

bool prepare_dbf_and_cache(bool bimport = true) {

	bool bres = true;

	//n8_ -> native_utf8
	pfc::string8 n8_src_path = profile_usr_components_path();
	pfc::string8 n8_dst_path = profile_path("configuration");

	n8_src_path << "\\" << dll_db_filename();
	n8_dst_path << "\\" << dll_db_filename();
	try {

		std::filesystem::path os_src = std::filesystem::u8path(n8_src_path.c_str());
		std::filesystem::path os_dst = std::filesystem::u8path(n8_dst_path.c_str());

		bool b_dst_exists = std::filesystem::exists(os_dst);

		char fullpath[MAX_PATH] = "";
		pfc::stringcvt::convert_wide_to_utf8(fullpath, MAX_PATH, os_dst.wstring().c_str(), MAX_PATH);

		if (b_dst_exists && bimport) {

			//todo: test import definitions

			sqldb db;
			db.open(fullpath, SQLITE_OPEN_READWRITE);
			sqlite3* pDb = db.db_handle();

			char* zErrMsg = 0;
			pfc::string8 sqlcmd;
			sqlcmd << "ATTACH DATABASE \'" << os_src.string().c_str() << "\' AS trg";
			size_t ret = sqlite3_exec(pDb, sqlcmd, NULL, NULL, &zErrMsg);
			sqlcmd = "INSERT INTO trg.def_credit (name, tagtype, guid, titleformat) SELECT name, tagtype, desc, titleformat FROM def_credit WHERE tagtype IS NULL;";
			ret = sqlite3_exec(pDb, sqlcmd, NULL, NULL, &zErrMsg);
			db.close();
		}
		else {

			if (bimport) {
				log_msg("failed to import former foo_discogger.cfg.db values, recreating...");
			}

			// copy database

			bres = copy_dbf_file(n8_src_path, n8_dst_path);

		}
	}
	catch (...) {

		log_msg("unexpected exception installing configuration files");
		return false;

	}

	try {
		//create offline cache folder
		pfc::string8 n8_olPath = profile_path(OC_NAME);
		std::filesystem::path os_olDst = std::filesystem::u8path(n8_olPath.c_str());
		std::filesystem::create_directory(os_olDst);
		bres &= true;
	}
	catch (...) {

		log_msg("unexpected exception creating cache folder");
		return false;
	}

	return bres;
}

bool CConf::load() {

	// Repeated load attempts must not append a second version table.
	vec_specs.clear();
	// vspec vnnn { spec vector, # bools, # ints, # strings };
	bool bres = true;
	vspec v000{ &vec_specs, 0, 0, 0 };
	vspec v204{ &vec_specs, 28, 42, 14 }; // 1.0.4
	vspec v205{ &vec_specs, 24, 39, 15 }; // 1.0.6 + sqlite db
	vspec v206{ &vec_specs, 27, 42, 15 }; // 1.0.8
	vspec v207{ &vec_specs, 27, 50, 15 }; // 1.0.13
	vspec v208{ &vec_specs, 27, 50, 16 }; // 1.0.15
	vspec v209{ &vec_specs, 27, 51, 16 }; // 1.0.16.1
	vspec v210{ &vec_specs, 27, 52, 16 }; // 1.0.21
	vspec v211{ &vec_specs, 27, 52, 17 }; // 1.0.22Beta5
	vspec v212{ &vec_specs, 27, 54, 18 }; // 1.0.22Beta6
	vspec v213{ &vec_specs, 27, 54, 19 }; // 1.0.22Beta14
	vspec v214{ &vec_specs, 27, 55, 19 }; // 1.0.22Beta14
	// Historical save() omitted disk TTL and produced 54-int profiles.
    vspec v215short{ &vec_specs, 27, 54, 20 };
    vspec v215{ &vec_specs, 27, 55, 20 }; // 1.0.22RC3
    vspec v216{ &vec_specs, 27, 56, 20 }; // Discogger TTL

	auto bool_values = cfg_bool_entries.get();
	auto int_values = cfg_int_entries.get();
	auto string_values = cfg_string_entries.get();
	vspec vLoad = { nullptr, bool_values.size(), int_values.size(), string_values.size() };

	// Unknown counts and duplicate IDs are not permission to reset or truncate.
	if (std::find(vec_specs.begin(), vec_specs.end(), vLoad) == vec_specs.end() ||
		!discogger_cfg::unique_ids(bool_values) || !discogger_cfg::unique_ids(int_values) ||
		!discogger_cfg::unique_ids(string_values)) {
		log_msg("Unsupported or ambiguous Discogger configuration; saved settings preserved");
		return false;
	}

	const bool recent_layout = vLoad == v215short || vLoad == v215 || vLoad == v216;
	const auto original_int_count = int_values.size();
	if (recent_layout) {
		// Use the very same field inventory as save(), not a second schema.
		CConf defaults;
		std::vector<conf_bool_entry> expected_bool;
		std::vector<conf_int_entry> expected_int;
		std::vector<conf_string_entry> expected_string;
		defaults.build_snapshots(expected_bool, expected_int, expected_string);
		if (!discogger_cfg::complete_layout(bool_values, expected_bool, {}) ||
			!discogger_cfg::complete_layout(int_values, expected_int, {CFG_DISK_CACHE_EXP, CFG_ARTIST_RELEASE_CACHE_HOURS}) ||
			!discogger_cfg::complete_layout(string_values, expected_string, {})) {
			log_msg("Unsupported recent Discogger configuration IDs; saved settings preserved");
			return false;
		}
	}

	// Complete first-run/recovery prerequisites before mutating saved settings.
	// Existing profile databases are preserved by the no-replace seed helper.
	if (!prepare_dbf_and_cache(false)) return false;

	if (vLoad == v000) {
		console::print("Installing foo_discogger");
		awt_set_alt_mode(false);
		save();
		return true;
	}
	if (recent_layout) {
		for (const auto& entry : bool_values) if (!bool_load(entry)) return false;
		for (const auto& entry : int_values) if (!int_load(entry)) return false;
		for (const auto& entry : string_values) if (!string_load(entry)) return false;
		// Persist only the missing optional IDs, once; no replacement of user values.
		if (int_values.size() != original_int_count)
			cfg_int_entries.set(std::move(int_values));
		log_msg("Loaded recent Discogger configuration by stable IDs");
		return true;
	}
	log_msg("Loaded recognized legacy Discogger configuration");

	// ignore bres while upgrading (loading depricated values will fail)
	for (unsigned int i = 0; i < cfg_bool_entries.get_count(); i++) {
		bool_load(cfg_bool_entries[i]);
	}

	if (vLoad < v206) {

		cfg_bool_entries.add_item(
			make_conf_entry(CFG_AUTO_REL_LOAD_ON_OPEN, auto_rel_load_on_open)
		);
		cfg_bool_entries.add_item(
			make_conf_entry(CFG_AUTO_REL_LOAD_ON_SELECT, auto_rel_load_on_select)
		);
		cfg_bool_entries.add_item(
			make_conf_entry(CFG_PARSE_HIDDEN_MERGE_TITLES, parse_hidden_merge_titles)
		);
	}

	for (unsigned int i = 0; i < cfg_int_entries.get_count(); i++) {
		int_load(cfg_int_entries[i]);
	}

	if (vLoad < v206) {

		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_INDEX_WIDTH, match_discogs_artwork_index_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_MATCH_FILE_ARTWORK_INDEX_WIDTH, match_file_artwork_index_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_PREVIEW_LEADING_TAGS_DLG_COLS_WIDTH, preview_leading_tags_dlg_cols_width)
		);
	}

	if (vLoad < v207) {

		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_TL_RA_WIDTH, match_discogs_artwork_tl_ra_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_TL_TYPE_WIDTH, match_discogs_artwork_tl_type_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_TL_DIM_WIDTH, match_discogs_artwork_tl_dim_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_TL_SAVE_WIDTH, match_discogs_artwork_tl_save_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_TL_OVR_WIDTH, match_discogs_artwork_tl_ovr_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_TL_EMBED_WIDTH, match_discogs_artwork_tl_embed_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISCOGS_ARTWORK_TL_INDEX_WIDTH, match_discogs_artwork_tl_index_width)
		);
		cfg_int_entries.add_item(
			make_conf_entry(CFG_CUSTOM_FONT, custom_font)
		);
	}

	if (vLoad < v210) {
		cfg_int_entries.add_item(
			make_conf_entry(CFG_DISK_CACHE_EXP, disk_cache_exp)
		);
	}

    if (vLoad < v216)
        cfg_int_entries.add_item(make_conf_entry(CFG_ARTIST_RELEASE_CACHE_HOURS, artist_release_cache_hours));

	if (vLoad < v209) {
		cfg_int_entries.add_item(
			make_conf_entry(CFG_ALT_WRITE_FLAGS, alt_write_flags)
		);
	}

	if (vLoad < v212) {
		cfg_int_entries.add_item(
			make_conf_entry(CFG_ON_INIT_QUERY_FLAGS, on_init_query_flags)
		);
	cfg_int_entries.add_item(
			make_conf_entry(CFG_ON_INIT_QUERY_DEF, on_init_query_def)
		);
	}
	if (vLoad < v214) {
		cfg_int_entries.add_item(
			make_conf_entry(CFG_QUERY_MAX, query_max)
		);
	}

	if (vLoad == v204) {

		std::vector<int> vdel = {
			DEPRI_CFG_PREVIEW_DIALOG_SIZE,
			DEPRI_CFG_PREVIEW_DIALOG_POSITION,
			DEPRI_CFG_FIND_RELEASE_DIALOG_SIZE,
			DEPRI_CFG_FIND_RELEASE_DIALOG_POSITION,
			DEPRI_CFG_RELEASE_DIALOG_SIZE,
			DEPRI_CFG_RELEASE_DIALOG_POSITION,
			DEPRI_CFG_EDIT_TAGS_DIALOG_SIZE,
			DEPRI_CFG_EDIT_TAGS_DIALOG_POSITION };

		for (auto deprecated_id : vdel) {
			discogger_cfg::remove_by_id(cfg_int_entries, deprecated_id);
		}
		// Match by ID, never by sorted position; absent legacy IDs are harmless.
		conf_bool_entry legacy = {};
		discogger_cfg::remove_by_id(cfg_bool_entries, DEPRI_CFG_FIND_RELEASE_DIALOG_SHOW_ID);
		if (discogger_cfg::take_by_id(cfg_bool_entries, DEPRI_CFG_SKIP_RELEASE_DLG_IF_MATCHED, legacy) && legacy.value)
			skip_mng_flag |= 1 << 0;
		if (discogger_cfg::take_by_id(cfg_bool_entries, DEPRI_CFG_SKIP_FIND_RELEASE_DLG_IF_IDED, legacy) && legacy.value)
			skip_mng_flag |= 1 << 1;
		if (discogger_cfg::take_by_id(cfg_bool_entries, DEPRI_CFG_SKIP_PREVIEW_DIALOG, legacy) && legacy.value)
			skip_mng_flag |= 1 << 2;
		cfg_int_entries.add_item(make_conf_entry(CFG_DC_DB_FLAG, 0));
		cfg_int_entries.add_item(make_conf_entry(CFG_FIND_RELEASE_FILTER_FLAG, find_release_filter_flag));
		cfg_int_entries.add_item(make_conf_entry(CFG_SKIP_MNG_FLAG, skip_mng_flag));

		cfg_int_entries.add_item(make_conf_entry(CFG_LIST_STYLE, list_style));
		cfg_int_entries.add_item(make_conf_entry(CFG_HISTORY_MAX_ITEMS, history_enabled_max));

		cfg_int_entries.add_item(make_conf_entry(CFG_FIND_RELEASE_DIALOG_FLAG, find_release_dlg_flags));
	}

	//..

	for (unsigned int i = 0; i < cfg_string_entries.get_count(); i++) {
		string_load(cfg_string_entries[i]);
	}

	if (vLoad == v204) {
		cfg_string_entries.add_item(make_conf_entry(CFG_DC_DB_PATH, db_dc_path));
	}

	if (vLoad < v208) {
		cfg_string_entries.add_item(make_conf_entry(CFG_MULTIVALUE_FIELDS, multivalue_fields));
	}

	if (vLoad < v211) {
		cfg_string_entries.add_item(make_conf_entry(CFG_VA_PREFIXES, various_prefixes));
	}
	if (vLoad < v212) {
		cfg_string_entries.add_item(make_conf_entry(CFG_ON_INIT_QUERY_TF, on_init_query_tf));
	}
	if (vLoad < v213) {
		cfg_string_entries.add_item(make_conf_entry(CFG_MA_LINKS, multiple_artists_links));
	}
	if (vLoad < v215) {
		cfg_string_entries.add_item(make_conf_entry(CFG_STATUS_BAR_FORMATTING, pfc::string8((const char*)release_status_bar_info_format_string)));
	}
	//..

	return bres;
}

bool CConf::bool_load(const conf_bool_entry& item) {

	switch (item.id) {
	case CFG_REPLACE_ANVS:
		replace_ANVs = item.value;
		break;
	case CFG_MOVE_THE_AT_BEGINNING:
		move_the_at_beginning = item.value;
		break;
	case CFG_DISCARD_NUMERIC_SUFFIX:
		discard_numeric_suffix = item.value;
		break;
	case CFG_MATCH_TRACKS_USING_DURATION:
		match_tracks_using_duration = item.value;
		break;
	case CFG_MATCH_TRACKS_USING_NUMBER:
		match_tracks_using_number = item.value;
		break;
	case CFG_ASSUME_TRACKS_SORTED:
		assume_tracks_sorted = item.value;
		break;
	case CFG_SAVE_ALBUM_ART:
		save_album_art = item.value;
		break;
	case CFG_SAVE_ARTIST_ART:
		save_artist_art = item.value;
		break;
	case CFG_ALBUM_ART_EMBED:
		embed_album_art = item.value;
		break;
	case CFG_ARTIST_ART_EMBED:
		embed_artist_art = item.value;
		break;
	case CFG_ALBUM_ART_FETCH_ALL:
		album_art_fetch_all = item.value;
		break;
	case CFG_ALBUM_ART_OVERWRITE:
		album_art_overwrite = item.value;
		break;
	case CFG_ARTIST_ART_FETCH_ALL:
		artist_art_fetch_all = item.value;
		break;
	case CFG_ARTIST_ART_OVERWRITE:
		artist_art_overwrite = item.value;
		break;
	case CFG_DISPLAY_EXACT_MATCHES:
		display_exact_matches = item.value;
		break;
	case CFG_ENABLE_AUTOSEARCH:
		enable_autosearch = item.value;
		break;
	//todo: depricated
	case CFG_DISPLAY_ANVS:
		display_ANVs = item.value;
		break;
	case CFG_REMOVE_OTHER_TAGS:
		remove_other_tags = item.value;
		break;
	case CFG_UPDATE_PREVIEW_CHANGES:
		update_tags_preview_changes = item.value;
		break;
	case CFG_UPDATE_TAGS_MANUALLY_PROMPT:
		update_tags_manually_match = item.value;
		break;
	case CFG_PARSE_HIDDEN_AS_REGULAR:
		parse_hidden_as_regular = item.value;
		break;
	case CFG_SKIP_VIDEO_TRACKS:
		skip_video_tracks = item.value;
		break;
	//v200
	case CFG_EDIT_TAGS_DIALOG_SHOW_TM_STATS:
		edit_tags_dlg_show_tm_stats = item.value;
		break;
	case CFG_RELEASE_ENTER_KEY_OVR:
		release_enter_key_override = item.value;
		break;
	//v206
	case CFG_AUTO_REL_LOAD_ON_OPEN:
		auto_rel_load_on_open = item.value;
		break;
	case CFG_AUTO_REL_LOAD_ON_SELECT:
		auto_rel_load_on_select = item.value;
		break;
	case CFG_PARSE_HIDDEN_MERGE_TITLES:
		parse_hidden_merge_titles = item.value;
		break;
	//..
	default:
		return false;
	}
	return true;
}

bool CConf::int_load(const conf_int_entry& item) {

	switch (item.id) {
	case CFG_TAGSAVE_FLAGS:
		tag_save_flags = item.value;
		break;
	case CFG_EDIT_TAGS_DIALOG_COL1_WIDTH:
		edit_tags_dialog_col1_width = item.value;
		break;
	case CFG_EDIT_TAGS_DIALOG_COL2_WIDTH:
		edit_tags_dialog_col2_width = item.value;
		break;
	case CFG_EDIT_TAGS_DIALOG_COL3_WIDTH:
		edit_tags_dialog_col3_width = item.value;
		break;
	case CFG_LAST_CONF_TAB:
		last_conf_tab = item.value;
		break;
	case CFG_PREVIEW_MODE:
		preview_mode = item.value;
		break;
	case CFG_CACHE_MAX_OBJECTS:
		cache_max_objects = item.value;
		break;
	//v200
	case CFG_PREVIEW_TAGS_DIALOG_COL1_WIDTH:
		preview_tags_dialog_col1_width = item.value;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_COL2_WIDTH:
		preview_tags_dialog_col2_width = item.value;
		break;
	case CFG_MATCH_TRACKS_DISCOGS_COL1_WIDTH:
		match_tracks_discogs_col1_width = item.value;
		break;
	case CFG_MATCH_TRACKS_DISCOGS_COL2_WIDTH:
		match_tracks_discogs_col2_width = item.value;
		break;
	case CFG_MATCH_TRACKS_FILES_COL1_WIDTH:
		match_tracks_files_col1_width = item.value;
		break;
	case CFG_MATCH_TRACKS_FILES_COL2_WIDTH:
		match_tracks_files_col2_width = item.value;
		break;
	case CFG_MATCH_TRACKS_DISCOGS_STYLE:
		match_tracks_discogs_style = item.value;
		break;
	case CFG_MATCH_TRACKS_FILES_STYLE:
		match_tracks_files_style = item.value;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_W_WIDTH:
		preview_tags_dialog_w_width = item.value;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_U_WIDTH:
		preview_tags_dialog_u_width = item.value;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_S_WIDTH:
		preview_tags_dialog_s_width = item.value;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_E_WIDTH:
		preview_tags_dialog_e_width = item.value;
		break;
	case CFG_CACHE_OFFLINE_CACHE_FLAG:
		cache_offline_cache_flag = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_RA_WIDTH:
		match_discogs_artwork_ra_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_TYPE_WIDTH:
		match_discogs_artwork_type_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_DIM_WIDTH:
		match_discogs_artwork_dim_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_SAVE_WIDTH:
		match_discogs_artwork_save_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_OVR_WIDTH:
		match_discogs_artwork_ovr_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_EMBED_WIDTH:
		match_discogs_artwork_embed_width = item.value;
		break;
	case CFG_MATCH_FILE_ARTWORK_NAME_WIDTH:
		match_file_artwork_name_width = item.value;
		break;
	case CFG_MATCH_FILE_ARTWORK_DIM_WIDTH:
		match_file_artwork_dim_width = item.value;
		break;
	case CFG_MATCH_FILE_ARTWORK_SIZE_WIDTH:
		match_file_artwork_size_width = item.value;
		break;
	//todo: depri
	case CFG_MATCH_DISCOGS_ARTWORK_STYLE:
		match_discogs_artwork_art_style = item.value;
		break;
	case CFG_MATCH_FILE_ARTWORKS_STYLE:
		match_file_artworks_art_style = item.value;
		break;
	//..
	case CFG_ALBUM_ART_SKIP_DEFAULT_CUST:
		album_art_skip_default_cust = item.value;
		break;
	//v204
	case CFG_EDIT_TAGS_DIALOG_FLAGS:
		edit_tags_dlg_flags = item.value;
		break;
	//v205
	case CFG_DC_DB_FLAG:
		db_dc_flag = item.value;
		break;
	case CFG_FIND_RELEASE_FILTER_FLAG:
		find_release_filter_flag = item.value;
		break;
	case CFG_SKIP_MNG_FLAG:
		skip_mng_flag = item.value;
		break;
	case CFG_LIST_STYLE:
		list_style = item.value;
		break;
	case CFG_HISTORY_MAX_ITEMS:
		history_enabled_max = item.value;
		break;

	case CFG_FIND_RELEASE_DIALOG_FLAG:
		find_release_dlg_flags = item.value;
		break;
	//v206

	case CFG_DISCOGS_ARTWORK_INDEX_WIDTH:
		match_discogs_artwork_index_width = item.value;
		break;
	case CFG_MATCH_FILE_ARTWORK_INDEX_WIDTH:
		match_file_artwork_index_width = item.value;
		break;
	case CFG_PREVIEW_LEADING_TAGS_DLG_COLS_WIDTH:
		preview_leading_tags_dlg_cols_width = item.value;
		break;

	//v207
	case CFG_DISCOGS_ARTWORK_TL_RA_WIDTH:
		match_discogs_artwork_tl_ra_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_TL_TYPE_WIDTH:
		match_discogs_artwork_tl_type_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_TL_DIM_WIDTH:
		match_discogs_artwork_tl_dim_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_TL_SAVE_WIDTH:
		match_discogs_artwork_tl_save_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_TL_OVR_WIDTH:
		match_discogs_artwork_tl_ovr_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_TL_EMBED_WIDTH:
		match_discogs_artwork_tl_embed_width = item.value;
		break;
	case CFG_DISCOGS_ARTWORK_TL_INDEX_WIDTH:
		match_discogs_artwork_tl_index_width = item.value;
		break;

	case CFG_CUSTOM_FONT:
		custom_font = item.value;
		break;

	//v209 (1.0.16.1)
	case CFG_ALT_WRITE_FLAGS:
		alt_write_flags = item.value;
		break;
	//v210 (1.0.21)
	case CFG_DISK_CACHE_EXP:
        disk_cache_exp = item.value;
        break;
    case CFG_ARTIST_RELEASE_CACHE_HOURS:
        artist_release_cache_hours = discogger_cache::artist_hours(item.value);
        break;
	//v212 (1.0.22Beta6)
	case CFG_ON_INIT_QUERY_FLAGS:
		on_init_query_flags = item.value;
		break;
	case CFG_ON_INIT_QUERY_DEF:
		on_init_query_def = item.value;
		break;
	//v214
	case CFG_QUERY_MAX:
		query_max = item.value;
		break;
	//..
	default:
		return false;
	}
	return true;
}

bool CConf::string_load(const conf_string_entry& item) {

	switch (item.id) {
	case CFG_ALBUM_ART_DIRECTORY_STRING:
		album_art_directory_string = item.value;
		break;
	case CFG_ALBUM_ART_FILENAME_STRING:
		album_art_filename_string = item.value;
		break;
	case CFG_ARTIST_ART_DIRECTORY_STRING:
		artist_art_directory_string = item.value;
		break;
	case CFG_ARTIST_ART_FILENAME_STRING:
		artist_art_filename_string = item.value;
		break;
	case CFG_ARTIST_ART_IDS_TF_STRING:
		artist_art_id_format_string = item.value;
		break;
	case CFG_OAUTH_TOKEN:
		oauth_token = item.value;
		break;
	case CFG_OAUTH_TOKEN_SECRET:
		oauth_token_secret = item.value;
		break;
	case CFG_REMOVE_EXCLUDE_TAGS:
		set_remove_exclude_tags(item.value);
		break;
	case CFG_SEARCH_RELEASE_FORMAT_STRING:
		search_release_format_string = item.value;
		break;
	case CFG_SEARCH_MASTER_FORMAT_STRING:
		search_master_format_string = item.value;
		break;
	case CFG_SEARCH_MASTER_SUB_FORMAT_STRING:
		search_master_sub_format_string = item.value;
		break;
	case CFG_DISCOGS_TRACK_FORMAT_STRING:
		release_discogs_format_string = item.value;
		break;
	case CFG_FILE_TRACK_FORMAT_STRING:
		release_file_format_string = item.value;
		break;
		//v200
	case CFG_EDIT_TAGS_DIALOG_HL_KEYWORD:
		edit_tags_dlg_hl_keyword = item.value;
		break;
		//205
	case CFG_DC_DB_PATH:
		db_dc_path = item.value;
		break;
	//v208
	case CFG_MULTIVALUE_FIELDS:
		multivalue_fields = item.value;
		break;
	//v211
	case CFG_VA_PREFIXES:
		various_prefixes = item.value;
		break;
	//v212
	case CFG_ON_INIT_QUERY_TF:
		on_init_query_tf = item.value;
		break;
	//v213
	case CFG_MA_LINKS:
		multiple_artists_links = item.value;
		break;
	//v215
	case CFG_STATUS_BAR_FORMATTING:
		release_status_bar_info_format_string = item.value;
		break;
	//..

	default:
		PFC_ASSERT(false);
	}

	return true;
}
bool CConf::GetFlagVar(int ID, FlgMng& flgmng) {

	auto fit = std::find(vflags.begin(), vflags.end(), ID);

	if (fit != vflags.end()) {

		flgmng = FlgMng(this, ID);
		return true;
	}
	return false;
}

bool CConf::id_to_val_bool(int id, const CConf& in_conf, bool& out, bool assert) {

	switch (id) {
	case CFG_REPLACE_ANVS:
		out = in_conf.replace_ANVs;
		break;
	case CFG_MOVE_THE_AT_BEGINNING:
		out = in_conf.move_the_at_beginning;
		break;
	case CFG_DISCARD_NUMERIC_SUFFIX:
		out = in_conf.discard_numeric_suffix;
		break;
	case CFG_MATCH_TRACKS_USING_DURATION:
		out = in_conf.match_tracks_using_duration;
		break;
	case CFG_MATCH_TRACKS_USING_NUMBER:
		out = in_conf.match_tracks_using_number;
		break;
	case CFG_ASSUME_TRACKS_SORTED:
		out = in_conf.assume_tracks_sorted;
		break;
	case CFG_SAVE_ALBUM_ART:
		out = in_conf.save_album_art;
		break;
	case CFG_SAVE_ARTIST_ART:
		out = in_conf.save_artist_art;
		break;
	case CFG_ALBUM_ART_EMBED:
		out = in_conf.embed_album_art;
		break;
	case CFG_ARTIST_ART_EMBED:
		out = in_conf.embed_artist_art;
		break;
	case CFG_ALBUM_ART_FETCH_ALL:
		out = in_conf.album_art_fetch_all;
		break;
	case CFG_ALBUM_ART_OVERWRITE:
		out = in_conf.album_art_overwrite;
		break;
	case CFG_ARTIST_ART_FETCH_ALL:
		out = in_conf.artist_art_fetch_all;
		break;
	case CFG_ARTIST_ART_OVERWRITE:
		out = in_conf.artist_art_overwrite;
		break;
	case CFG_DISPLAY_EXACT_MATCHES:
		out = in_conf.display_exact_matches;
		break;
	case CFG_ENABLE_AUTOSEARCH:
		out = in_conf.enable_autosearch;
		break;
	//todo: depricated
	case CFG_DISPLAY_ANVS:
		out = in_conf.display_ANVs;
		break;
	case CFG_REMOVE_OTHER_TAGS:
		out = in_conf.remove_other_tags;
		break;
	case CFG_UPDATE_PREVIEW_CHANGES:
		out = in_conf.update_tags_preview_changes;
		break;
	case CFG_UPDATE_TAGS_MANUALLY_PROMPT:
		out = in_conf.update_tags_manually_match;
		break;
	case CFG_PARSE_HIDDEN_AS_REGULAR:
		out = in_conf.parse_hidden_as_regular;
		break;
	case CFG_SKIP_VIDEO_TRACKS:
		out = in_conf.skip_video_tracks;
		break;
	//v200
	case CFG_EDIT_TAGS_DIALOG_SHOW_TM_STATS:
		out = in_conf.edit_tags_dlg_show_tm_stats;
		break;
	case CFG_RELEASE_ENTER_KEY_OVR:
		out = in_conf.release_enter_key_override;
		break;
	//v206
	case CFG_AUTO_REL_LOAD_ON_OPEN:
		out = in_conf.auto_rel_load_on_open;
		break;
	case CFG_AUTO_REL_LOAD_ON_SELECT:
		out = in_conf.auto_rel_load_on_select;
		break;
	case CFG_PARSE_HIDDEN_MERGE_TITLES:
		out = in_conf.parse_hidden_merge_titles;
		break;
	//..

	default:
		if (assert) {
			PFC_ASSERT(false);
		}
		return false;

	}
	return true;
}

int* CConf::id_to_ref_int(int ID, bool assert) {

	switch (ID) {
	case CFG_FIND_RELEASE_DIALOG_FLAG:

		return &find_release_dlg_flags;

	case CFG_SKIP_MNG_FLAG:

		return &skip_mng_flag;

	case CFG_CACHE_OFFLINE_CACHE_FLAG:

		return &cache_offline_cache_flag;

	case CFG_ON_INIT_QUERY_FLAGS:

		return &on_init_query_flags;

	default:
		if (assert) {
			PFC_ASSERT(false);
		}
		return nullptr;
	}

	return nullptr;
}

bool CConf::id_to_val_int(int id, const CConf& in_conf, int& out, bool assert) {

	switch (id) {
	case CFG_TAGSAVE_FLAGS:
		out = in_conf.tag_save_flags;
		break;
	case CFG_EDIT_TAGS_DIALOG_COL1_WIDTH:
		out = in_conf.edit_tags_dialog_col1_width;
		break;
	case CFG_EDIT_TAGS_DIALOG_COL2_WIDTH:
		out = in_conf.edit_tags_dialog_col2_width;
		break;
	case CFG_EDIT_TAGS_DIALOG_COL3_WIDTH:
		out = in_conf.edit_tags_dialog_col3_width;
		break;
	case CFG_LAST_CONF_TAB:
		out = in_conf.last_conf_tab;
		break;
	case CFG_PREVIEW_MODE:
		out = in_conf.preview_mode;
		break;
	case CFG_CACHE_MAX_OBJECTS:
		out = in_conf.cache_max_objects;
		break;
	//v200
	case CFG_PREVIEW_TAGS_DIALOG_COL1_WIDTH:
		out = in_conf.preview_tags_dialog_col1_width;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_COL2_WIDTH:
		out = in_conf.preview_tags_dialog_col2_width;
		break;
	case CFG_MATCH_TRACKS_DISCOGS_COL1_WIDTH:
		out = in_conf.match_tracks_discogs_col1_width;
		break;
	case CFG_MATCH_TRACKS_DISCOGS_COL2_WIDTH:
		out = in_conf.match_tracks_discogs_col2_width;
		break;
	case CFG_MATCH_TRACKS_FILES_COL1_WIDTH:
		out = in_conf.match_tracks_files_col1_width;
		break;
	case CFG_MATCH_TRACKS_FILES_COL2_WIDTH:
		out = in_conf.match_tracks_files_col2_width;
		break;
	case CFG_MATCH_TRACKS_DISCOGS_STYLE:
		out = in_conf.match_tracks_discogs_style;
		break;
	case CFG_MATCH_TRACKS_FILES_STYLE:
		out = in_conf.match_tracks_files_style;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_W_WIDTH:
		out = in_conf.preview_tags_dialog_w_width;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_U_WIDTH:
		out = in_conf.preview_tags_dialog_u_width;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_S_WIDTH:
		out = in_conf.preview_tags_dialog_s_width;
		break;
	case CFG_PREVIEW_TAGS_DIALOG_E_WIDTH:
		out = in_conf.preview_tags_dialog_e_width;
		break;
	case CFG_CACHE_OFFLINE_CACHE_FLAG:
		out = in_conf.cache_offline_cache_flag;
		break;
	case CFG_DISCOGS_ARTWORK_RA_WIDTH:
		out = in_conf.match_discogs_artwork_ra_width;
		break;
	case CFG_DISCOGS_ARTWORK_TYPE_WIDTH:
		out = in_conf.match_discogs_artwork_type_width;
		break;
	case CFG_DISCOGS_ARTWORK_DIM_WIDTH:
		out = in_conf.match_discogs_artwork_dim_width;
		break;
	case CFG_DISCOGS_ARTWORK_SAVE_WIDTH:
		out = in_conf.match_discogs_artwork_save_width;
		break;
	case CFG_DISCOGS_ARTWORK_OVR_WIDTH:
		out = in_conf.match_discogs_artwork_ovr_width;
		break;
	case CFG_DISCOGS_ARTWORK_EMBED_WIDTH:
		out = in_conf.match_discogs_artwork_embed_width;
		break;
	case CFG_MATCH_FILE_ARTWORK_NAME_WIDTH:
		out = in_conf.match_file_artwork_name_width;
		break;
	case CFG_MATCH_FILE_ARTWORK_DIM_WIDTH:
		out = in_conf.match_file_artwork_dim_width;
		break;
	case CFG_MATCH_FILE_ARTWORK_SIZE_WIDTH:
		out = in_conf.match_file_artwork_size_width;
		break;
	//todo: depri
	case CFG_MATCH_DISCOGS_ARTWORK_STYLE:
		out = in_conf.match_discogs_artwork_art_style;
		break;
	case CFG_MATCH_FILE_ARTWORKS_STYLE:
		out = in_conf.match_file_artworks_art_style;
		break;
	//..
	case CFG_ALBUM_ART_SKIP_DEFAULT_CUST:
		out = in_conf.album_art_skip_default_cust;
		break;
	//v204
	case CFG_EDIT_TAGS_DIALOG_FLAGS:
		out = in_conf.edit_tags_dlg_flags;
		break;
	//v205
	case CFG_DC_DB_FLAG:
		out = 0;
		break;
	case CFG_FIND_RELEASE_FILTER_FLAG:
		out = in_conf.find_release_filter_flag;
		break;
	case CFG_SKIP_MNG_FLAG:
		out = in_conf.skip_mng_flag;
		break;
	case CFG_LIST_STYLE:
		out = in_conf.list_style;
		break;
	case CFG_HISTORY_MAX_ITEMS:
		out = in_conf.history_enabled_max;
		break;

	case CFG_FIND_RELEASE_DIALOG_FLAG:
		out = in_conf.find_release_dlg_flags;
		break;
	//v206
	case CFG_DISCOGS_ARTWORK_INDEX_WIDTH:
		out = in_conf.match_discogs_artwork_index_width;
		break;
	case CFG_MATCH_FILE_ARTWORK_INDEX_WIDTH:
		out = in_conf.match_file_artwork_index_width;
		break;
	case CFG_PREVIEW_LEADING_TAGS_DLG_COLS_WIDTH:
		out = in_conf.preview_leading_tags_dlg_cols_width;
		break;
	//v207
	case CFG_DISCOGS_ARTWORK_TL_RA_WIDTH:
		out = in_conf.match_discogs_artwork_tl_ra_width;
		break;
	case CFG_DISCOGS_ARTWORK_TL_TYPE_WIDTH:
		out = in_conf.match_discogs_artwork_tl_type_width;
		break;
	case CFG_DISCOGS_ARTWORK_TL_DIM_WIDTH:
		out = in_conf.match_discogs_artwork_tl_dim_width;
		break;
	case CFG_DISCOGS_ARTWORK_TL_SAVE_WIDTH:
		out = in_conf.match_discogs_artwork_tl_save_width;
		break;
	case CFG_DISCOGS_ARTWORK_TL_OVR_WIDTH:
		out = in_conf.match_discogs_artwork_tl_ovr_width;
		break;
	case CFG_DISCOGS_ARTWORK_TL_EMBED_WIDTH:
		out = in_conf.match_discogs_artwork_tl_embed_width;
		break;
	case CFG_DISCOGS_ARTWORK_TL_INDEX_WIDTH:
		out = in_conf.match_discogs_artwork_tl_index_width;
		break;

	case CFG_CUSTOM_FONT:
		out = in_conf.custom_font;
		break;

	//v209 (1.0.16.1)
	case CFG_ALT_WRITE_FLAGS:
		out = in_conf.alt_write_flags;
		break;
	//v210 (1.0.21)
	case CFG_DISK_CACHE_EXP:
        out = in_conf.disk_cache_exp;
        break;
    case CFG_ARTIST_RELEASE_CACHE_HOURS:
        out = discogger_cache::artist_hours(in_conf.artist_release_cache_hours);
        break;
	//v212 (1.0.22 beta 6)
	case CFG_ON_INIT_QUERY_FLAGS:
		out = in_conf.on_init_query_flags;
		break;
	case CFG_ON_INIT_QUERY_DEF:
		out = in_conf.on_init_query_def;
		break;
	//v214
	case CFG_QUERY_MAX:
		out = in_conf.query_max;
		break;
	//..
	default:
		if (assert) {
			PFC_ASSERT(false);
		}
		return false;
	}
	return true;
}

bool CConf::id_to_val_str(int id, const CConf& in_conf, pfc::string8& out, bool assert) {

	switch (id) {
	case CFG_ALBUM_ART_DIRECTORY_STRING: {
		pfc::string8 str(in_conf.album_art_directory_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_ALBUM_ART_FILENAME_STRING:
	{
		pfc::string8 str(in_conf.album_art_filename_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_ARTIST_ART_DIRECTORY_STRING:
	{
		pfc::string8 str(in_conf.artist_art_directory_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_ARTIST_ART_FILENAME_STRING:
	{
		pfc::string8 str(in_conf.artist_art_filename_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_ARTIST_ART_IDS_TF_STRING:
	{
		pfc::string8 str(in_conf.artist_art_id_format_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_OAUTH_TOKEN:
	{
		pfc::string8 str(in_conf.oauth_token);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_OAUTH_TOKEN_SECRET:
	{
		pfc::string8 str(in_conf.oauth_token_secret);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_REMOVE_EXCLUDE_TAGS:
	{
		pfc::string8 str(in_conf.raw_remove_exclude_tags);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_SEARCH_RELEASE_FORMAT_STRING:
	{
		pfc::string8 str(in_conf.search_release_format_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_SEARCH_MASTER_FORMAT_STRING:
	{
		pfc::string8 str(in_conf.search_master_format_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_SEARCH_MASTER_SUB_FORMAT_STRING:
	{
		pfc::string8 str(in_conf.search_master_sub_format_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_DISCOGS_TRACK_FORMAT_STRING:
	{
		pfc::string8 str(in_conf.release_discogs_format_string);
		out.set_string(str, str.get_length());
		break;
	}
	case CFG_FILE_TRACK_FORMAT_STRING:
	{
		pfc::string8 str(in_conf.release_file_format_string);
		out.set_string(str, str.get_length());
		break;
	}
	//v200
	case CFG_EDIT_TAGS_DIALOG_HL_KEYWORD:
	{
		pfc::string8 str(in_conf.edit_tags_dlg_hl_keyword);
		out.set_string(str, str.get_length());
		break;
	}
	//v205
	case CFG_DC_DB_PATH:
	{
		pfc::string8 str(in_conf.db_dc_path);
		out.set_string(str, str.get_length());
		break;
	}
	//v208
	case CFG_MULTIVALUE_FIELDS:
	{
		pfc::string8 str(in_conf.multivalue_fields);
		out.set_string(str, str.get_length());
		break;
	}
	//v211
	case CFG_VA_PREFIXES:
	{
		pfc::string8 str(in_conf.various_prefixes);
		out.set_string(str, str.get_length());
		break;
	}
	//v212
	case CFG_ON_INIT_QUERY_TF:
	{
		pfc::string8 str(in_conf.on_init_query_tf);
		out.set_string(str, str.get_length());
		break;
	}
	//v213
	case CFG_MA_LINKS:
	{
		pfc::string8 str(in_conf.multiple_artists_links);
		out.set_string(str, str.get_length());
		break;
	}
	//v215
	case CFG_STATUS_BAR_FORMATTING:
	{
		pfc::string8 str(in_conf.release_status_bar_info_format_string);
		out.set_string(str, str.get_length());
		break;
	}
	//..

	default:
		if (assert) {
			PFC_ASSERT(false);
		}
		return false;
	}
	return true;
}

void CConf::save(cfgFilter cfgfilter, const CConf& in_conf) {


	vspec* vlast = &vec_specs.at(vec_specs.size() - 1);

	for (unsigned int i = 0; i < vlast->boolvals; i++) {

		if (i >= cfg_bool_entries.get_count()) {
			log_msg(PFC_string_formatter() << "discarding bool config #" << i);
			continue;
		}
		const conf_bool_entry& item = cfg_bool_entries[i];
		int id = item.id;

		auto filterok =
			std::find_if(idarray.begin(), idarray.end(), [&](const std::pair<int, int>& e) {
			return e.first == asi(cfgfilter) && e.second == id;
				});

		if (filterok != std::end(idarray)) {
			bool val;
			/*bool bres = */id_to_val_bool(id, in_conf, val);
			cfg_bool_entries.set(i, make_conf_entry(id, val));
		}
	}

	for (unsigned int i = 0; i < vlast->intvals; i++) {
		if (i >= cfg_int_entries.get_count()) {
			log_msg(PFC_string_formatter() << "discarding int config #" << i);
			continue;
		}
		const conf_int_entry& item = cfg_int_entries[i];
		int id = item.id;

		auto filterok =
			std::find_if(idarray.begin(), idarray.end(), [&](const std::pair<int, int>& e) {
			return e.first == asi(cfgfilter) && e.second == id;
				});

		if (filterok != std::end(idarray)) {
			int val;
			/*bool bres = */id_to_val_int(id, in_conf, val);
			cfg_int_entries.set(i, make_conf_entry(id, val));
		}
	}

	for (unsigned int i = 0; i < vlast->stringvals/*cfg_string_entries.get_count()*/; i++) {
		if (i >= cfg_string_entries.get_count()) {
			log_msg(PFC_string_formatter() << "discarding string config #" << i);
			continue;
		}
		const conf_string_entry& item = cfg_string_entries[i];
		int id = item.id;

		auto filterok =
			std::find_if(idarray.begin(), idarray.end(), [&](const std::pair<int, int>& e) {
			return e.first == asi(cfgfilter) && e.second == id;
				});

		if (filterok != std::end(idarray)) {
			pfc::string8 str;
			/*bool bres = */id_to_val_str(id, in_conf, str);
			cfg_string_entries.set(i, make_conf_entry(id, str));
		}
	}
}

void CConf::save(cfgFilter cfgfilter, const CConf& in_conf, int id) {

	vspec* vlast = &vec_specs.at(vec_specs.size() - 1);

	auto filterok =
		std::find_if(idarray.begin(), idarray.end(), [&](const std::pair<int, int>& e) {
		return e.first == asi(cfgfilter) && e.second == id;
			});
	if (filterok == std::end(idarray)) {
		//wrong cfgfilter
		return;
	}

	for (unsigned int i = 0; i < cfg_bool_entries.get_count(); i++) {
		const conf_bool_entry& item = cfg_bool_entries[i];
		if (item.id == id) {
			bool val;
			bool bres = id_to_val_bool(id, in_conf, val);
			cfg_bool_entries.set(i, make_conf_entry(id, val));
			return;
		}
	}

	for (unsigned int i = 0; i < cfg_int_entries.get_count(); i++) {
		const conf_int_entry& item = cfg_int_entries[i];
		if (item.id == id) {
			int val;
			bool bres = id_to_val_int(id, in_conf, val);
			cfg_int_entries.set(i, make_conf_entry(id, val));
			return;
		}
	}
	for (unsigned int i = 0; i < cfg_string_entries.get_count(); i++) {
		const conf_string_entry& item = cfg_string_entries[i];
		if (item.id == id) {
			pfc::string8 str;
			bool res = id_to_val_str(id, in_conf, str);
			cfg_string_entries.set(i, make_conf_entry(id, str));
			return;
		}
	}
}

void CConf::build_snapshots(std::vector<conf_bool_entry>& bool_snapshot,
	std::vector<conf_int_entry>& int_snapshot, std::vector<conf_string_entry>& string_snapshot) {
	bool_snapshot.emplace_back(make_conf_entry(CFG_REPLACE_ANVS, replace_ANVs));
	bool_snapshot.emplace_back(make_conf_entry(CFG_MOVE_THE_AT_BEGINNING, move_the_at_beginning));
	bool_snapshot.emplace_back(make_conf_entry(CFG_DISCARD_NUMERIC_SUFFIX, discard_numeric_suffix));
	bool_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_USING_DURATION, match_tracks_using_duration));
	bool_snapshot.emplace_back(make_conf_entry(CFG_SAVE_ALBUM_ART, save_album_art));
	bool_snapshot.emplace_back(make_conf_entry(CFG_SAVE_ARTIST_ART, save_artist_art));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ALBUM_ART_FETCH_ALL, album_art_fetch_all));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ALBUM_ART_EMBED, embed_album_art));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ALBUM_ART_OVERWRITE, album_art_overwrite));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ARTIST_ART_FETCH_ALL, artist_art_fetch_all));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ARTIST_ART_EMBED, embed_artist_art));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ARTIST_ART_OVERWRITE, artist_art_overwrite));
	bool_snapshot.emplace_back(make_conf_entry(CFG_DISPLAY_EXACT_MATCHES, display_exact_matches));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ENABLE_AUTOSEARCH, enable_autosearch));
	//todo: depricated
	bool_snapshot.emplace_back(make_conf_entry(CFG_DISPLAY_ANVS, display_ANVs));
	bool_snapshot.emplace_back(make_conf_entry(CFG_REMOVE_OTHER_TAGS, remove_other_tags));
	bool_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_USING_NUMBER, match_tracks_using_number));
	bool_snapshot.emplace_back(make_conf_entry(CFG_ASSUME_TRACKS_SORTED, assume_tracks_sorted));
	bool_snapshot.emplace_back(make_conf_entry(CFG_UPDATE_PREVIEW_CHANGES, update_tags_preview_changes));
	bool_snapshot.emplace_back(make_conf_entry(CFG_UPDATE_TAGS_MANUALLY_PROMPT, update_tags_manually_match));
	bool_snapshot.emplace_back(make_conf_entry(CFG_PARSE_HIDDEN_AS_REGULAR, parse_hidden_as_regular));
	bool_snapshot.emplace_back(make_conf_entry(CFG_SKIP_VIDEO_TRACKS, skip_video_tracks));
	//v200
	bool_snapshot.emplace_back(make_conf_entry(CFG_EDIT_TAGS_DIALOG_SHOW_TM_STATS, edit_tags_dlg_show_tm_stats));
	bool_snapshot.emplace_back(make_conf_entry(CFG_RELEASE_ENTER_KEY_OVR, release_enter_key_override));
	//v206
	bool_snapshot.emplace_back(make_conf_entry(CFG_AUTO_REL_LOAD_ON_OPEN, auto_rel_load_on_open));
	bool_snapshot.emplace_back(make_conf_entry(CFG_AUTO_REL_LOAD_ON_SELECT, auto_rel_load_on_select));
	bool_snapshot.emplace_back(make_conf_entry(CFG_PARSE_HIDDEN_MERGE_TITLES, parse_hidden_merge_titles));
	//..

	int_snapshot.emplace_back(make_conf_entry(CFG_TAGSAVE_FLAGS, tag_save_flags));
	int_snapshot.emplace_back(make_conf_entry(CFG_EDIT_TAGS_DIALOG_COL1_WIDTH, edit_tags_dialog_col1_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_EDIT_TAGS_DIALOG_COL2_WIDTH, edit_tags_dialog_col2_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_EDIT_TAGS_DIALOG_COL3_WIDTH, edit_tags_dialog_col3_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_LAST_CONF_TAB, last_conf_tab));
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_MODE, preview_mode));
	int_snapshot.emplace_back(make_conf_entry(CFG_CACHE_MAX_OBJECTS, cache_max_objects));
	//v200
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_TAGS_DIALOG_COL1_WIDTH, preview_tags_dialog_col1_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_TAGS_DIALOG_COL2_WIDTH, preview_tags_dialog_col2_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_DISCOGS_COL1_WIDTH, match_tracks_discogs_col1_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_DISCOGS_COL2_WIDTH, match_tracks_discogs_col2_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_FILES_COL1_WIDTH, match_tracks_files_col1_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_FILES_COL2_WIDTH, match_tracks_files_col2_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_DISCOGS_STYLE, match_tracks_discogs_style));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_TRACKS_FILES_STYLE, match_tracks_files_style));
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_TAGS_DIALOG_W_WIDTH, preview_tags_dialog_w_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_TAGS_DIALOG_U_WIDTH, preview_tags_dialog_u_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_TAGS_DIALOG_S_WIDTH, preview_tags_dialog_s_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_TAGS_DIALOG_E_WIDTH, preview_tags_dialog_e_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_CACHE_OFFLINE_CACHE_FLAG, cache_offline_cache_flag));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_RA_WIDTH, match_discogs_artwork_ra_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TYPE_WIDTH, match_discogs_artwork_type_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_DIM_WIDTH, match_discogs_artwork_dim_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_SAVE_WIDTH, match_discogs_artwork_save_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_OVR_WIDTH, match_discogs_artwork_ovr_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_EMBED_WIDTH, match_discogs_artwork_embed_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_FILE_ARTWORK_NAME_WIDTH, match_file_artwork_name_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_FILE_ARTWORK_DIM_WIDTH, match_file_artwork_dim_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_FILE_ARTWORK_SIZE_WIDTH, match_file_artwork_size_width));
	//todo: depri
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_DISCOGS_ARTWORK_STYLE, match_discogs_artwork_art_style));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_FILE_ARTWORKS_STYLE, match_file_artworks_art_style));
	//..
	int_snapshot.emplace_back(make_conf_entry(CFG_ALBUM_ART_SKIP_DEFAULT_CUST, album_art_skip_default_cust));
	//v204
	int_snapshot.emplace_back(make_conf_entry(CFG_EDIT_TAGS_DIALOG_FLAGS, edit_tags_dlg_flags));
	//v205
	int_snapshot.emplace_back(make_conf_entry(CFG_DC_DB_FLAG, 0));
	int_snapshot.emplace_back(make_conf_entry(CFG_FIND_RELEASE_FILTER_FLAG, find_release_filter_flag));
	int_snapshot.emplace_back(make_conf_entry(CFG_SKIP_MNG_FLAG, skip_mng_flag));
	int_snapshot.emplace_back(make_conf_entry(CFG_LIST_STYLE, list_style));
	int_snapshot.emplace_back(make_conf_entry(CFG_HISTORY_MAX_ITEMS, history_enabled_max));

	int_snapshot.emplace_back(make_conf_entry(CFG_FIND_RELEASE_DIALOG_FLAG, find_release_dlg_flags));
	//v206
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_INDEX_WIDTH, match_discogs_artwork_index_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_MATCH_FILE_ARTWORK_INDEX_WIDTH, match_file_artwork_index_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_PREVIEW_LEADING_TAGS_DLG_COLS_WIDTH, this->preview_leading_tags_dlg_cols_width));
	//v207
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TL_RA_WIDTH, match_discogs_artwork_tl_ra_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TL_TYPE_WIDTH, match_discogs_artwork_tl_type_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TL_DIM_WIDTH, match_discogs_artwork_tl_dim_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TL_SAVE_WIDTH, match_discogs_artwork_tl_save_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TL_OVR_WIDTH, match_discogs_artwork_tl_ovr_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TL_EMBED_WIDTH, match_discogs_artwork_tl_embed_width));
	int_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_ARTWORK_TL_INDEX_WIDTH, match_discogs_artwork_tl_index_width));

	int_snapshot.emplace_back(make_conf_entry(CFG_CUSTOM_FONT, custom_font));
	//v209 (1.0.16.1)
	int_snapshot.emplace_back(make_conf_entry(CFG_ALT_WRITE_FLAGS, alt_write_flags));
    int_snapshot.emplace_back(make_conf_entry(CFG_DISK_CACHE_EXP, disk_cache_exp));
	//v212 (1.0.22 beta 6)
	int_snapshot.emplace_back(make_conf_entry(CFG_ON_INIT_QUERY_FLAGS, on_init_query_flags));
	int_snapshot.emplace_back(make_conf_entry(CFG_ON_INIT_QUERY_DEF, on_init_query_def));
	//v214 (1.0.22 beta 15)
	int_snapshot.emplace_back(make_conf_entry(CFG_QUERY_MAX, query_max));
    int_snapshot.emplace_back(make_conf_entry(CFG_ARTIST_RELEASE_CACHE_HOURS,
        discogger_cache::artist_hours(artist_release_cache_hours)));
	//..

	string_snapshot.emplace_back(make_conf_entry(CFG_ALBUM_ART_DIRECTORY_STRING, pfc::string8((const char*)album_art_directory_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_ALBUM_ART_FILENAME_STRING, pfc::string8((const char*)album_art_filename_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_ARTIST_ART_DIRECTORY_STRING, pfc::string8((const char*)artist_art_directory_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_ARTIST_ART_FILENAME_STRING, pfc::string8((const char*)artist_art_filename_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_OAUTH_TOKEN, oauth_token));
	string_snapshot.emplace_back(make_conf_entry(CFG_OAUTH_TOKEN_SECRET, oauth_token_secret));
	string_snapshot.emplace_back(make_conf_entry(CFG_REMOVE_EXCLUDE_TAGS, raw_remove_exclude_tags));
	string_snapshot.emplace_back(make_conf_entry(CFG_SEARCH_RELEASE_FORMAT_STRING, pfc::string8((const char*)search_release_format_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_SEARCH_MASTER_FORMAT_STRING, pfc::string8((const char*)search_master_format_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_SEARCH_MASTER_SUB_FORMAT_STRING, pfc::string8((const char*)search_master_sub_format_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_DISCOGS_TRACK_FORMAT_STRING, pfc::string8((const char*)release_discogs_format_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_FILE_TRACK_FORMAT_STRING, pfc::string8((const char*)release_file_format_string)));
	string_snapshot.emplace_back(make_conf_entry(CFG_ARTIST_ART_IDS_TF_STRING, pfc::string8((const char*)artist_art_id_format_string)));
	//v200
	string_snapshot.emplace_back(make_conf_entry(CFG_EDIT_TAGS_DIALOG_HL_KEYWORD, pfc::string8((const char*)edit_tags_dlg_hl_keyword)));
	//v205
	string_snapshot.emplace_back(make_conf_entry(CFG_DC_DB_PATH, pfc::string8((const char*)db_dc_path)));
	//v208
	string_snapshot.emplace_back(make_conf_entry(CFG_MULTIVALUE_FIELDS, pfc::string8((const char*)multivalue_fields)));
	//v211
	string_snapshot.emplace_back(make_conf_entry(CFG_VA_PREFIXES, pfc::string8((const char*)various_prefixes)));
	//v212
	string_snapshot.emplace_back(make_conf_entry(CFG_ON_INIT_QUERY_TF, pfc::string8((const char*)on_init_query_tf)));
	//v213
	string_snapshot.emplace_back(make_conf_entry(CFG_MA_LINKS, pfc::string8((const char*)multiple_artists_links)));
	//v215
	string_snapshot.emplace_back(make_conf_entry(CFG_STATUS_BAR_FORMATTING, pfc::string8((const char*)release_status_bar_info_format_string)));


}

void CConf::save() {
	std::vector<conf_bool_entry> bool_snapshot;
	std::vector<conf_int_entry> int_snapshot;
	std::vector<conf_string_entry> string_snapshot;
	build_snapshots(bool_snapshot, int_snapshot, string_snapshot);
	// Persist once per list, never remove_all followed by intermediate saves.
	cfg_bool_entries.set(std::move(bool_snapshot));
	cfg_int_entries.set(std::move(int_snapshot));
	cfg_string_entries.set(std::move(string_snapshot));
}

void CConf::save_active_config_tab(int newtab) {
	if (discogger_cfg::replace_by_id(cfg_int_entries, CFG_LAST_CONF_TAB,
		make_conf_entry(CFG_LAST_CONF_TAB, newtab))) {
		last_conf_tab = newtab;
	}
}

void CConf::save_preview_modal_tab_widths(int newwidths) {

	if (discogger_cfg::replace_by_id(cfg_int_entries, CFG_PREVIEW_LEADING_TAGS_DLG_COLS_WIDTH,
		make_conf_entry(CFG_PREVIEW_LEADING_TAGS_DLG_COLS_WIDTH, newwidths))) {
		preview_leading_tags_dlg_cols_width = newwidths;
	}
}

// Preserve the original full-cache precondition for automatic artist release
// expansion. Check this configuration snapshot, not a different global copy.
bool CConf::auto_load_releases_on_select_ready() const {
    const int required = Offline::OC_READ | Offline::OC_WRITE;
    return auto_rel_load_on_select && (cache_offline_cache_flag & required) == required;
}

bool CConf::history_enabled() {
	return HIWORD(history_enabled_max);
}

bool CConf::expiration_enabled() {
	return HIWORD(disk_cache_exp) & (1 << 0);
}

int CConf::expiration_days() {
	return LOWORD(disk_cache_exp);
}

void CConf::set_expiration_enabled(bool enabled) {

	auto flg_enabled = 1 << 0;
	auto flg = HIWORD(disk_cache_exp);

	if (enabled) {
		flg |= flg_enabled;
	}
	else {
		flg &= ~flg_enabled;
	}
	disk_cache_exp = MAKELPARAM(LOWORD(disk_cache_exp), flg);
}

void CConf::set_expiration_days(int days) {
	disk_cache_exp = MAKELPARAM(days, HIWORD(disk_cache_exp));
}

bool CConf::awt_get_alt_mode() {
	return HIWORD(alt_write_flags) & (1 << 2);
}

bool CConf::awt_set_alt_mode(bool benabled) {
	bool bchanged = false;
	bool bfirst_run = !alt_write_flags;
	//lo former, hi current
	auto current = HIWORD(alt_write_flags);
	bool alt_current = current & (1 << 2);
	auto former = LOWORD(alt_write_flags);
	bool alt_former = former & (1 << 2);
	//make sure alt modes differ
	if (alt_former == alt_current) {
		//fix it - make former different
		if (alt_current) {
			//first run
			if (bfirst_run) {
				former |= (1 << 0) /*| (1 << 1)*/;
			}
			//disable former alt mode
			former &= ~(1 << 2);
		}
		else {
			//first run
			if (bfirst_run) {
				current |= (1 << 0) /*| (1 << 1)*/;
			}
			//enable former alt mode
			former |= (1 << 2);
		}
		alt_write_flags = MAKELPARAM(former, current);
	}

	//swap former and current (keep write mode (1 << 0) and update mode (1 << 1)

	//same status?
	if (alt_current == benabled) {

		if (bfirst_run) {
			//.. skip save
		}
	}
	else {
		//swap modes
		//lo former, hi current
		CONF.alt_write_flags = MAKELPARAM(/*l*/HIWORD(CONF.alt_write_flags) , /*h*/LOWORD(CONF.alt_write_flags));
		if (bfirst_run) {
			//.. skip save
		}
		else {
			CONF.save(CConf::cfgFilter::TAG, CONF, CFG_ALT_WRITE_FLAGS);
		}
		bchanged = true;
	}
	return bchanged || bfirst_run;
}
