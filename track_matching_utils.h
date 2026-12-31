#pragma once
#include "discogs.h"
#include "conf.h"
#include <memory>
#include <cstring>
#include "discogger_artwork_noop.h"
#include "utils.h"
#include "libPPUI/CListControlOwnerData.h"

pfc::string8 duration_to_str(int seconds);
size_t get_extended_style(HWND list);
std::vector<int> build_woas_libppui(CListControlOwnerData* uilist, double tile_multi);

bool isPrimary(pfc::string8 type);
bool fixPrimary(pfc::string8& type);

typedef std::pair<LPARAM, std::vector<pfc::string8>> lvrow;
typedef std::vector<lvrow> vlvrow; //lv row container
typedef std::pair<HWND, vlvrow> hwndrow; //lv list
typedef std::vector<hwndrow> vlvlist; //lv list container

enum class af { alb_emb, alb_sd, alb_ovr, art_emb, art_sd, art_ovr };
enum class art_src { unknown, alb, art };

const size_t kBlockSize = 31;		//0..30
const size_t kMax_Artwork = 200;	//alb + art -> 400

struct lv_art_param {
	size_t ndx;
	art_src src;

	lv_art_param(LPARAM lparam) {
		src = HIWORD(lparam) == (int)art_src::alb ? art_src::alb : art_src::art;
		ndx = LOWORD(lparam);
	}

	lv_art_param(size_t list_position, art_src source)
		:ndx(list_position), src(source) {}

	size_t lv_position() { return ndx; }
	art_src art_source() { return src; }

	bool is_album() { return src == art_src::alb; }

	LPARAM lparam() { return MAKELPARAM(ndx, (int)src); }
};

enum {
	ID_PREVIEW_CMD_BACK = 1,
	ID_PREVIEW_CMD_PREVIEW,
	ID_PREVIEW_CMD_WRITE_TAGS,
	ID_PREVIEW_CMD_WRITE_ARTWORK,
	ID_ART_TOOGLE_TRACK_ART_MODES,
	ID_SELECT_ALL,
	ID_INVERT_SELECTION,
	ID_REMOVE,
	ID_CROP,
	ID_CLIPBOARD_COPY,
	ID_SPACE,
	ID_ROW_NUMBERS,
	ID_SUBMENU_SELECTOR_ALIGN,
	ID_LEFT_ALIGN,
	ID_CENTER_ALIGN,
	ID_RIGHT_ALIGN,
	ID_ART_WRITE,
	ID_ART_OVR,
	ID_ART_EMBED,
	ID_ART_RESET,
	ID_SUBMENU_SELECTOR_TEMPLATES,
	ID_ART_DETAIL,
	ID_ART_TILE,
	ID_ART_PREVIEW,
	ID_ART_IMAGE_VIEWER,
	ID_ART_TEMPLATE1,
	ID_ART_TEMPLATE2,
	ID_ART_TEMPLATE3,
	ID_ART_TEMPLATE4,
	ID_ART_TEMPLATE5,
};

typedef pfc::array_t<GUID> uartwork_guids;

const struct uartwork {

	t_uint32 ucfg_album_embed;
	t_uint32 ucfg_album_save_to_dir;
	t_uint32 ucfg_album_save_all;
	t_uint32 ucfg_album_ovr;
	t_uint32 ucfg_art_embed;
	t_uint32 ucfg_art_save_to_dir;
	t_uint32 ucfg_art_save_all;
	t_uint32 ucfg_art_ovr;

	bool init;
	const bool init_done() {
		return init;
	}

	t_uint32 setbitflag(t_uint32& key, size_t pos, bool val) {
		t_uint32 bitmask = 1 << pos;
		if (val) key |= bitmask;
		else key &= ~(bitmask);

		return key;
	}

	t_uint32 setbitflag_range(af an_af, bool val, size_t from, size_t to) {
		t_uint32* key = fl_pval(an_af);
		for (size_t i = from; i < to; i++) {
			t_uint32 bitmask = 1 << i;
			if (val) *key |= bitmask;
			else *key &= ~(bitmask);
		}
		return *key;
	}

	t_uint32* fl_pval(af an_af) {
		switch (an_af) {
		case (af::alb_emb): return &ucfg_album_embed;
		case (af::alb_sd): return &ucfg_album_save_to_dir;
		case (af::alb_ovr): return &ucfg_album_ovr;
		case (af::art_emb): return &ucfg_art_embed;
		case (af::art_sd): return &ucfg_art_save_to_dir;
		case (af::art_ovr): return &ucfg_art_ovr;
		default: PFC_ASSERT(false);
		}
		return 0;
	}

	void setflag(af fl, size_t pos,  bool val) {
		PFC_ASSERT(pos <= kBlockSize); 
		if (fl == af::alb_emb)			{ setbitflag(ucfg_album_embed, pos, val); }
		else if (fl == af::alb_sd)		{ setbitflag(ucfg_album_save_to_dir, pos, val);
											if (!val) setflag(af::alb_ovr, pos, false); }

		else if (fl == af::alb_ovr)		{
			setbitflag(ucfg_album_ovr, pos, (ucfg_album_save_to_dir || init_done()) && val);
		}
		else if (fl == af::art_emb)		{ setbitflag(ucfg_art_embed, pos, val); }
		else if (fl == af::art_sd)		{ setbitflag(ucfg_art_save_to_dir, pos, val); 
											if (!val) setflag(af::art_ovr, pos, false); }
		else if (fl == af::art_ovr)		{
			setbitflag(ucfg_art_ovr, pos, (ucfg_art_save_to_dir || init_done()) && val);
		}
	}

	void setflag_range(af an_af, bool val, size_t from, size_t to) {

		PFC_ASSERT(to <= kBlockSize);
		setbitflag_range(an_af, val, from, to);
	}

	bool getbitflag(af an_af, size_t pos) {

		t_uint32* key = fl_pval(an_af);
		t_uint32 bitmask = 1 << pos;
		return (*key & bitmask) == bitmask;
	}

	bool getflag(af fl, size_t pos) {
		PFC_ASSERT(pos <= kBlockSize); //30bits
		return getbitflag(fl, pos);
	}

	uartwork(
		bool cfg_album_embed,
		bool cfg_album_save_to_dir,
		bool cfg_album_save_all,
		bool cfg_album_ovr,
		bool cfg_art_embed,
		bool cfg_art_save_to_dir,
		bool cfg_art_save_all,
		bool cfg_art_ovr,
		bool &init
	) : init(init) {

		ucfg_album_embed = 0;
		ucfg_album_save_to_dir = 0;
		ucfg_album_save_all = 0;
		ucfg_album_ovr = 0;
		ucfg_art_embed = 0;
		ucfg_art_save_to_dir = 0;
		ucfg_art_save_all = 0;
		ucfg_art_ovr = 0;
		ucfg_album_embed = (cfg_album_embed ? setbitflag_range(af::alb_emb, true, 0, 31) : 0);
		ucfg_album_save_to_dir = (cfg_album_save_to_dir ? setbitflag_range(af::alb_sd, true, 0, 1) : 0);
		ucfg_album_save_all = ucfg_album_save_all;
		ucfg_album_ovr = ((cfg_album_save_to_dir || cfg_album_embed) && cfg_album_ovr ? setbitflag_range(af::alb_ovr, true, 0, 31) : 0);

		ucfg_art_embed = (cfg_art_embed ? setbitflag_range(af::art_emb, true, 0, 31) : 0);
		ucfg_art_save_to_dir = (cfg_art_save_to_dir ? setbitflag_range(af::art_sd, true, 0, 1) : 0);
		ucfg_art_save_all = ucfg_art_save_all;
		ucfg_art_ovr = ((cfg_art_save_to_dir || cfg_art_embed) &&  cfg_art_ovr ? setbitflag_range(af::art_ovr, true, 0, 31) : 0);
	}

	uartwork(bool &init) : init(init) {

		ucfg_album_embed = 0;
		ucfg_album_save_to_dir = 0;
		ucfg_album_save_all = 0;
		ucfg_album_ovr = 0;
		ucfg_art_embed = 0;
		ucfg_art_save_to_dir = 0;
		ucfg_art_save_all = 0;
		ucfg_art_ovr = 0;
	}

	inline bool operator==(const uartwork& rhs) const {

		return (ucfg_album_embed == rhs.ucfg_album_embed &&
			ucfg_album_save_to_dir == rhs.ucfg_album_save_to_dir &&
			ucfg_album_save_all == rhs.ucfg_album_save_all &&
			ucfg_album_ovr == rhs.ucfg_album_ovr &&
			ucfg_art_embed == rhs.ucfg_art_embed &&
			ucfg_art_save_to_dir == rhs.ucfg_art_save_to_dir &&
			ucfg_art_save_all == rhs.ucfg_art_save_all &&
			ucfg_art_ovr == rhs.ucfg_art_ovr &&
			init == rhs.init);
	}

	uartwork(const CConf & conf) {

		*this = uartwork(
			conf.embed_album_art,
			conf.save_album_art,
			conf.album_art_fetch_all,
			conf.album_art_overwrite,
			conf.embed_artist_art,
			conf.save_artist_art,
			conf.artist_art_fetch_all,
			conf.artist_art_overwrite,
			this->init
		);
	}

	bool isEmpty() {
		return (ucfg_album_embed == 0 &&
			ucfg_album_save_to_dir == 0 &&
			ucfg_album_save_all == 0 &&
			ucfg_album_ovr == 0 &&
			ucfg_art_embed == 0 &&
			ucfg_art_save_to_dir == 0 &&
			ucfg_art_save_all == 0 &&
			ucfg_art_ovr == 0);
	}
};

const struct multi_uartwork {

	std::vector<uartwork> vuart;

	bool file_match = false;
	bool init = false;

	void prep_block(size_t ndx) {
		if (vuart.size() < ndx + 1) {
			while (vuart.size() < ndx + 1) {
				auto uart = vuart.emplace_back(std::move(uartwork(init)));
			}
		}
	}

	std::pair<size_t, size_t> get_block(size_t pos) {
		auto pres = std::pair(pos / kBlockSize, pos % (kBlockSize));
		prep_block(pres.first); 
		return pres;
	}

	t_uint32 setbitflag(t_uint32& key, size_t pos, bool val) {
		auto pbp = get_block(pos);
		return vuart.at(pbp.first).setbitflag(key, pbp.second, val);
	}

	t_uint32 setbitflag_range(af an_af, bool val, size_t from, size_t to) {

		auto pbp_first = get_block(from);
		auto pbp_last = get_block(to);

		bool block_range = pbp_last.first - pbp_first.first;

		for (size_t i = pbp_first.first; i <= pbp_last.first; i++) {

			if (i == pbp_first.first) {
				//first block
				size_t ito = block_range ? kBlockSize : pbp_last.second;
				vuart.at(i).setbitflag_range(an_af, val, pbp_first.second, ito);
			}
			else if (i == pbp_last.first) {
				//last block
				if (block_range) {
					vuart.at(i).setbitflag_range(an_af, val, 0, pbp_last.second);
				}
			}
			else {
				//intermediates
				vuart.at(i).setbitflag_range(an_af, val, 0, kBlockSize);
			}
		}
		return 0;
	}

	void setflag(af fl, size_t pos, bool val) {
		auto pbp = get_block(pos);
		vuart.at(pbp.first).setflag(fl, pbp.second, val);
	}

	void setflag_range(af fl, bool val, size_t from, size_t to) {

		setbitflag_range(fl, val, from, to);
	}

	bool getbitflag(af an_af, size_t pos) {
		auto pbp = get_block(pos);
		return vuart.at(pbp.first).getbitflag(an_af, pbp.second);
	}

	bool save_to_dir(const art_src src) const {
		return std::find_if(vuart.begin(), vuart.end(),	[=](const auto & uart) {
			return src == art_src::alb? uart.ucfg_album_save_to_dir != 0 : uart.ucfg_art_save_to_dir != 0;
			}) != vuart.end();
	}

	bool embed_art(const art_src src) const {
		return std::find_if(vuart.begin(), vuart.end(),	[=](const auto & uart) {
			return src == art_src::alb ? uart.ucfg_album_embed != 0 : uart.ucfg_art_embed != 0;
			}) != vuart.end();
	}

	bool ovr_art(const art_src src) const {
		return std::find_if(vuart.begin(), vuart.end(), [=](const auto & uart) {
			return src == art_src::alb ? uart.ucfg_album_ovr != 0 : uart.ucfg_art_ovr != 0;
			}) != vuart.end();
	}

	bool getflag(af fl, size_t pos) {
		auto pbp = get_block(pos);
		return vuart.at(pbp.first).getflag(fl, pbp.second);
	}

    bool getflag_readonly(af flag, size_t pos) const {
        using discogger_write_safety::artwork_flag_at;
        switch (flag) {
        case af::alb_emb: return artwork_flag_at(vuart, pos, kBlockSize, &uartwork::ucfg_album_embed);
        case af::alb_sd: return artwork_flag_at(vuart, pos, kBlockSize, &uartwork::ucfg_album_save_to_dir);
        case af::alb_ovr: return artwork_flag_at(vuart, pos, kBlockSize, &uartwork::ucfg_album_ovr);
        case af::art_emb: return artwork_flag_at(vuart, pos, kBlockSize, &uartwork::ucfg_art_embed);
        case af::art_sd: return artwork_flag_at(vuart, pos, kBlockSize, &uartwork::ucfg_art_save_to_dir);
        case af::art_ovr: return artwork_flag_at(vuart, pos, kBlockSize, &uartwork::ucfg_art_ovr);
        }
        return false;
    }

	multi_uartwork(
		bool cfg_album_embed,
		bool cfg_album_save_to_dir,
		bool cfg_album_ovr,
		bool cfg_art_embed,
		bool cfg_art_save_to_dir,
		bool cfg_art_ovr) {

		uartwork uart = vuart.emplace_back(std::move(uartwork(cfg_album_embed,
			cfg_album_save_to_dir,
			0,
			cfg_album_ovr,
			cfg_art_embed,
			cfg_art_save_to_dir,
			0,
			cfg_art_ovr, init)));
		init = true;
	}

	multi_uartwork() {

		init = false;
	};

	inline bool operator==(const multi_uartwork& rhs) const {

		if (file_match != rhs.file_match) return false;

		if (vuart.size() != rhs.vuart.size()) return false;
		if (!vuart.size()) {
			return !rhs.vuart.size();
		}

		for (auto uart = vuart.begin(); uart != vuart.end(); uart++) {
			size_t ndx = std::distance(vuart.begin(), uart);
			bool eq = ( * uart == rhs.vuart.at(ndx));
			if (!eq) return false;
		}
		return true;
	}

	multi_uartwork(const CConf& conf) : multi_uartwork(
		conf.embed_album_art,
		conf.save_album_art,
		conf.album_art_overwrite,
		conf.embed_artist_art,
		conf.save_artist_art,
		conf.artist_art_overwrite
	) {
		init = true;
	}

	multi_uartwork(const CConf& conf, Discogs::Release_ptr release);

	bool isEmpty() {
		for ( uartwork uart : vuart) {
			if (!(uart == uartwork(init))) return false;
		}
		return true;
	}
};

inline uartwork_guids CONF_ARTWORK_GUIDS;
inline multi_uartwork CONF_MULTI_ARTWORK;

// Capture on the initiating UI thread, not during the background operation.
struct artwork_request_settings {
    CConf config;
    multi_uartwork selection;
    uartwork_guids guids;

    artwork_request_settings(const CConf& source, const multi_uartwork& chosen,
                             const uartwork_guids& ids)
        : selection(chosen), guids(ids) {
        config.save_album_art = source.save_album_art;
        config.embed_album_art = source.embed_album_art;
        config.album_art_overwrite = source.album_art_overwrite;
        config.album_art_fetch_all = source.album_art_fetch_all;
        config.save_artist_art = source.save_artist_art;
        config.embed_artist_art = source.embed_artist_art;
        config.artist_art_overwrite = source.artist_art_overwrite;
        config.artist_art_fetch_all = source.artist_art_fetch_all;
        config.album_art_directory_string = static_cast<const pfc::string8&>(source.album_art_directory_string);
        config.album_art_filename_string = static_cast<const pfc::string8&>(source.album_art_filename_string);
        config.artist_art_directory_string = static_cast<const pfc::string8&>(source.artist_art_directory_string);
        config.artist_art_filename_string = static_cast<const pfc::string8&>(source.artist_art_filename_string);
    }
};
using artwork_request_ptr = std::shared_ptr<const artwork_request_settings>;
inline artwork_request_ptr capture_artwork_request() {
    return std::make_shared<const artwork_request_settings>(CONF, CONF_MULTI_ARTWORK, CONF_ARTWORK_GUIDS);
}

// Both Write commands must apply the same conservative replacement policy.
// Custom per-image selection can replace embedded or external images even
// when the global overwrite option is off.
inline bool artwork_replacement_confirmation_required(
    const artwork_request_settings& request, Discogs::Release_ptr release,
    bool skip, bool tag_mask_active, bool prompt_disabled) {
    if (skip || tag_mask_active || prompt_disabled) return false;
    const auto& c = request.config;
    const bool custom = !(request.selection == multi_uartwork(c, release));
    return (c.save_album_art && c.album_art_overwrite) ||
        (c.save_artist_art && c.artist_art_overwrite) ||
        c.embed_album_art || c.embed_artist_art || custom;
}

// Compare the entire immutable request used by the task, including outputs,
// per-image flags and GUID order; checking global boolean options is not
// sufficient after a modal message has pumped the UI queue.
inline bool same_artwork_request(const artwork_request_settings& left,
                                 const artwork_request_settings& right) {
    const auto& a = left.config;
    const auto& b = right.config;
    if (a.save_album_art != b.save_album_art || a.save_artist_art != b.save_artist_art ||
        a.embed_album_art != b.embed_album_art || a.embed_artist_art != b.embed_artist_art ||
        a.album_art_overwrite != b.album_art_overwrite || a.artist_art_overwrite != b.artist_art_overwrite ||
        a.album_art_fetch_all != b.album_art_fetch_all || a.artist_art_fetch_all != b.artist_art_fetch_all ||
        std::strcmp(static_cast<const char*>(a.album_art_directory_string), static_cast<const char*>(b.album_art_directory_string)) ||
        std::strcmp(static_cast<const char*>(a.album_art_filename_string), static_cast<const char*>(b.album_art_filename_string)) ||
        std::strcmp(static_cast<const char*>(a.artist_art_directory_string), static_cast<const char*>(b.artist_art_directory_string)) ||
        std::strcmp(static_cast<const char*>(a.artist_art_filename_string), static_cast<const char*>(b.artist_art_filename_string)) ||
        left.selection.init != right.selection.init || !(left.selection == right.selection) ||
        left.guids.get_count() != right.guids.get_count()) return false;
    for (size_t i = 0; i < left.guids.get_count(); ++i)
        if (!pfc::guid_equal(left.guids[i], right.guids[i])) return false;
    return true;
}

const pfc::string8 THUMB_EXTENSION = ".png";
const size_t FLAG_FIRST_COL = 3;

typedef std::pair<std::pair<HICON, HBITMAP>, std::pair<HICON, HBITMAP>> imgpairs;

// Image lists borrow bitmaps. Presenters retain the actual icons.
inline void release_preview_icons(std::pair<HICON, HICON>& icons) noexcept {
    const auto first = icons.first;
    const auto second = icons.second;
    icons = {};
    if (first) DestroyIcon(first);
    if (second && second != first) DestroyIcon(second);
}
inline void release_preview_images(imgpairs& images) noexcept {
    std::pair<HICON, HICON> icons{images.first.first, images.second.first};
    const auto small_bitmap = images.first.second;
    const auto mini_bitmap = images.second.second;
    images = {};
    release_preview_icons(icons);
    if (small_bitmap) DeleteObject(small_bitmap);
    if (mini_bitmap && mini_bitmap != small_bitmap) DeleteObject(mini_bitmap);
}
inline void take_preview_icons(std::pair<HICON, HICON>& destination, imgpairs& source) noexcept {
    release_preview_icons(destination);
    destination = {source.first.first, source.second.first};
    source.first.first = nullptr;
    source.second.first = nullptr;
}
struct scoped_preview_images {
    imgpairs& images;
    ~scoped_preview_images() { release_preview_images(images); }
};

imgpairs MemoryBlockToTmpBitmap(std::pair<pfc::string8, pfc::string8> n8_cache_paths, /*size_t pos,*/ const MemoryBlock& small_art);
imgpairs GenerateTmpBitmapsFromRealSize(pfc::string8 release_id, size_t pos, pfc::string8 source_full_path, std::pair<pfc::string8, pfc::string8> &temp_file_names);
std::pair<pfc::string8, pfc::string8> ReadDimSizeFromFile(pfc::string8 path, pfc::string8 file_name);
bool discogger_decodable_artwork(const MemoryBlock& buffer);
MemoryBlock MemoryBlockToPngIcon(const MemoryBlock& buffer);
