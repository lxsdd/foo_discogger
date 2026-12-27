#include "stdafx.h"
#include "tests/native_stage_timings.h"
#include "libPPUI/gdiplus_helpers.h"
#include "SDK/service.h"

#include "discogs_interface.h"

#include "utils.h"
#include "tags.h"
#include "multiformat.h"

#include "track_matching_dialog.h"
#include "preview_dialog.h"
#include "preview_leading_tag_dialog.h"
#include "tag_mappings_dialog.h"

#include "configuration_dialog.h"
#include "find_release_dialog.h"
#include "find_release_artist_dlg.h"
#include "track_matching_utils.h"

#include "helpers/ui_element_helpers.h"

#include "foo_discogs.h"
#include "discogger_artwork_noop.h"
#include <cstdio>
#include <memory>

using namespace std;

HICON g_icon = nullptr;

// Preview-only collision detection; the write plan owns actual destinations.
static void require_artwork_sidecar_claim(discogger_write_safety::artwork_journal* journal,
        const pfc::string8& path, const pfc::string8& source, bool preview) {
    using discogger_write_safety::artwork_sidecar_claim;
    if (journal && journal->claim_sidecar(path.get_ptr(), source.get_ptr()) == artwork_sidecar_claim::conflict) {
        if (!preview) journal->begin("sidecar collision", path.get_ptr());
        throw foo_discogs_exception("Different or unidentified artwork sources resolve to the same filename. Choose distinct artwork filenames before retrying.");
    }
}

class initquit_discogs : public initquit
{
	virtual void on_init() override {

		console::print("Loading foo_discogger");

		if (!CONF.load()) {

			console::print("foo_discogger configuration error");

			uMessageBox(core_api::get_main_window(),
				"Error loading configuration.",
				"foo_discogger initialization", MB_APPLMODAL | MB_ICONASTERISK);

			return;
		}

		auto tag_mappings = cfg_tag_mappings.get();
		for (auto& entry : tag_mappings) {

			bool release_id_mod = STR_EQUAL(TAG_RELEASE_ID, entry.tag_name.get_ptr());
			if (release_id_mod) {
				bool alt_enabled = CONF.awt_get_alt_mode();
				//fix may be required
				bool bchanged = CONF.awt_set_alt_mode(alt_enabled);
				int current_alt = HIWORD(CONF.alt_write_flags);

				entry.enable_write = current_alt & (1 << 0);
				entry.enable_update = current_alt & (1 << 1);
			}

			entry.is_multival_meta = discogger_is_multivalue_meta(entry.tag_name);

		}
		cfg_tag_mappings.set(std::move(tag_mappings));
		init_tag_mappings();
		discogs_interface = new DiscogsInterface();

		g_discogs = new foo_discogs();
		g_pprompt_dlg = new CPromptDialog();
		g_os_is_wine = check_os_wine();
		load_dlls();

		auto wine_ver = check_os_wine();
		g_os_is_wine = wine_ver.length() > 0;

		if (g_os_is_wine) {
			log_msg(PFC_string_formatter() << "Wine detected (" << wine_ver << ")");
		}

	}
	virtual void on_quit() override {
		console::print("Quitting");

		if (g_pprompt_dlg) {
			delete g_pprompt_dlg;
		}

		if (g_discogs) {
			DeleteObject(g_discogs->icon);
			delete g_discogs; //(1)
		}
		else {
			log_msg("Warning: skipping default on_quit clearance.");
		}

		delete discogs_interface; //(2)

		unload_dlls();
	}
};

static initquit_factory_t<initquit_discogs> foo_initquit;

foo_discogs::foo_discogs() {

	auto hInst = core_api::get_my_instance();
	auto dbg_micon = GetSystemMetrics(SM_CXSMICON);
	icon = (HICON)LoadImage(hInst, MAKEINTRESOURCE(IDI_DC), IMAGE_ICON, GetSystemMetrics( SM_CXSMICON ), GetSystemMetrics( SM_CYSMICON ), 0);
	discogs_interface->fetcher->set_oauth(CONF.oauth_token, CONF.oauth_token_secret);

	static_api_ptr_t<titleformat_compiler>()->compile_force(release_name_script, "[%album artist%] - [%album%]");
	static_api_ptr_t<titleformat_compiler>()->compile_force(dc_artist_id_script, (PFC_string_formatter() << "[%" << TAG_ARTIST_ID << "%]").c_str());
	static_api_ptr_t<titleformat_compiler>()->compile_force(dc_release_id_script, (PFC_string_formatter() << "[%" << TAG_RELEASE_ID << "%]").c_str());

	gave_oauth_warning = false;

	bool bv2 = core_version_info_v2::get()->test_version(2, 0, 0, 0);
	if (bv2) {
		ui_v2_cfg_callback = new ui_v2_config_callback(this);
		ui_config_manager::get()->add_callback(ui_v2_cfg_callback);
	}
	else {
		//..
	}
}

foo_discogs::~foo_discogs() {

	if (find_release_dialog)  {
		find_release_dialog->destroy();
	}

	if (find_release_artist_dialog) {
		find_release_artist_dialog->DestroyWindow();
	}

	if (preview_modal_tag_dialog) {
		preview_modal_tag_dialog->destroy();
	}

	if (preview_tags_dialog) {
		preview_tags_dialog->destroy();
	}

	if (track_matching_dialog) {
		track_matching_dialog->destroy();
	}

	if (tag_mappings_dialog) {
		tag_mappings_dialog->destroy();
	}

	bool bv2 = core_version_info_v2::get()->test_version(2, 0, 0, 0);
	if (bv2) {
		ui_config_manager::get()->remove_callback(ui_v2_cfg_callback);
		delete ui_v2_cfg_callback;
	}

	DeleteObject(g_hIcon_quian);
	DeleteObject(g_hIcon_rec);
	DeleteObject(g_hFont);
	DeleteObject(g_hFontTabs);

}

void foo_discogs::item_display_web_page(const metadb_handle_ptr item, discog_web_page web_page) {
	file_info_impl finfo;

	const char *url_prefix;
	const char *url_postfix = "";
	const char *tag;
	const char *backup_tag = nullptr;
	switch (web_page) {
		case ARTIST_PAGE:
			tag = TAG_ARTIST_ID;
			backup_tag = "DISCOGS_ARTIST_LINK";
			url_prefix = "https://www.discogs.com/artist/";
			break;
		case ARTIST_ART_PAGE:
			tag = TAG_ARTIST_ID;
			backup_tag = "DISCOGS_ARTIST_LINK";
			url_prefix = "https://www.discogs.com/artist/";
			url_postfix = "/images";
			break;
		case RELEASE_PAGE:
			tag = TAG_RELEASE_ID;
			url_prefix = "https://www.discogs.com/x/release/";
			break;
		case LABEL_PAGE:
			tag = TAG_LABEL_ID;
			backup_tag = "DISCOGS_LABEL_LINK";
			url_prefix = "https://www.discogs.com/label/";
			break;
		case ALBUM_ART_PAGE:
			tag = TAG_RELEASE_ID;
			url_prefix = "https://www.discogs.com/release/";
			url_postfix = "/images";
			break;
		case MASTER_RELEASE_PAGE:
			tag = TAG_MASTER_RELEASE_ID;
			url_prefix = "https://www.discogs.com/master/";
			break;
		default:
			return;
	}

	try {
		pfc::string8 tag_value;
		pfc::string8 url;
		item->get_info(finfo);
		if (file_info_get_tag(item, finfo, tag, tag_value, backup_tag)) {
			url << url_prefix << tag_value << url_postfix;
			display_url(url);
		}
	}
	catch (foo_discogs_exception &e) {
		add_error(e);
		display_errors();
		clear_errors();
	}
}

bool foo_discogs::file_info_get_tag(const metadb_handle_ptr item, file_info &finfo, const char* tag, pfc::string8 &value, const char *backup_tag) {
	const char *field = finfo.meta_get(tag, 0);
	if (field != nullptr) {
		value = field;
		return true;
	}
	else if (backup_tag != nullptr) {
		field = finfo.meta_get(backup_tag, 0);
		if (field != nullptr) {
			value = field;
			return true;
		}
	}
	return false;
}

bool foo_discogs::item_has_tag(const metadb_handle_ptr item, const char *tag, const char *backup_tag) {
	bool has_tag;
	file_info_impl file_info;
	pfc::string8 tmp;

	item->get_info(file_info);
	has_tag = file_info_get_tag(item, file_info, tag, tmp, backup_tag);

	return has_tag;
}

bool foo_discogs::some_item_has_tag(const metadb_handle_list items, const char*tag) {
	for (size_t i = 0; i < items.get_count(); i++) {
		if (item_has_tag(items.get_item(i), tag)) {
			return true;
		}
	}
	return false;
}

const ReleaseDisc_ptr& foo_discogs::get_discogs_disc(const Release_ptr &release, size_t index, size_t &disc_track_index) {
	for (size_t i = 0; i < release->discs.get_size(); i++) {
		if (index < release->discs[i]->tracks.get_size()) {
			disc_track_index = index;
			return release->discs[i];
		}
		index -= release->discs[i]->tracks.get_size();
	}
	throw foo_discogs_exception("Unable to map index to Discogs tracklist.");
}

// Each raw URL has one cache-owned buffer. Map references stay stable while
// later images are inserted; per-operation preparations borrow them read-only.
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
static thread_local const MemoryBlock* qa_artwork_response = nullptr;
#endif
static const MemoryBlock& planned_artwork_bytes(const pfc::string8& url,
        std::map<pfc::string8, MemoryBlock>& cache, abort_callback& abort) {
    abort.check();
    auto found = cache.find(url);
    if (found == cache.end()) {
        MemoryBlock buffer;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
        if (qa_artwork_response) buffer = *qa_artwork_response;
        else
#endif
        discogs_interface->fetcher->fetch_url(url, "", buffer, abort, false);
        if (!buffer.get_ptr() || !buffer.get_count())
            throw foo_discogs_exception("Cannot prepare empty artwork data. No artwork writer started.");
        abort.check();
        if (!discogger_decodable_artwork(buffer))
            throw foo_discogs_exception("Artwork is incomplete, unreadable or too large. No artwork was written. Retry the download.");
        abort.check();
        found = cache.emplace(url, std::move(buffer)).first;
    }
    if (!found->second.get_ptr() || !found->second.get_count())
        throw foo_discogs_exception("Cannot prepare empty artwork data. No artwork writer started.");
    abort.check();
    return found->second;
}
struct prepared_artwork_buffer {
    const MemoryBlock* bytes = nullptr;
    MemoryBlock converted; // only the small per-slot PNG icon, never a raw copy
    bool protected_existing = false;
    const MemoryBlock& get() const {
        if (!bytes || !bytes->get_ptr() || !bytes->get_count())
            throw discogger_write_safety::artwork_identity_error("Artwork data was not prepared; no writer authorized.");
        return *bytes;
    }
};
static void reject_artwork_plan(discogger_write_safety::artwork_journal* journal,
        const char* kind, const char* path) {
    if (journal) journal->begin(kind, path);
    throw foo_discogs_exception("Artwork plan rejected: conflicting or unsafe destination, source or overwrite policy. No artwork writer has been started by this plan.");
}
static void stage_artwork_sidecar(discogger_write_safety::artwork_batch_plan* plan,
        discogger_write_safety::artwork_journal* journal, const pfc::string8& path,
        const pfc::string8& directory, const pfc::string8& url, bool overwrite,
        size_t index, std::map<pfc::string8, MemoryBlock>& cache, abort_callback& abort) {
    auto prepared = std::make_shared<prepared_artwork_buffer>();
    if (!plan || plan->stage(path.get_ptr(), {}, url.get_ptr(), overwrite, index,
        [path, directory, overwrite, journal, &abort, prepared]() {
            // Preserve no-overwrite at dispatch as well as preparation. An
            // observed protected file never causes a late network request.
            if (prepared->protected_existing || (!overwrite && foobar2000_io::filesystem::g_exists(path, abort))) {
                if (journal) journal->skip_existing(path.get_ptr());
                return false;
            }
            const auto& buffer = prepared->get();
            abort.check();
            ensure_directory_exists(directory);
            g_discogs->write_image(buffer, path, abort, journal);
            return true;
        }, [path, url, overwrite, &cache, &abort, prepared]() {
            abort.check();
            prepared->protected_existing = !overwrite && foobar2000_io::filesystem::g_exists(path, abort);
            if (!prepared->protected_existing) prepared->bytes = &planned_artwork_bytes(url, cache, abort);
        }) == discogger_write_safety::artwork_plan_admission::rejected)
        reject_artwork_plan(journal, "sidecar plan rejection", path.get_ptr());
}

static std::string artwork_plan_slot(GUID guid) {
    char key[64];
    std::snprintf(key, sizeof(key), "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
        static_cast<unsigned long>(guid.Data1), static_cast<unsigned>(guid.Data2),
        static_cast<unsigned>(guid.Data3), static_cast<unsigned>(guid.Data4[0]),
        static_cast<unsigned>(guid.Data4[1]), static_cast<unsigned>(guid.Data4[2]),
        static_cast<unsigned>(guid.Data4[3]), static_cast<unsigned>(guid.Data4[4]),
        static_cast<unsigned>(guid.Data4[5]), static_cast<unsigned>(guid.Data4[6]),
        static_cast<unsigned>(guid.Data4[7]));
    return key;
}
static void stage_artwork_embedded(discogger_write_safety::artwork_batch_plan* plan,
        discogger_write_safety::artwork_journal* journal, metadb_handle_ptr item,
        GUID guid, const pfc::string8& url, size_t index,
        std::map<pfc::string8, MemoryBlock>& cache, abort_callback& abort) {
    auto prepared = std::make_shared<prepared_artwork_buffer>();
    if (!item || item->get_subsong_index() != 0 || !album_art_ids::name_of(guid) || !plan ||
        plan->stage(item->get_path(), artwork_plan_slot(guid), url.get_ptr(), true, index,
        [item, guid, journal, &abort, prepared]() {
            abort.check();
            g_discogs->embed_image(prepared->get(), item, guid, abort, journal);
            return true;
        }, [guid, url, &cache, &abort, prepared]() {
            const auto& buffer = planned_artwork_bytes(url, cache, abort);
            if (guid == album_art_ids::icon) {
                prepared->converted = MemoryBlockToPngIcon(buffer);
                prepared->bytes = &prepared->converted;
            } else prepared->bytes = &buffer;
            prepared->get(); // conversion failures are preparation failures
            abort.check();
        }) == discogger_write_safety::artwork_plan_admission::rejected)
        reject_artwork_plan(journal, "embedded plan rejection", item ? item->get_path() : nullptr);
}

void foo_discogs::save_album_art(Release_ptr& release, metadb_handle_ptr item,
	art_download_attribs ada, pfc::array_t<GUID> my_album_art_ids, bit_array_bittable& saved_mask,
	pfc::array_t<pfc::string8>& done_files, std::map<pfc::string8, MemoryBlock>& done_fetches, threaded_process_status& p_status, abort_callback& p_abort, const artwork_request_settings& request, discogger_write_safety::artwork_journal* journal, discogger_write_safety::artwork_batch_plan* plan) {
	if (!release->images.get_size()) {
		return;
	}
	static const GUID undef_guid = { 0xCDCDCDCD, 0xCDCD, 0xCDCD, { 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD } };
	static const GUID zero_guid = { 0, 0, 0, 0 };

	pfc::string8 formatted_release_name;
	item->format_title(nullptr, formatted_release_name, g_discogs->release_name_script, nullptr);

	char progress_text[512];
	sprintf_s(progress_text, "%s (fetching album art file list)", formatted_release_name.get_ptr());
	p_status.set_item(progress_text);

	pfc::string8 directory;
	file_info_impl info;
	titleformat_hook_impl_multiformat hook(p_status, &release);

	if (ada.write_it) {

		request.config.album_art_directory_string->run_hook(item->get_location(), &info, &hook, directory, nullptr);

		// hardcoded "nullptr" ?
		if (!STR_EQUAL(directory, "nullptr") && directory.get_length() != 0) {
			if (directory[directory.get_length() - 1] != '\\') {
				directory.add_char('\\');
			}
		}
		else {
			ada.write_it = false;
		}
	}

	if (!ada.write_it && !ada.embed_it) {
		log_msg("missing data... skipping album art writing or embedding");
		return;
	}

	size_t cimage_batch = 0;
	size_t offset = 0; //todo: unify album and artist routines

	std::vector<bool> vwrite_it;
	std::vector<bool> voverwrite_it;
	std::vector<bool> vembed_it;

	if (!ada.custom_save_or_embed) {

		cimage_batch	= ada.fetch_all_it ? release->images.get_size() : 1;

		vwrite_it		= std::vector<bool>(cimage_batch, ada.write_it);
		voverwrite_it	= std::vector<bool>(cimage_batch, ada.overwrite_it);
		vembed_it		= std::vector<bool>(cimage_batch, ada.embed_it);
	}
	else {

		cimage_batch = release->images.get_count();
		for (size_t wib = 0; wib < cimage_batch; wib++) {

			vwrite_it.resize(cimage_batch);
			voverwrite_it.resize(cimage_batch);
			vembed_it.resize(cimage_batch);
			vwrite_it[wib]		= request.selection.getflag_readonly(af::alb_sd, wib /*+ offset*/);
			voverwrite_it[wib]	= request.selection.getflag_readonly(af::alb_ovr, wib /*+ offset*/);
			vembed_it[wib]		= request.selection.getflag_readonly(af::alb_emb, wib /*+ offset*/);
		}
	}


	for (size_t i = 0; i < cimage_batch; i++) {
        p_abort.check();
        if (!release->images[i]) throw foo_discogs_exception("Album artwork identity is unavailable.");
		pfc::string8 path = directory;
		bool write_this = vwrite_it[i] && ada.write_it;
		bool embed_req = true; //only embed first album/artist image on non custom jobs

		if (write_this) {

			//skip file match zero guids
			if (i + offset >= my_album_art_ids.get_count()) {
                if (!ada.to_path_only) throw foo_discogs_exception("Artwork destination mapping is incomplete.");
                continue;
            }
            if (my_album_art_ids[i + offset] == zero_guid) {
				continue;
			}

			pfc::string8 file;
			hook.set_custom("IMAGE_NUMBER", (unsigned)(i + 1));
			hook.set_image(&release->images[i]);

			if (my_album_art_ids.size() > i + offset) {
				const char* art_id_name = album_art_ids::name_of(my_album_art_ids[i + offset]);
				size_t postfix = 0;
				if (art_id_name == nullptr) {

					embed_req = false;

					art_id_name = template_art_ids::name_of(my_album_art_ids[i + offset]);
					if (art_id_name != nullptr) {
						for (size_t walk_vw = 0; walk_vw < vwrite_it.size(); walk_vw++) {
							if (vwrite_it[walk_vw]) {
								if (walk_vw == i /*+ offset*/) break;
								if (pfc::guid_equal(my_album_art_ids[walk_vw + offset], my_album_art_ids[i + offset]))
									postfix++;
							}
						}
					}
				}

				if (art_id_name == nullptr) {
					file = "";
				}
				else {
					file << art_id_name;
					if (postfix > 0)
						file << "_" << postfix;
				}

				pfc::chain_list_v2_t<pfc::string8> splitfile;
				pfc::splitStringByChar(splitfile, file.get_ptr(), ' ');
				if (splitfile.get_count()) file = *splitfile.first();
			}
			else {
				log_msg("Invalid index found generating artist artwork filename");
			}

			if (!file.get_length() || !ada.file_match) {
				if (!file.get_length() && !ada.file_match) {
					embed_req = true; //req is ok, vembed_it[i] will decide
				}
				request.config.album_art_filename_string->run_hook(item->get_location(), &info, &hook, file, nullptr);
			}

			if (STR_EQUAL(file, "nullptr") || STR_EQUAL(file, "")) {
				log_msg("empty file path... skipping album art writing or embedding");
				if (ada.to_path_only) ada.vpaths.emplace_back("empty file path... skipping album art writing or embedding");
				continue;
			}

			makeFsCompliant(file);
			path += file;
			path += ".jpg";
            if (ada.to_path_only) require_artwork_sidecar_claim(journal, path, release->images[i]->url, ada.to_path_only);

            // Retain path-only enumeration, but never suppress an actual
            // plan claim using the old path-only done_files list.
            if (ada.to_path_only) {
                bool listed = false;
                for (size_t walk_done = 0; walk_done < done_files.get_count(); ++walk_done) {
                    if (done_files[walk_done].equals(path.get_ptr())) { listed = true; break; }
                }
                if (!listed) done_files.append_single_val(path);
            }
        }

		if (!write_this && (!vembed_it[i] || !embed_req)) {
			continue;
		}

		if (ada.to_path_only) {
			continue;
		}

        const auto url = release->images[i]->url;
        if (write_this) {
            if (i + offset >= saved_mask.size())
                throw foo_discogs_exception("Artwork refresh index exceeds the captured mapping.");
            stage_artwork_sidecar(plan, journal, path, directory, url, voverwrite_it[i],
                                  i + offset, done_fetches, p_abort);
        }
        if (vembed_it[i] && embed_req && (ada.custom_save_or_embed || i == 0)) {
            if (i + offset >= my_album_art_ids.get_count() || i + offset >= saved_mask.size())
                throw foo_discogs_exception("Embedded artwork mapping is incomplete.");
            GUID guid = my_album_art_ids[i + offset];
            if (guid != zero_guid) {
                guid = IsEqualGUID(guid, undef_guid) ? album_art_ids::cover_front : guid;
                stage_artwork_embedded(plan, journal, item, guid, url, i + offset, done_fetches, p_abort);
            }
        }
    }
}

void foo_discogs::save_artist_art(Release_ptr &release, metadb_handle_ptr item,
	art_download_attribs ada, pfc::array_t<GUID> my_album_art_ids, bit_array_bittable& saved_mask,
	pfc::array_t<pfc::string8> &done_files, std::map<pfc::string8, MemoryBlock>& done_fetches, threaded_process_status &p_status, abort_callback &p_abort, const artwork_request_settings& request, discogger_write_safety::artwork_journal* journal, discogger_write_safety::artwork_batch_plan* plan) {

	// ensure release is loaded
	release->load(p_status, p_abort);

	// get artist IDs from titleformat string

	size_t lkey = encode_mr(0, atol(release->master_id));

	MasterRelease_ptr master = discogs_interface->get_master_release(lkey/*release->master_id*/);

	file_info_impl info;
	item->get_info(info);
	titleformat_hook_impl_multiformat hook(p_status, &master, &release);

	pfc::string8 str;
	pfc::array_t<int> ids;
	try {
		formatting_script artists_format_string = "%<ARTISTS_ID>%";
		artists_format_string->run_hook(item->get_location(), (file_info*)&info, &hook, str, nullptr);
		if (STR_EQUAL(str, "?")) str = release->artists[0]->full_artist->id;
		string_encoded_array result(str);
		if (result.has_array()) {
			for (size_t walk_res = 0; walk_res < result.get_width(); walk_res++) {
				const pfc::string8 &n = result.get_citem(walk_res).get_pure_cvalue();
				int num = std::stoi(n.get_ptr());
				for (size_t j = 0; j < ids.get_size(); j++) {
					if (ids[j] == num) {
						continue;
					}
				}
				ids.append_single(num);
			}
		}
		else {
			ids.append_single(std::stoi(result.get_pure_cvalue().get_ptr()));
		}

		pfc::array_t<Artist_ptr>artists;
		for (size_t walk_id = 0; walk_id < ids.get_size(); walk_id++) {
			pfc::string8 artist_id;
			artist_id << ids[walk_id];
			Artist_ptr this_artist = discogs_interface->get_artist(artist_id);
			artists.append_single(this_artist);
		}

		if (ada.write_it || ada.embed_it) {
				save_artist_art(artists, release, item, ada, my_album_art_ids, saved_mask, done_files, done_fetches, p_status, p_abort, request, journal, plan);
		}
	}
	catch (foo_discogs_exception &e) {
		foo_discogs_exception ex;
		ex << "Error writing artist art " << " [" << e.what() << "]";
		throw ex;
	}
}


void foo_discogs::save_artist_art(pfc::array_t<Artist_ptr>& artists, Release_ptr &release, metadb_handle_ptr item,
	art_download_attribs ada, pfc::array_t<GUID> my_album_art_ids, bit_array_bittable& saved_mask,
	pfc::array_t<pfc::string8> &done_files, std::map<pfc::string8, MemoryBlock>& done_fetches, threaded_process_status &p_status, abort_callback &p_abort, const artwork_request_settings& request, discogger_write_safety::artwork_journal* journal, discogger_write_safety::artwork_batch_plan* plan) {

	size_t cartist_art = 0;

	for (auto wra : artists) {
		wra->load(p_status, p_abort);
		cartist_art += wra->images.get_count();
	}

	if (!cartist_art) {
		return;
	}

	static const GUID undef_guid = { 0xCDCDCDCD, 0xCDCD, 0xCDCD, { 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD, 0xCD } };
	static const GUID zero_guid = { 0, 0, 0, 0 };

	size_t lkey = encode_mr(0, atol(release->master_id));
	MasterRelease_ptr master = discogs_interface->get_master_release(lkey/*release->master_id*/);

	pfc::string8 directory;
	file_info_impl info;
	titleformat_hook_impl_multiformat hook(p_status, &master, &release, &artists[0]);

	if (ada.write_it) {

		request.config.artist_art_directory_string->run_hook(item->get_location(), &info, &hook, directory, nullptr);

		// hardcoded "nullptr" ?
		if (STR_EQUAL(directory, "nullptr")) {
			ada.write_it = false;
		}
	}

	if (!ada.write_it && !ada.embed_it) {
		log_msg("missing data... skipping artist art writing or embedding");
		return;
	}

	size_t cimage_batch = 0;
	size_t offset = release->images.get_size();

	std::vector<bool> vwrite_it;
	std::vector<bool> voverwrite_it;
	std::vector<bool> vembed_it;

	if (!ada.custom_save_or_embed) {

		cimage_batch = ada.fetch_all_it ? cartist_art : 1;

		vwrite_it = std::vector<bool>(cimage_batch, ada.write_it);
		voverwrite_it = std::vector<bool>(cimage_batch, ada.overwrite_it);
		vembed_it = std::vector<bool>(cimage_batch, ada.embed_it);
	}
	else {

		cimage_batch = cartist_art;
		for (size_t wib = 0; wib < cimage_batch; wib++) {

			vwrite_it.resize(cimage_batch);
			voverwrite_it.resize(cimage_batch);
			vembed_it.resize(cimage_batch);
			vwrite_it[wib] = request.selection.getflag_readonly(af::art_sd, wib /*+ offset*/);
			voverwrite_it[wib] = request.selection.getflag_readonly(af::art_ovr, wib /*+ offset*/);
			vembed_it[wib] = request.selection.getflag_readonly(af::art_emb, wib /*+ offset*/);
		}
	}

	bool b_multiple_artist_head = false;


	Artist_ptr artist;

	for (size_t i = 0; i < cimage_batch; i++) {
        p_abort.check();

		Artist_ptr artist;
		size_t artist_img_ndx = ~0;
        if (!discogs_interface->img_artists_ndx_to_artist(release, i, artist, artist_img_ndx) ||
            !artist || artist_img_ndx >= artist->images.get_count() || !artist->images[artist_img_ndx]) {
            throw foo_discogs_exception("Artist artwork identity is unavailable or inconsistent.");
        }

		hook.set_artist(&artist);
		request.config.artist_art_directory_string->run_hook(item->get_location(), &info, &hook, directory, nullptr);

		if (vwrite_it[i] && !STR_EQUAL(directory, "nullptr") && directory.get_length() != 0) {
			if (directory[directory.get_length() - 1] != '\\') {
				directory.add_char('\\');
			}
		}
		else {
			vwrite_it[i] = false;
		}

		if (i == 0) {
			pfc::string8 tmp_str, tmp_file;
			request.config.artist_art_filename_string->run_hook(item->get_location(), &info, &hook, tmp_file, nullptr);
			tmp_str = extract_max_number(tmp_file, 'z');
			b_multiple_artist_head = STR_EQUAL(tmp_str, release->artists[0]->full_artist->id);
		}

		pfc::string8 path = directory;
		bool write_this = vwrite_it[i] && ada.write_it;
		bool embed_req = true & b_multiple_artist_head;

		if (write_this) {
			if (i + offset >= my_album_art_ids.get_count()) {
                if (!ada.to_path_only) throw foo_discogs_exception("Artwork destination mapping is incomplete.");
                continue;
            }
            if (my_album_art_ids[i + offset] == zero_guid) {
				continue;
			}

			pfc::string8 file;
			hook.set_custom("IMAGE_NUMBER", (unsigned)(artist_img_ndx + 1));
			hook.set_image(&artist->images[artist_img_ndx]);

			if (my_album_art_ids.size() > i + offset) {
				const char* art_id_name = album_art_ids::name_of(my_album_art_ids[i + offset]);

				size_t postfix = 0;

				if (art_id_name == nullptr) {

					embed_req = false;

					art_id_name = template_art_ids::name_of(my_album_art_ids[i + offset]);
					if (art_id_name != nullptr) {
						for (size_t walk_vw = 0; walk_vw < vwrite_it.size(); walk_vw++) {
							if (vwrite_it[walk_vw]) {
								if (walk_vw == i /*+ album_offset*/) break;
								if (pfc::guid_equal(my_album_art_ids[walk_vw + offset], my_album_art_ids[i + offset]))
									postfix++;
							}
						}
					}
				}

				if (art_id_name == nullptr) {
					file = "";
				}
				else {
					file << art_id_name;
					if (postfix > 0)
						file << "_" << postfix;
				}

				//--

				pfc::chain_list_v2_t<pfc::string8> splitfile;
				pfc::splitStringByChar(splitfile, file.get_ptr(), ' ');
				if (splitfile.get_count()) file = *splitfile.first();
			}
			else {
				log_msg("Invalid index found generating artist artwork filename");
			}
			if (!file.get_length() || !ada.file_match || !b_multiple_artist_head) {
				if (!file.get_length() && !ada.file_match) {
					embed_req = true; //req is ok, vembed_it[i] will decide
				}
				request.config.artist_art_filename_string->run_hook(item->get_location(), &info, &hook, file, nullptr);
			}

			if (STR_EQUAL(file, "nullptr") || STR_EQUAL(file, "")) {
				log_msg("empty file path... skipping artist art writing or embedding");
				if (ada.to_path_only) ada.vpaths.emplace_back("empty file path... skipping artist art writing or embedding");
				continue;
			}

			makeFsCompliant(file);
			path += file;
			path += ".jpg";
            if (ada.to_path_only) require_artwork_sidecar_claim(journal, path, artist->images[artist_img_ndx]->url, ada.to_path_only);

            // Retain path-only enumeration, but never suppress an actual
            // plan claim using the old path-only done_files list.
            if (ada.to_path_only) {
                bool listed = false;
                for (size_t walk_done = 0; walk_done < done_files.get_count(); ++walk_done) {
                    if (done_files[walk_done].equals(path.get_ptr())) { listed = true; break; }
                }
                if (!listed) done_files.append_single_val(path);
            }
        }

		if (!write_this && (!vembed_it[i] || !embed_req)) {
			continue;
		}

		if (ada.to_path_only) {
			continue;
		}

        const auto url = artist->images[artist_img_ndx]->url;
        if (write_this) {
            if (i + offset >= saved_mask.size())
                throw foo_discogs_exception("Artwork refresh index exceeds the captured mapping.");
            stage_artwork_sidecar(plan, journal, path, directory, url, voverwrite_it[i],
                                  i + offset, done_fetches, p_abort);
        }
        if (vembed_it[i] && embed_req && (ada.custom_save_or_embed || i == 0)) {
            if (i + offset >= my_album_art_ids.get_count() || i + offset >= saved_mask.size())
                throw foo_discogs_exception("Embedded artwork mapping is incomplete.");
            GUID guid = my_album_art_ids[i + offset];
            if (guid != zero_guid) {
                guid = IsEqualGUID(guid, undef_guid) ? album_art_ids::artist : guid;
                stage_artwork_embedded(plan, journal, item, guid, url, i + offset, done_fetches, p_abort);
            }
        }
    }
}

void foo_discogs::fetch_image(MemoryBlock &buffer, Image_ptr &image, abort_callback &p_abort) {
	if (!image->url.get_length()) {
		foo_discogs_exception ex;
		ex << "Image URLs unavailable - Is OAuth working?";
		throw ex;
	}

	try
	{
		bool use_api;

		pfc::string8 url = image->url;
		use_api = false;

		MemoryBlock received;
        discogs_interface->fetcher->fetch_url(url, "", received, p_abort, use_api);
        p_abort.check();
        if (!discogger_decodable_artwork(received))
            throw foo_discogs_exception("Artwork download was incomplete or invalid. Please retry.");
        buffer = std::move(received);
	}
	catch (foo_discogs_exception) {
		throw;
	}
}

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
// Runner-only fault boundaries. The native fixtures own these on the calling
// thread; production builds contain neither the hooks nor the injected errors.
enum class artwork_qa_failure_point { none, before_sdk_write, after_sdk_commit };
static thread_local artwork_qa_failure_point artwork_qa_failure = artwork_qa_failure_point::none;
static void artwork_qa_maybe_fail(artwork_qa_failure_point point) {
    if (artwork_qa_failure == point) throw std::runtime_error("synthetic artwork writer interruption");
}
#endif

void foo_discogs::write_image(const MemoryBlock &buffer, const pfc::string8 &full_path, abort_callback &p_abort,
                              discogger_write_safety::artwork_journal* journal) {
    auto* receipt = journal ? &journal->begin("sidecar", full_path.get_ptr()) : nullptr;
    // The SDK stages the replacement. Verify the actual new bytes separately;
    // a completed SDK call alone does not establish a successful postimage.
    if (!buffer.get_ptr() || buffer.get_count() == 0) {
        throw foo_discogs_exception("Cannot write empty artwork data.");
    }
    auto fs = foobar2000_io::filesystem::get(full_path.get_ptr());
    auto matches_on_disk = [&]() {
        service_ptr_t<file> previous;
        foobar2000_io::filesystem::g_open_read(previous, full_path.get_ptr(), p_abort);
        const auto previous_len = previous->get_size(p_abort);
        if (previous_len == foobar2000_io::filesize_invalid) {
            throw foo_discogs_exception("Cannot safely compare existing artwork of unknown size.");
        }
        return previous_len == buffer.get_count() &&
            discogger_write_safety::artwork_stream_matches(
                static_cast<std::size_t>(previous_len), buffer.get_ptr(), buffer.get_count(),
                [&](void* dst, std::size_t size) { return previous->read(dst, size, p_abort); });
    };
    using namespace discogger_write_safety;
    artwork_sample before;
    // Sample at most 16 MiB, from a newly opened reader that leaves scope
    // before SDK mutation. The sample is advisory, never write authorization.
    const auto sample_sidecar = [&]() -> artwork_sample {
        p_abort.check();
        if (!fs->exists(full_path.get_ptr(), p_abort)) return artwork_absent_sample();
        service_ptr_t<file> reader;
        foobar2000_io::filesystem::g_open_read(reader, full_path.get_ptr(), p_abort);
        const auto length = reader->get_size(p_abort);
        if (length == foobar2000_io::filesize_invalid || length > artwork_sample_limit) return {};
        auto sampled = artwork_capture_sample(static_cast<std::size_t>(length),
            [&](void* dest, std::size_t count) { return reader->read(dest, count, p_abort); });
        // Do not present a changing-length read as a complete sample.
        if (reader->get_size(p_abort) != length) return {};
        p_abort.check();
        return sampled;
    };
    const auto observe_failure = [&]() noexcept {
        artwork_observe_failed_write(receipt, before, buffer.get_ptr(), buffer.get_count(), sample_sidecar);
    };
    try {
        const auto outcome = discogger_write_safety::commit_artwork_with_readback([&]() {
            if (fs->exists(full_path.get_ptr(), p_abort) && matches_on_disk()) {
                return false; // Exact no-op, preserves file and timestamp.
            }
            if (receipt) {
                try { before = sample_sidecar(); }
                catch (const exception_aborted&) { throw; }
                catch (...) { /* advisory pre-write sample unavailable */ }
            }
            p_abort.check();
            discogger_write_safety::artwork_mutation_started(receipt);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
            artwork_qa_maybe_fail(artwork_qa_failure_point::before_sdk_write);
#endif
            fs->rewrite_file(full_path.get_ptr(), p_abort, 10.0, buffer.get_ptr(), buffer.get_count());
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
            artwork_qa_maybe_fail(artwork_qa_failure_point::after_sdk_commit);
#endif
            return true;
        }, matches_on_disk, receipt);
        if (outcome == discogger_write_safety::artwork_commit_result::unverified) {
            throw foo_discogs_exception("Sidecar artwork readback differs after commit. Inspect the file before retrying; no rollback was performed.");
        }
    } catch (const exception_aborted&) {
        // Cancellation must not start another read.
        throw;
    } catch (const foobar2000_io::exception_io &e) {
        observe_failure();
        foo_discogs_exception ex;
        ex << "Error updating or verifying artwork file \"" << full_path << "\" [" << e.what() << "]. Inspect the file before retrying.";
        throw ex;
    } catch (...) {
        observe_failure();
        throw; // preserve the original error, including a failed readback
    }
}

void foo_discogs::embed_image(const MemoryBlock &buffer, metadb_handle_ptr item, GUID embed_guid, abort_callback &p_abort,
                              discogger_write_safety::artwork_journal* journal) {
    // Keep an exact slot identity even for an unknown/custom GUID; no URLs or
    // credential material are included in the transient failure dialog.
    char slot[128];
    const char* slot_name = album_art_ids::name_of(embed_guid);
    std::snprintf(slot, sizeof(slot), "embedded %s [%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X]",
        slot_name ? slot_name : "custom", static_cast<unsigned long>(embed_guid.Data1), static_cast<unsigned>(embed_guid.Data2),
        static_cast<unsigned>(embed_guid.Data3), static_cast<unsigned>(embed_guid.Data4[0]),
        static_cast<unsigned>(embed_guid.Data4[1]), static_cast<unsigned>(embed_guid.Data4[2]),
        static_cast<unsigned>(embed_guid.Data4[3]), static_cast<unsigned>(embed_guid.Data4[4]),
        static_cast<unsigned>(embed_guid.Data4[5]), static_cast<unsigned>(embed_guid.Data4[6]),
        static_cast<unsigned>(embed_guid.Data4[7]));
    auto* receipt = journal ? &journal->begin(slot, item ? item->get_path() : nullptr) : nullptr;
    if (!buffer.get_ptr() || buffer.get_count() == 0) {
        throw foo_discogs_exception("Cannot embed empty artwork data.");
    }
    // Enforce the physical-only boundary here as well as in the task preflight.
    if (!item || item->get_subsong_index() != 0 || !item->get_path() || !item->get_path()[0]) {
        throw foo_discogs_exception("Cannot embed artwork: invalid or virtual physical-file target.");
    }
    static_api_ptr_t<file_lock_manager> api;
    file_lock_ptr lock = api->acquire_write(item->get_path(), p_abort);
    using namespace discogger_write_safety;
    artwork_sample before;
    // Keep the existing SDK lock across the failure observation. The scope of
    // the mutating editor ends before a fresh verifier can inspect its slot.
    try {
        const auto outcome = discogger_write_safety::commit_artwork_with_readback([&]() {
            album_art_editor_instance_ptr editor = album_art_editor_v2::g_open(nullptr, item->get_path(), p_abort);
            album_art_data_ptr previous;
            try {
                previous = editor->query(embed_guid, p_abort);
            } catch (const exception_album_art_not_found&) {
                // Missing picture is different from a failed read of an existing picture.
            }
            if (previous.is_valid() &&
                discogger_write_safety::artwork_bytes_equal(
                    previous->data(), previous->size(), buffer.get_ptr(), buffer.get_count())) {
                return false; // Exact no-op, no remove/set/commit.
            }
            if (receipt) {
                before = previous.is_valid()
                    ? artwork_try_sample([&] { return artwork_capture_memory(previous->data(), previous->size()); })
                    : artwork_absent_sample();
            }
            p_abort.check();
            album_art_data_ptr data = album_art_data_impl::g_create(buffer.get_ptr(), buffer.get_count());
            discogger_write_safety::artwork_mutation_started(receipt);
    #if defined(DISCOGGER_RUNNER_MEDIA_QA)
            artwork_qa_maybe_fail(artwork_qa_failure_point::before_sdk_write);
    #endif
            editor->remove(embed_guid);
            editor->set(embed_guid, data, p_abort);
            editor->commit(p_abort);
    #if defined(DISCOGGER_RUNNER_MEDIA_QA)
            artwork_qa_maybe_fail(artwork_qa_failure_point::after_sdk_commit);
    #endif
            return true;
        }, [&]() {
            // The mutating editor has left scope. Reopen under the same file lock
            // instead of trusting the editor's buffered state after commit.
            album_art_editor_instance_ptr verifier = album_art_editor_v2::g_open(nullptr, item->get_path(), p_abort);
            try {
                album_art_data_ptr actual = verifier->query(embed_guid, p_abort);
                return actual.is_valid() && discogger_write_safety::artwork_bytes_equal(
                    actual->data(), actual->size(), buffer.get_ptr(), buffer.get_count());
            } catch (const exception_album_art_not_found&) {
                return false;
            }
        }, receipt);
        if (outcome == discogger_write_safety::artwork_commit_result::unverified) {
            throw foo_discogs_exception("Embedded artwork readback differs after commit. Inspect the physical file before retrying; no rollback was performed.");
        }
    } catch (const exception_aborted&) {
        throw; // no extra SDK reads after cancellation
    } catch (...) {
        artwork_observe_failed_write(receipt, before, buffer.get_ptr(), buffer.get_count(),
            [&]() -> artwork_sample {
                p_abort.check();
                album_art_editor_instance_ptr reader =
                    album_art_editor_v2::g_open(nullptr, item->get_path(), p_abort);
                try {
                    const auto actual = reader->query(embed_guid, p_abort);
                    p_abort.check();
                    if (!actual.is_valid()) return {};
                    return artwork_capture_memory(actual->data(), actual->size());
                } catch (const exception_album_art_not_found&) {
                    return artwork_absent_sample();
                }
            });
        throw;
    }
}

void foo_discogs::ui_v2_config_callback::ui_fonts_changed() {

	g_hFont = ui_config_manager::get()->query_font(ui_font_lists);
	g_hFontTabs = ui_config_manager::get()->query_font(ui_font_tabs);
	p_discogs->notify(ui_element_notify_font_changed, 0, nullptr, 0);
}

void foo_discogs::ui_v2_config_callback::ui_colors_changed() {
	//..
}

void foo_discogs::notify(const GUID& p_what, t_size p_param1, const void* p_param2, t_size p_param2size) {

	if (ui_v2_cfg_callback) {
		if (p_what == ui_element_notify_font_changed) {

			//FIND RELEASE
			if (find_release_dialog) {
				CustomFont(find_release_dialog->m_hWnd, HIWORD(CONF.custom_font));
				find_release_dialog->Invalidate(true);
			}
			//FIND RELEASE ARTIST
			if (find_release_artist_dialog) {
				CustomFont(find_release_artist_dialog->m_hWnd, HIWORD(CONF.custom_font));
				find_release_artist_dialog->Invalidate(true);
			}
			//TRACK MATCHING
			if (track_matching_dialog) {
				CustomFont(track_matching_dialog->m_hWnd, HIWORD(CONF.custom_font));
				track_matching_dialog->Invalidate(true);
			}
			//PREVIEW TAGS
			if (preview_tags_dialog) {
				CustomFont(preview_tags_dialog->m_hWnd, HIWORD(CONF.custom_font));
				preview_tags_dialog->Invalidate(true);
			}
			//PREVIEW LEADING
			if (preview_modal_tag_dialog) {
				CustomFont(preview_modal_tag_dialog->m_hWnd, HIWORD(CONF.custom_font));
				preview_modal_tag_dialog->Invalidate(true);
			}
			//TAG MAPPING
			if (tag_mappings_dialog) {
				CustomFont(tag_mappings_dialog->m_hWnd, HIWORD(CONF.custom_font));
				tag_mappings_dialog->Invalidate(true);
			}
		}
		return;
	}
	else {
		//..
	}
}

#ifdef CUI_CALLBACK
//cui also calls DUI on font changed when common list font gets modified
void foo_discogs::cui_v2_common_callback::on_font_changed(uint32_t changed_items_mask) const {
	//..
}
#endif

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
void runner_preview_geometry(const std::filesystem::path& folder);
thread_local size_t discogger_qa_writer_submissions = 0;
#include "tests/native-media-writer-qa.inc"
#endif
