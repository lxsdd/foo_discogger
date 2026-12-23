#pragma once

#include <map>
#include <string>
#include <functional>

#include "string_encoded_array.h"
#include "discogs.h"
#include "exception.h"
#include "prompt_dialog.h"
#include "file_info_manager.h"
#include "sdk_helpers.h"

using namespace Discogs;

class persistent_store
{
private:
	std::map<std::string, std::string, std::less<>> store;

public:
	void put(const pfc::string8 &name, const pfc::string8 &value) {
		// Own both strings, including replacement and exceptional paths.
		store.insert_or_assign(std::string(name.get_ptr()), std::string(value.get_ptr()));
	}

	const char * get(const char *name) const {
		auto it = store.find(name);
		if (it != store.cend()) {
			return it->second.c_str();
		}
		else {
			foo_discogs_exception ex;
			ex << "Invalid $pget, unknown: " << name;
			throw ex;
		}
	}

};


class titleformat_hook_impl_multiformat : public titleformat_hook
{
private:
	const Release_ptr *release = nullptr;
	const ReleaseDisc_ptr *release_disc = nullptr;
	const ReleaseTrack_ptr *release_track = nullptr;
	const MasterRelease_ptr *master_release = nullptr;
	const Artist_ptr *artist = nullptr;
	const Image_ptr *image = nullptr;
	file_info_manager_ptr files = nullptr;

	pfc::string8 va_csv;

	fake_threaded_process_status f_status;
	threaded_process_status &p_status;

	const file_info *finfo = nullptr;
	persistent_store *store = nullptr;
	persistent_store *prompt_store = nullptr;
	CPromptDialog* pprompt_dlg = nullptr;
	std::map<const char*, string_encoded_array, cmp_str> custom_map;

public:
	titleformat_hook_impl_multiformat(threaded_process_status &p_status, const Release_ptr *release = nullptr, const ReleaseDisc_ptr *disc = nullptr, const ReleaseTrack_ptr *track = nullptr) :
		p_status(p_status), release(release), release_disc(disc), release_track(track) {}
	titleformat_hook_impl_multiformat(const Artist_ptr *artist) : artist(artist), p_status(f_status) {}
	titleformat_hook_impl_multiformat(threaded_process_status &p_status, const MasterRelease_ptr *master_release, const Release_ptr *release, const Artist_ptr *artist) : artist(artist), master_release(master_release), release(release), p_status(p_status) {}
	titleformat_hook_impl_multiformat(threaded_process_status &p_status, const MasterRelease_ptr *master_release, const Release_ptr *release = nullptr,
		const ReleaseDisc_ptr *release_disc = nullptr, const ReleaseTrack_ptr *release_track = nullptr,
		const file_info *info = nullptr, persistent_store *pstore = nullptr, persistent_store *prompt_store = nullptr, CPromptDialog *pprompt_dlg = nullptr) :
		p_status(p_status), release(release), release_disc(release_disc), release_track(release_track), master_release(master_release), artist(nullptr), finfo(info), store(pstore), prompt_store(prompt_store), pprompt_dlg(pprompt_dlg) {};
	titleformat_hook_impl_multiformat(const Release_ptr *release = nullptr, const ReleaseDisc_ptr *disc = nullptr, const ReleaseTrack_ptr *track = nullptr) :
		release(release), release_disc(disc), release_track(track), p_status(f_status) {};

	void set_va_csv(const char* s) {
		va_csv = s;
	}

	void set_custom(const char *s, string_encoded_array v) {
		custom_map[s] = v;
	}

	void set_image(const Image_ptr *i) {
		image = i;
	}

	void set_track(const ReleaseTrack_ptr *t) {
		release_track = t;
	}

	void set_disc(const ReleaseDisc_ptr *d) {
		release_disc = d;
	}

	void set_release(const Release_ptr *r) {
		release = r;
	}

	void set_master(const MasterRelease_ptr *m) {
		master_release = m;
	}

	void set_artist(const Artist_ptr* a) {
		artist = a;
	}

	void set_files(file_info_manager_ptr f) {
		files = f;
	}

	virtual bool process_field(titleformat_text_out * p_out, const char * p_name, size_t p_name_length, bool &p_found_flag) override;
	virtual bool process_function(titleformat_text_out * p_out, const char * p_name, size_t p_name_length, titleformat_hook_function_params * p_params, bool &p_found_flag) override;
};

typedef std::shared_ptr<titleformat_hook_impl_multiformat> titleformat_hook_impl_multiformat_ptr;
