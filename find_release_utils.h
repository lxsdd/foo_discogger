#pragma once
#include "pfc/pfc.h"
#include <CommCtrl.h>
#include <map>

#include "foo_discogs.h"
#include "discogger_release_id.h"

#ifndef MOUNTEDPARAM_H
#define MOUNTEDPARAM_H

const struct mounted_param {
	size_t master_ndx;
	size_t release_ndx;
	bool bmaster;
	bool brelease;

	mounted_param(size_t master_ndx, size_t release_ndx, bool bmaster, bool brelease)
		: master_ndx(master_ndx), release_ndx(release_ndx), bmaster(bmaster), brelease(brelease) {}
	mounted_param()
		: master_ndx(~size_t(0)), release_ndx(~size_t(0)), bmaster(false), brelease(false) {}

	// Legacy row keys are nonnegative signed ints with two 16-bit fields.
	// 9999 denotes an absent field. Reject unrepresentable coordinates rather
	// than truncating, overflowing into another field or changing row kind.
	bool valid_coordinates() const {
		return (bmaster || brelease) &&
			(!bmaster || (master_ndx <= 0x7fffU && master_ndx != 9999)) &&
			(!brelease || (release_ndx <= 0xffffU && release_ndx != 9999));
	}

	bool is_master() const {
		return bmaster && !brelease && valid_coordinates();
	}
	bool is_release() const {
		return bmaster && brelease && valid_coordinates();
	}
	bool is_nmrelease() const {
		return !bmaster && brelease && valid_coordinates();
	}

	mounted_param(LPARAM lparam) {
		if (lparam < 0 || static_cast<unsigned long long>(lparam) > 0x7fffffffULL) {
			master_ndx = ~size_t(0);
			release_ndx = ~size_t(0);
			bmaster = false;
			brelease = false;
		}
		else {
			master_ndx = HIWORD(lparam);
			release_ndx = LOWORD(lparam);
			bmaster = (master_ndx != 9999);
			brelease = (release_ndx != 9999);
			if (!valid_coordinates()) {
				master_ndx = release_ndx = ~size_t(0);
				bmaster = brelease = false;
			}
		}
	}

	t_size lparam() const {
		if (!valid_coordinates()) return ~t_size(0);
		t_size ires = ~t_size(0);
		if (is_release()) {
			ires = master_ndx << 16;
			ires |= release_ndx;
		}
		else
			if (bmaster) {
				ires = master_ndx << 16 | 9999;
			}
			else
				if (brelease) {
					ires = 9999 << 16 | release_ndx;
				}
		return ires;
	}
};

#endif MOUNTEDPARAM_H

#ifndef IDTRACER_H
#define IDTRACER_H

struct id_tracer {

private:

	size_t artist_id = pfc_infinite;
	size_t artist_ovr_id = pfc_infinite;

	std::vector<size_t> vmulti_artist_ids;

public:
	bool enabled = false;
	bool artist_tag = false;
	bool master_tag = false;
	bool release_tag = false;

	bool is_multi_artist() {

		return vmulti_artist_ids.size();
	}

	const std::vector<size_t> & get_vartist_ids() { return vmulti_artist_ids; }

	size_t artist_i = pfc_infinite;
	size_t master_i = pfc_infinite;
	mounted_param release_i = mounted_param(pfc_infinite, pfc_infinite, false, false);

	size_t artist_pos = pfc_infinite;
	size_t master_pos = pfc_infinite;
	size_t release_pos = pfc_infinite;

	size_t master_id = pfc_infinite;
	size_t release_id = pfc_infinite;

	// artist_id

	size_t get_artist_id() const {
		return artist_id;
	}

	bool get_artist_id_is_vun() const {
		bool is_various = artist_id == 194; //various
		is_various |= artist_id == 355;     //unknown
		is_various |= artist_id == 118760;  //no artist
		return is_various;
	}

	size_t get_artist_ovr_id() const {
		return artist_ovr_id;
	}

	void set_artist_ovr_id(size_t id) {
		artist_ovr_id = id;
	}

	size_t get_artist_id_store() {
		return is_multi_artist() ? vmulti_artist_ids.at(0) : artist_id;
	}

	// has

	bool has_artist() {
		return get_artist_id_store() != pfc_infinite;
	}
	bool has_master() const {
		return master_id != pfc_infinite;
	}
	bool has_release() const {
		return release_id != pfc_infinite;
	}

	bool need_artist() {
		return (
			enabled &&
			!is_multi_artist() && has_artist() &&
			artist_pos == pfc_infinite);
	}

	bool need_master() {
		return (
			enabled &&
			drop_check() &&
			has_master() &&
			master_pos == pfc_infinite && !release_i.is_nmrelease());
	}

	bool need_release() {
		return 
			enabled &&
			drop_check() &&
			has_release() &&
			release_pos == pfc_infinite;
	}

	// reset 

	void artist_reset() {
		artist_pos = pfc_infinite;
	}

	void master_reset() {
		master_pos = pfc_infinite;
	}

	void release_reset() {
		release_pos = pfc_infinite;
	}

	// check

	bool artist_check(const pfc::string8 currentid, int currentndx) {
		if (need_artist()) {
			if (artist_id == std::atoi(currentid)) {
				artist_pos = currentndx;
				return true;
			}
		}
		return false;
	}

	bool release_check(const pfc::string8 currentid, int currentndx, const  mounted_param item, int masterndx, int masteri) {
		if (item.is_master()) {
			if (need_master()) {
				if (master_id == std::atoi(currentid)) {
					master_pos = 0;
					return true;
				}
			}
		}
		else {
			if (item.is_release()) {
				if (need_release()) {
					if (release_id == std::atoi(currentid)) {
						release_pos = 0;
						return true;
					}
				}
			}
			else {
				if (need_release()) {
					if (release_id == std::atoi(currentid)) {
						release_pos = 0;
						release_i = item;
						return true;
					}
				}
			}
		}
		return false;
	}

	bool drop_check() {
		if (has_artist()) {
			if (!has_master() && !has_release()) return true;
			else if (!has_master() && has_release()) return true;
			else if (has_master() && !has_release()) return false;
		}
		else {
			if (!has_master() && has_release()) return true;
			else if (has_master()) return false;
		}
		return false;
	}

	bool has_amr() {
		if (release_i.is_nmrelease()) 
			return has_artist() && has_release();
		else
			return has_artist() && has_master() && has_release();
	}

	void register_artist(pfc::string8 id, size_t & artist_id, std::vector<size_t>& vartists) {

		if (id.get_length() && is_number(id.c_str())) {

			size_t sz_id = atoi(id);

			if (artist_id == ~0) {
				artist_id = sz_id;
			}
			else
			{
				if (sz_id == artist_id) return;

				if (vartists.size() == 0) {
					vartists.emplace_back(artist_id);
				}

				if (std::find(vartists.begin(), vartists.end(),	sz_id) == vartists.end()) {
					vartists.emplace_back(sz_id);
				}
			}
		}
	}

	bool init_tracker_tags(metadb_handle_list items) {
        // Clear all selection-derived state, not the caller's enabled/override state.
        artist_id = master_id = release_id = pfc_infinite;
        artist_i = master_i = artist_pos = master_pos = release_pos = pfc_infinite;
        release_i = mounted_param();
        artist_tag = master_tag = release_tag = false;
        vmulti_artist_ids.clear();
        size_t tmp_artist_id = pfc_infinite;
        discogger_search::local_release_summary masters, releases;
        for (size_t i = 0; i < items.get_count(); ++i) {
            const auto& item = items[i];
            file_info_impl info;
            if (!item || !item->get_info(info)) {
                masters.observe_unavailable();
                releases.observe_unavailable();
                continue;
            }
            const auto observe = [&](discogger_search::local_release_summary& summary, const char* field) {
                const size_t count = info.meta_get_count_by_name(field);
                summary.observe(count, count ? info.meta_get(field, 0) : nullptr);
            };
            observe(masters, TAG_MASTER_RELEASE_ID);
            observe(releases, TAG_RELEASE_ID);
            pfc::string8 walk_artist_id;
            item->format_title(nullptr, walk_artist_id, g_discogs->dc_artist_id_script, nullptr);
            std::vector<pfc::string8> artists;
            walk_artist_id.replace_char(',', ';');
            split(walk_artist_id, ";", 0, artists);
            if (artists.size() > 1) {
                for (auto value : artists) register_artist(trim(value), tmp_artist_id, vmulti_artist_ids);
            } else {
                register_artist(walk_artist_id, tmp_artist_id, vmulti_artist_ids);
            }
        }
        if (tmp_artist_id != pfc_infinite) {
            artist_id = tmp_artist_id;
            artist_tag = true;
        }
        unsigned long parsed = 0;
        if (masters.unanimous_id(parsed)) {
            master_id = static_cast<size_t>(parsed);
            master_tag = true;
        }
        if (releases.unanimous_id(parsed)) {
            release_id = static_cast<size_t>(parsed);
            release_tag = true;
        }
        return has_amr();
    }
};

#endif //IDTRACER_H

#ifndef ROW_COLUMN_DATA_H
#define ROW_COLUMN_DATA_H

struct row_col_data {
	int id = -1;	//master id or release id
	std::list<std::pair<int, pfc::string8>> col_data_list = {}; //column #, column content
};

#endif //ROW_COLUMN_DATA_H

#ifndef FLAGREG
#define FLAGREG

struct flagreg { int ver; uint32_t flag; };

#endif

#ifndef FILTERCACHE_H
#define FILTERCACHE_H

// Visible rows retain cache iterators across lazy version insertion.
// A node-based ordered map preserves those iterators on every insertion.
typedef std::map<int, std::pair<row_col_data, flagreg>> cache_t;
typedef cache_t::iterator cache_iterator_t;

typedef std::vector<std::pair<cache_iterator_t, HTREEITEM>> vec_t;
typedef vec_t::iterator vec_iterator_t;

namespace {
	void find_vec_by_lparam(vec_t& vec_items, int lparam, vec_iterator_t& out) {
		out = std::find_if(vec_items.begin(), vec_items.end(),
			[&](const std::pair<cache_iterator_t, HTREEITEM> e) {
				return e.first->first == lparam; });
	}
	// Discogs master IDs and release IDs are separate namespaces.
	void find_vec_by_master_id(vec_t& vec_items, int id, vec_iterator_t& out) {
		out = std::find_if(vec_items.begin(), vec_items.end(),
			[&](const std::pair<cache_iterator_t, HTREEITEM>& e) {
				return mounted_param(static_cast<LPARAM>(e.first->first)).is_master() &&
					e.first->second.first.id == id; });
	}
}

enum class NodeFlag {
	none = 0,
	added = 1,
	tree_created = 2,
	spawn = 4,
	expanded = 8,
	to_do = 16,
	filterok = 32
};

struct filter_cache {
	cache_t cache;
	int _ver;

	filter_cache() {
		cache = {};
		_ver = 0;
	}

	bool GetCacheFlag(t_size lparam, NodeFlag flagtype) {
		bool bres = false;
		auto it = cache.find(lparam);
		if (it != cache.end()) {

			std::pair<row_col_data, flagreg >& my_rel_cache = it->second;
			flagreg& fr = my_rel_cache.second;

			if ((fr.flag & INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) == INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) {
				bres = true;
			}
			else {
				bres = false;
			}

			bres = bres && fr.ver == _ver;
		}
		else {
			bres = false;
		}
		return bres;
	}

	bool GetCacheFlag(
		cache_iterator_t it_cached_item,
		NodeFlag flagtype, bool* const& val) {

		bool bres = false;
		bool bval = false;
        if (val != nullptr) *val = false;

		if (it_cached_item != cache.end() && it_cached_item->first > -1) {

			flagreg& fr = it_cached_item->second.second;

			if ((fr.flag & INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) == INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) {
				bval = true;
			}
			else {
				bval = false;
			}

			bres = bval && fr.ver == _ver;
			if (val != NULL)
				*val = bval;
		}
		else {
			bres = false;
		}

		return bres;
	}

	bool GetCacheFlag(t_size lparam, NodeFlag flagtype, bool& val) {
        val = false;
		bool bres = false;
		auto it = cache.find(lparam);
		if (it != cache.end()) {
			std::pair<row_col_data, flagreg >& my_rel_cache = it->second;
			flagreg& fr = my_rel_cache.second;

			if ((fr.flag & INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) == INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) {
				val = true;
			}
			else {
				val = false;
			}

			bres = val && fr.ver == _ver;
		}
		else {
			bres = false;
		}
		return bres;
	}

	bool SetCacheFlag(t_size lparam, NodeFlag flagtype, int& val) {
		bool bres = false;
		auto it = cache.find(lparam);

		if (it != cache.end()) {

			std::pair<row_col_data, flagreg >& my_rel_cache = it->second;
			flagreg& fr = my_rel_cache.second;

			switch ((int)flagtype) {
			case 0:
				break;
			case 1:
				break;
			case 2:
				break;
			case (int)NodeFlag::spawn: //4 (downloaded)
				break;
			case (int)NodeFlag::expanded: //8
				break;
			case 16:
				break;
			case /*32*/(int)NodeFlag::filterok:
				fr.ver = _ver;
				break;
			default:
				break;
			}

			if (val == -1) {
				fr.flag ^= INDEXTOSTATEIMAGEMASK((uint32_t)flagtype);
				val = (fr.flag & INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) == INDEXTOSTATEIMAGEMASK((uint32_t)flagtype);
			}
			else if (val) {
				fr.flag |= INDEXTOSTATEIMAGEMASK((uint32_t)flagtype);
			}
			else {
				fr.flag &= ~(INDEXTOSTATEIMAGEMASK((uint32_t)flagtype));
			}
			bres = true;
		}
		else {
			bres = false;
		}
		return bres;
	}

	bool SetCacheFlag(t_size lparam, NodeFlag flagtype, bool val) {
		bool bres = false;
		auto it = cache.find(lparam);
		if (it != cache.end()) {

			std::pair<row_col_data, flagreg >& my_rel_cache = it->second;
			flagreg& fr = my_rel_cache.second;

			switch ((int)flagtype) {
			case 0:
				break;
			case 1:
				break;
			case 2:
				break;
			case (int)NodeFlag::spawn: //4 (downloaded)
				break;
			case (int)NodeFlag::expanded: //8
				break;
			case 16:
				break;
			case /*32*/(int)NodeFlag::filterok:
				fr.ver = _ver;
				break;
			default:
				break;
			}

			if (val) {
				fr.flag |= INDEXTOSTATEIMAGEMASK((uint32_t)flagtype);
			}
			else {
				fr.flag &= ~(INDEXTOSTATEIMAGEMASK((uint32_t)flagtype));
			}
			bres = true;
		}
		else {
			bres = false;
		}
		return bres;
	}

	bool SetCacheFlag(cache_t::iterator& it_cached_item,
		NodeFlag flagtype, int* const& val) {

		bool bres = false;

		if (val != nullptr && it_cached_item != cache.end() && it_cached_item->first > -1) {

			flagreg& fr = it_cached_item->second.second;

			switch ((int)flagtype) {
			case 0:
				break;
			case 1:
				break;
			case 2:
				break;
			case (int)NodeFlag::spawn: //4 (downloaded)
				break;
			case (int)NodeFlag::expanded: //8
				break;
			case 16:
				break;
			case /*32*/(int)NodeFlag::filterok:
				fr.ver = _ver;
				break;
			default:
				break;
			}

			if (*val == -1) {
				fr.flag ^= INDEXTOSTATEIMAGEMASK((uint32_t)flagtype);
				*val = (fr.flag & INDEXTOSTATEIMAGEMASK((uint32_t)flagtype)) == INDEXTOSTATEIMAGEMASK((uint32_t)flagtype);
			}
			else if (*val) {
				fr.flag |= INDEXTOSTATEIMAGEMASK((uint32_t)flagtype);
			}
			else {
				fr.flag &= ~(INDEXTOSTATEIMAGEMASK((uint32_t)flagtype));
			}
			bres = true;
		}
		else {
			bres = false;
		}
		return bres;
	}
};

inline bool title_seams_artist_title(const pfc::string8 artist, const pfc::string8 album, std::pair < pfc::string8, pfc::string8>& at_pair) {

	bool bres = false;

	std::vector<pfc::string8> vsplit_title;
	split(album, "-", 0, vsplit_title);
	if (vsplit_title.size() == 2) {
		bool artist_match = artist.equals(trim(vsplit_title[0]));
		if (artist_match) {
			//artist from title
			at_pair.first = artist;
			//album title from title
			at_pair.second = trim(vsplit_title[1]);
			bres = true;
		}
	}
	else {
		bres = false;
	}
	return bres;
}

#endif
