#include "stdafx.h"
#include "tests/native_stage_timings.h"

#include <GdiPlus.h>
#include "libPPUI/gdiplus_helpers.h"
#include <vector>
#include <limits>
#include "CGdiPlusBitmap.h"
#pragma comment(lib, "gdiplus.lib")

#include "discogs_interface.h"
#include "ol_cache.h"
#include "track_matching_utils.h"
#include "discogger_file_size_units.h"

using namespace Gdiplus;

// C++20 path::u8string uses char8_t: preserve UTF-8 bytes, not the ANSI codepage.
static pfc::string8 filesystem_path_utf8(const std::filesystem::path& path) {
	const auto utf8 = path.u8string();
	return pfc::string8(reinterpret_cast<const char*>(utf8.c_str()));
}

inline bool GdipErrorMsg(int code, const pfc::string8 path, pfc::string8& outmsg) {
	bool bret = 0;
	outmsg << " | ";
	switch (code) {
	case Gdiplus::Ok:                         outmsg << "Ok";                           bret = 1;
	case Gdiplus::GenericError:               outmsg << "Generic Error";                bret = 0;
	case Gdiplus::InvalidParameter:           outmsg << "Invalid Parameter";            bret = 0;
	case Gdiplus::OutOfMemory:                outmsg << "Out Of Memory";                bret = 0;
	case Gdiplus::ObjectBusy:                 outmsg << "Object Busy";                  bret = 0;
	case Gdiplus::InsufficientBuffer:         outmsg << "Insufficient Buffer";          bret = 0;
	case Gdiplus::NotImplemented:             outmsg << "Not Implemented";              bret = 0;
	case Gdiplus::Win32Error:                 outmsg << "Win32 Error";                  bret = 0;
	case Gdiplus::Aborted:                    outmsg << "Aborted";                      bret = 0;
	case Gdiplus::FileNotFound:               outmsg << "File Not Found";               bret = 0;
	case Gdiplus::ValueOverflow:              outmsg << "Value Overflow";               bret = 0;
	case Gdiplus::AccessDenied:               outmsg << "Access Denied";                bret = 0;
	case Gdiplus::UnknownImageFormat:         outmsg << "Unknown Image Format";         bret = 0;
	case Gdiplus::FontFamilyNotFound:         outmsg << "Font Family Not Found";        bret = 0;
	case Gdiplus::FontStyleNotFound:          outmsg << "Font Style Not Found";         bret = 0;
	case Gdiplus::NotTrueTypeFont:            outmsg << "Not TruType Font";             bret = 0;
	case Gdiplus::UnsupportedGdiplusVersion:  outmsg << "Unsupported Gdiplus Version";  bret = 0;
	case Gdiplus::GdiplusNotInitialized:      outmsg << "Gdiplus Not Initialized";      bret = 0;
	case Gdiplus::PropertyNotFound:           outmsg << "Property Not Found";           bret = 0;
	case Gdiplus::PropertyNotSupported:       outmsg << "Property Not Supported";       bret = 0;
	default:                                  outmsg << "Unknown Error";                bret = 0;
	}

	outmsg << " | ";
	outmsg << path;

	return bret;
}

multi_uartwork::multi_uartwork(const CConf& conf, Discogs::Release_ptr release) {

	if (!release) {
		return;
	}

	size_t calbum_art = release->images.get_count();
	size_t cartist_art = 0;

	for (auto wra : release->artists) {
		if (wra->full_artist) {
			cartist_art += wra->full_artist->images.get_count();
		}
	}

	size_t ctotal_art = calbum_art + cartist_art;

	// album attributes

	if (calbum_art) {

		if (conf.save_album_art) {

			setflag(af::alb_sd, 0, true);

			//ovr
			if (conf.album_art_overwrite)

				setflag(af::alb_ovr, 0, true);
		}

		if (conf.embed_album_art) {

			setflag(af::alb_emb, 0, true);
		}

		if (conf.album_art_fetch_all && conf.save_album_art) {

			setbitflag_range(af::alb_sd, true, 0, calbum_art);

			//ovr
			if (conf.album_art_overwrite)
				setbitflag_range(af::alb_ovr, true, 0, calbum_art);
		}
	}

	// artist attributes

	if (cartist_art) {

		if (conf.save_artist_art) {
			Discogs::Artist_ptr artist;
			size_t walk_artists_ndx = 0;
			size_t ndx;
			while (walk_artists_ndx < cartist_art) {

				if (discogs_interface->img_artists_ndx_to_artist(release, walk_artists_ndx, artist, ndx)) {
					if (ndx == 0) {
						setflag(af::art_sd, walk_artists_ndx, true);
						walk_artists_ndx += artist->images.get_count() -1;
					}
				}
				walk_artists_ndx++;
			}

			//ovr
			if (conf.artist_art_overwrite)
				setflag(af::art_ovr, 0, true);
		}

		if (conf.embed_artist_art) {

			setflag(af::art_emb, 0, true);
		}

		if (conf.artist_art_fetch_all && conf.save_artist_art) {

			setbitflag_range(af::art_sd, true, 0, cartist_art);

			//ovr
			if (conf.artist_art_overwrite)
				setbitflag_range(af::art_ovr, true, 0, cartist_art);
		}
	}

	init = true;
}

pfc::string8 duration_to_str(int seconds) {
	int hours = seconds / 3600;
	seconds %= 3600;
	int minutes = seconds / 60;
	seconds = seconds % 60;
	pfc::string8 result = "";
	if (hours) {
		result << hours << ":";
	}
	if (hours && minutes < 10) {
		result << "0";
	}
	result << minutes << ":";
	if (seconds < 10) {
		result << "0";
	}
	result << seconds;
	return result;
}

size_t get_extended_style(HWND list) {
	DWORD dwStyle = ::SendMessage(list,	LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0);
	return static_cast<size_t>(dwStyle);
}

std::vector<int> build_woas_libppui(CListControlOwnerData* ui_list, double tile_multi) {

	std::vector<int> vw_res = {};
	CHeaderCtrl header_ctrl = ui_list->GetHeaderCtrl();

	//header not available
	if (!header_ctrl) return vw_res;

	int ccol = ui_list->GetColumnCount();
	if (!ccol) 	return vw_res;

	vw_res.resize(ccol);

	//columns order
	std::vector<int> v_order;
	v_order.resize(ccol);
	header_ctrl.GetOrderArray(ccol, &v_order[0]);

	//justification
	for (auto it_woa = vw_res.begin(); it_woa != vw_res.end(); ++it_woa) {
		int index = std::distance(vw_res.begin(), it_woa);

		HDITEM headerItem = { 0 }; headerItem.mask = HDI_FORMAT /*| HDI_WIDTH*/;
		header_ctrl.GetItem(index, &headerItem);

		int justify_masked = (headerItem.fmt & LVCFMT_JUSTIFYMASK);
		int lwoa = justify_masked * 10 + v_order[index];

		int hwoa = ui_list->GetColumnWidthF(index);
		if (it_woa == vw_res.begin()) {
			hwoa = (double)hwoa * tile_multi;
		}
		//store woa
		*it_woa = MAKELPARAM(lwoa, hwoa);
	}
	return vw_res;
}

bool isPrimary(pfc::string8 type) {
	return STR_EQUAL(type, "primary") || STR_EQUAL(type, "secondary+");
}

//discogs artwork list, fixes missing primary item
bool fixPrimary(pfc::string8& type) {
	if (STR_EQUAL(type, "secondary") && !isPrimary(type)) {
		type << "+";
		return true;
	}
	return false;
}

//human readable file sizes
double roundOff(double n) {
	double d = n * 100.0;
	int i = d + 0.5;
	d = (float)i / 100.0;
	return d;
}

pfc::string8 round_file_size_units(size_t size) {
	static const char* SIZES[] = { "B", "KB", "MB", "GB", "TB" };
	const auto units = discogger_file_size::split(size);
	const size_t div = units.unit_index;
	const size_t rem = units.remainder;
	size = units.whole;

	double size_d = (float)size + (float)rem / 1024.0;
	size_d = roundOff(size_d);

	char cftos[10 + 1];
	pfc::float_to_string(cftos, 10, size_d, 0, false);
	pfc::string8 result(cftos, 10);
	result << " " << SIZES[div];
	return result;
}

//generate cache thumbnails files and hbitmaps from artwork preview memoryblock
imgpairs MemoryBlockToTmpBitmap(std::pair<pfc::string8, pfc::string8> n8_cache_paths, /*size_t pos,*/ const MemoryBlock& small_art) {

	if (!small_art.get_count()) return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };

	pfc::string8 temp_file_small(n8_cache_paths.first);
	pfc::string8 temp_file_mini(n8_cache_paths.second);

	std::filesystem::path os_file_small = std::filesystem::u8path(temp_file_small.c_str());
	std::filesystem::path os_file_mini = std::filesystem::u8path(temp_file_mini.c_str());

	auto jf = _wopen(os_file_small.wstring().c_str(), _O_CREAT | _O_TRUNC | _O_RDWR | _O_BINARY, _S_IWRITE);
	if (jf == -1) {
		pfc::string8 msg("can't open ");
		msg << temp_file_small;
		log_msg(msg);
		return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };
	}
	else {
		//write small thumb (aprox. 150x150)
		auto w = _write(jf, small_art.get_ptr(), small_art.get_size());
		if (w != small_art.get_size()) {
			_close(jf);
			pfc::string8 msg("error writing ");
			msg << temp_file_small;
			log_msg(msg);
			return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };
		}
		_close(jf);
	}

	Bitmap bmSmall(os_file_small.wstring().c_str());

	HBITMAP hBmSmall = nullptr, hBmMini = nullptr;
	HICON hIconSmall = nullptr, hIconMini = nullptr;

	//Get hBmSmall (150x150 aprox)
	if (bmSmall.GetHBITMAP(Color(255, 255, 255)/*Color::Black*/, &hBmSmall) == Gdiplus::Ok) {
		// Only the icon is returned. Release the temporary GDI bitmap before any fallible work.
		DeleteObject(hBmSmall);
		hBmSmall = nullptr;
		if (bmSmall.GetHICON(&hIconSmall) != Gdiplus::Ok) hIconSmall = nullptr;

        // Fit in pixel coordinates. Embedded print DPI must not shift or crop artwork.
        const int width = static_cast<int>(bmSmall.GetWidth());
        const int height = static_cast<int>(bmSmall.GetHeight());
        if (width <= 0 || height <= 0) {
            if (hIconSmall) DestroyIcon(hIconSmall);
            return {};
        }
        Gdiplus::Bitmap imgMini(48, 48, PixelFormat32bppARGB);
        {
            const double scale = 48.0 / (std::max)(width, height);
            const int w = (std::max)(1, static_cast<int>(width * scale + 0.5));
            const int h = (std::max)(1, static_cast<int>(height * scale + 0.5));
            Gdiplus::Graphics g(&imgMini);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            if (g.Clear(Gdiplus::Color(0, 0, 0, 0)) != Gdiplus::Ok ||
                g.DrawImage(&bmSmall, Gdiplus::Rect((48-w)/2, (48-h)/2, w, h),
                            0, 0, width, height, Gdiplus::UnitPixel) != Gdiplus::Ok) {
                if (hIconSmall) DestroyIcon(hIconSmall);
                return {};
            }
        }

		auto jf = _wopen(os_file_mini.wstring().c_str(), _O_CREAT | _O_TRUNC | _O_RDWR | _O_BINARY, _S_IWRITE);

		if (jf == -1) {
			pfc::string8 msg("can't open ");
			msg << temp_file_mini;
			log_msg(msg);
			if (hIconSmall) DestroyIcon(hIconSmall);
			return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };
		}
		else {
			_close(jf);
		}

		CLSID pngClsid;
		HRESULT hres = CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}", &pngClsid);

		//write mini thumb
		hres = imgMini.Save(os_file_mini.wstring().c_str(), &pngClsid, NULL);

		if (hres != Gdiplus::Status::Ok) {
			pfc::string8 err = "Error saving small preview tmp bitmap: ";
			GdipErrorMsg(hres, filesystem_path_utf8(os_file_mini), err);
			log_msg(err);
			if (hIconSmall) DestroyIcon(hIconSmall);
			return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };
		}

		// The same pixels are already decoded in memory.
		auto& bmMini = imgMini;

		//Get hBmMini (48x48)
		hres = bmMini.GetHBITMAP(Color(255, 255, 255)/*Color::Black*/, &hBmMini);
		if (hres != Gdiplus::Ok) {
			pfc::string8 err = "GdiPlus error (GetHBITMAP Small preview 48x48)";
			GdipErrorMsg(hres, filesystem_path_utf8(os_file_mini), err);
			log_msg(err);
			return imgpairs{ {hIconSmall, nullptr}, {nullptr, nullptr } };
		}
		else {
			if (bmMini.GetHICON(&hIconMini) != Gdiplus::Ok) hIconMini = nullptr;
			DeleteObject(hBmMini);
		}

	}
	else {
		log_msg("GdiPlus error (GetHBITMAP Small preview)");
	}

	return std::pair(std::pair(hIconSmall, nullptr), std::pair(hIconMini, nullptr));
}
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
void runner_preview_geometry(const std::filesystem::path& folder) {
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok)
        throw std::runtime_error("Preview startup failed");
    struct shutdown_guard {
        ULONG_PTR token;
        ~shutdown_guard() { Gdiplus::GdiplusShutdown(token); }
    } shutdown{token};
    for (int shape = 0; shape < 3; ++shape) {
        const int w = shape == 1 ? 48 : 96, h = shape == 0 ? 48 : 96;
        const auto base = folder / ("preview-test-" + std::to_string(shape));
        const auto mini = base.wstring() + L"-mini.png";
        MemoryBlock data;
        data.set_size(54 + w * h * 3);
        auto bytes = data.get_ptr();
        memset(bytes, 0, data.get_size());
        const auto field = [&](int pos, unsigned value) {
            for (int n = 0; n < 4; ++n) bytes[pos+n] = static_cast<t_uint8>(value >> (8*n));
        };
        bytes[0] = 'B'; bytes[1] = 'M'; field(2, static_cast<unsigned>(data.get_size()));
        field(10, 54); field(14, 40); field(18, w); field(22, h);
        bytes[26] = 1; bytes[28] = 24;
        field(38, 11811); field(42, 3780);
        for (size_t i = 56; i < data.get_size(); i += 3) bytes[i] = 255;
        for (int pass = 0; pass < 10; ++pass) {
            const auto start = discogger_timing::clock_type::now();
            auto images = MemoryBlockToTmpBitmap({filesystem_path_utf8(base), filesystem_path_utf8(mini)}, data);
            discogger_timing::preview.record(start);
            scoped_preview_images cleanup{images};
            Gdiplus::Bitmap rendered(mini.c_str());
            const auto visible = [&](int x, int y) {
                Gdiplus::Color pixel;
                if (rendered.GetPixel(x, y, &pixel) != Gdiplus::Ok) throw std::runtime_error("Mini pixel read");
                return pixel.GetAlpha() > 200 && pixel.GetRed() > 200;
            };
            if (!images.first.first || !images.second.first || rendered.GetWidth() != 48 ||
                rendered.GetHeight() != 48 || !visible(24,24) || visible(24,5) != (shape != 0) ||
                visible(24,42) != (shape != 0) || visible(5,24) != (shape != 1) ||
                visible(42,24) != (shape != 1)) throw std::runtime_error("Preview aspect or centering");
        }
    }

    // Only the disposable portable profile. Use the same deterministic paths
    // and lookup routine as the artwork presenter, including missing images.
    const pfc::string8 id("839981");
    if (!ol::create_offline_subpage_folder(id, art_src::alb, pfc_infinite,
            ol::GetFrom::ArtistReleases, "", true)) throw std::runtime_error("Thumbnail folder");
    const auto prefix = ol::get_thumbnail_cache_path_filenames(id, art_src::alb, LVSIL_NORMAL,
        true, pfc_infinite)[0];
    for (size_t i = 0; i < 128; ++i) {
        pfc::string8 path(prefix);
        path << i << THUMB_EXTENSION;
        std::ofstream file(std::filesystem::u8path(path.c_str()), std::ios::binary);
        if (!(file << "qa")) throw std::runtime_error("Thumbnail fixture");
    }
    for (size_t pass = 0; pass < 30; ++pass) {
        for (bool present : {true, false}) {
            const size_t index = pass + (present ? 0 : 128);
            const auto start = discogger_timing::clock_type::now();
            const auto result = ol::get_thumbnail_cache_path_filenames(id, art_src::alb,
                LVSIL_NORMAL, true, index);
            (present ? discogger_timing::hit : discogger_timing::miss).record(start);
            if (result.get_count() != (present ? 1u : 0u)) throw std::runtime_error("Thumbnail lookup");
        }
    }
}
#endif
imgpairs GenerateTmpBitmapsFromRealSize(pfc::string8 release_id, size_t pos,
	pfc::string8 source_full_path, std::pair<pfc::string8, pfc::string8>& temp_file_names) {

	std::filesystem::path os_src_full_path = std::filesystem::u8path(source_full_path.c_str());

	Bitmap bmRealSize(os_src_full_path.wstring().c_str());

	Gdiplus::Status status = bmRealSize.GetLastStatus();
	if (status != Gdiplus::Status::Ok) {
		pfc::string8 err = "Error opening real size bitmap";
		GdipErrorMsg(status, filesystem_path_utf8(os_src_full_path), err);
		log_msg(err);
		return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };
	}

	int inWidth = bmRealSize.GetWidth();
	int inHeight = bmRealSize.GetHeight();
	int newWidth = 150;
	int newHeight = 150;

	float ScalingFactor;
	if (inWidth >= inHeight)
		ScalingFactor = (float)newWidth / (float)bmRealSize.GetWidth();
	else
		ScalingFactor = (float)newHeight / (float)bmRealSize.GetHeight();

	Gdiplus::Bitmap imgSmall = Gdiplus::Bitmap((int)newWidth, (int)newHeight);

	Gdiplus::REAL oriResX = bmRealSize.GetHorizontalResolution();
	Gdiplus::REAL oriResY = bmRealSize.GetVerticalResolution();
	Gdiplus::REAL newResX = imgSmall.GetHorizontalResolution();
	Gdiplus::REAL newResY = imgSmall.GetVerticalResolution();


	float horizontalScalingFactor = ScalingFactor * (float)oriResX / (float)newResX;
	float verticalScalingFactor = ScalingFactor * (float)oriResY / (float)newResY;

	Gdiplus::Graphics g(&imgSmall);
	g.ScaleTransform(horizontalScalingFactor, verticalScalingFactor);

	if (g.DrawImage((Gdiplus::Image*) & bmRealSize, 0, 0) == Gdiplus::Ok) {
		//..
	}
	pfc::string8 temp_path, temp_file_name_small, temp_file_name_mini;

	uGetTempPath(temp_path);
	uGetTempFileName(temp_path, "fb2k", 0, temp_file_name_small);

	std::filesystem::path os_tmp = std::filesystem::u8path(temp_file_name_small.c_str());

	/*
	bmp: {557cf400-1a04-11d3-9a73-0000f81ef32e}
	jpg: {557cf401-1a04-11d3-9a73-0000f81ef32e}
	gif: {557cf402-1a04-11d3-9a73-0000f81ef32e}
	tif: {557cf405-1a04-11d3-9a73-0000f81ef32e}
	png: {557cf406-1a04-11d3-9a73-0000f81ef32e}
	*/

	CLSID pngClsid;
	HRESULT hres = CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}", &pngClsid);

	//save small
	hres = imgSmall.Save(os_tmp.wstring().c_str(), &pngClsid, NULL);

	if (!SUCCEEDED(hres)) {
		pfc::string8 err = "Error saving temp small png icon";
		GdipErrorMsg(hres, filesystem_path_utf8(os_tmp), err);
		log_msg(err);
		return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };
	}

	Bitmap bmSmall(os_tmp.wstring().c_str());

	status = bmSmall.GetLastStatus();
	if (status != Gdiplus::Status::Ok) {
		pfc::string8 err = "Error opening small size temp path";
		GdipErrorMsg(status, filesystem_path_utf8(os_tmp), err);
		log_msg(err);
		return imgpairs{ {nullptr, nullptr}, {nullptr, nullptr } };
	}

	HBITMAP hBmSmall = nullptr, hBmMini = nullptr;
	HICON hIconSmall = nullptr, hIconMini = nullptr;

	if (bmSmall.GetHBITMAP(Color(255, 255, 255)/*Color::Black*/, &hBmSmall) == Gdiplus::Ok) {
		// Only the icon is returned. Release the temporary GDI bitmap before any fallible work.
		DeleteObject(hBmSmall);
		hBmSmall = nullptr;

		Gdiplus::Graphics gmini(/*(Image*)*/&bmSmall);
		Gdiplus::Status gdi_res = gmini.DrawImage(/*(Gdiplus::Image*)*/ &bmSmall, 0, 0);
		PFC_ASSERT(gdi_res == Gdiplus::Ok);

		int inWidth = bmSmall.GetWidth();
		int inHeight = bmSmall.GetHeight();
		int newWidth = 48;
		int newHeight = 48;

		float ScalingFactor;
		if (inWidth >= inHeight)
			ScalingFactor = (float)newWidth / (float)bmSmall.GetWidth();
		else
			ScalingFactor = (float)newHeight / (float)bmSmall.GetHeight();

		/*
			horizontalScalingFactor & horizontalScalingFactor works well,
			except if the original image has a specific resolution,
			for example if it was created by the reading of an image file.
			In this case you have to apply the resolution of the
			original image to the scaling factors
		*/

		Gdiplus::Bitmap imgMini = Gdiplus::Bitmap((int)newWidth, (int)newHeight);

		Gdiplus::REAL oriResX = bmSmall.GetHorizontalResolution();
		Gdiplus::REAL oriResY = bmSmall.GetVerticalResolution();
		Gdiplus::REAL newResX = imgMini.GetHorizontalResolution();
		Gdiplus::REAL newResY = imgMini.GetVerticalResolution();


		float horizontalScalingFactor = ScalingFactor * (float)oriResX / (float)newResX;
		float verticalScalingFactor = ScalingFactor * (float)oriResY / (float)newResY;

		Gdiplus::Graphics g(&imgMini);
		g.ScaleTransform(horizontalScalingFactor, verticalScalingFactor);
		gdi_res = g.DrawImage(/*(Gdiplus::Image*)*/ &bmSmall, 0, 0);
		if (bmSmall.GetHICON(&hIconSmall) != Gdiplus::Ok) hIconSmall = nullptr;
		PFC_ASSERT(gdi_res == Gdiplus::Ok);

		uGetTempPath(temp_path);
		uGetTempFileName(temp_path, "fb2k", 0, temp_file_name_mini);

		std::filesystem::path tmp_file_min = std::filesystem::u8path(temp_file_name_mini.c_str());

		if (!std::filesystem::exists(tmp_file_min)) {

			return std::pair(std::pair(hIconSmall, nullptr), std::pair(nullptr, nullptr));
		}
		std::filesystem::path os_tmp_mini = std::filesystem::u8path(temp_file_name_mini.c_str());

		CLSID pngClsid;
		hres = CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}", &pngClsid);

		//save mini
		hres = imgMini.Save(os_tmp_mini.wstring().c_str(), &pngClsid, NULL);
		if (!SUCCEEDED(hres)) {
			pfc::string8 err = "Error saving minimal png icon";
			GdipErrorMsg(hres, filesystem_path_utf8(os_tmp_mini), err);
			log_msg(err);
			return imgpairs{ {hIconSmall, nullptr}, {nullptr, nullptr } };
		}

		Bitmap bmMini(os_tmp_mini.wstring().c_str());

		Gdiplus::Status status = bmMini.GetLastStatus();
		if (status != Gdiplus::Status::Ok) {
			pfc::string8 err = "Error opening minimal size temp path";
			GdipErrorMsg(status, filesystem_path_utf8(os_tmp_mini), err);
			log_msg(err);
			return imgpairs{ {hIconSmall, nullptr}, {nullptr, nullptr } };
		}

		hres = bmMini.GetHBITMAP(Color(255, 255, 255)/*Color::Black*/, &hBmMini);
		if (hres != Gdiplus::Ok) {
			pfc::string8 err = "GdiPlus error (GetHBITMAP 48x48 tmp artwork)";
			GdipErrorMsg(hres, filesystem_path_utf8(os_tmp_mini), err);
			log_msg(err);
			return imgpairs{ {hIconSmall, nullptr}, {nullptr, nullptr } };
		}
		else {
			if (bmMini.GetHICON(&hIconMini) != Gdiplus::Ok) hIconMini = nullptr;
			DeleteObject(hBmMini);
		}
	}
	else {
		log_msg("GdiPlus error (GetHBITMAP 150x150 tmp artwork)");
	}
	return std::pair(std::pair(hIconSmall, nullptr), std::pair(hIconMini, nullptr));
}

// Network artwork must decode before any target is opened. Do not rely on
// dimensions alone: GDI+ can accept a header and defer decoding the pixels.
bool discogger_decodable_artwork(const MemoryBlock& buffer) {
    const auto* data = buffer.get_ptr();
    const auto n = buffer.get_count();
    if (!data || n < 12 || n > 64u * 1024 * 1024) return false;
    if (data[0] == 0xff && data[1] == 0xd8 &&
        (data[n-2] != 0xff || data[n-1] != 0xd9)) return false;
    if (!std::memcmp(data, "\x89PNG\r\n\x1a\n", 8) &&
        std::memcmp(data+n-8, "IEND\xae\x42\x60\x82", 8)) return false;
    GdiplusScope runtime;
    struct input_stream {
        IStream* value;
        ~input_stream() { if (value) value->Release(); }
    } source{SHCreateMemStream(data, static_cast<UINT>(n))};
    if (!source.value) return false;
    Gdiplus::Bitmap picture(source.value);
    if (picture.GetLastStatus() != Gdiplus::Ok) return false;
    const auto width = picture.GetWidth(), height = picture.GetHeight();
    if (!width || !height || width > 16384 || height > 16384 ||
        width > (32u * 1024 * 1024) / height) return false;
    Gdiplus::Rect area(0,0,static_cast<INT>(width),static_cast<INT>(height));
    Gdiplus::BitmapData pixels{};
    if (picture.LockBits(&area,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&pixels) != Gdiplus::Ok)
        return false;
    const bool ok = pixels.Scan0 != nullptr;
    return picture.UnlockBits(&pixels) == Gdiplus::Ok && ok;
}

MemoryBlock MemoryBlockToPngIcon(const MemoryBlock& buffer) {
    if (!buffer.get_ptr() || !buffer.get_count() || buffer.get_count() > (std::numeric_limits<UINT>::max)()) return {};
    // Conversion can run without any preview/UI GDI+ scope. Own the runtime
    // until every bitmap, graphics object and COM stream has been destroyed.
    GdiplusScope graphics_runtime;
	IStream* pStream = SHCreateMemStream(buffer.get_ptr(), static_cast<UINT>(buffer.get_count()));

	if (!pStream) {
		log_msg("Bad memory stream allocation for PNG Icon");
		return {};
	}

    // Declare each stream owner before its dependent GDI+ objects. Early
    // conversion failures and allocation exceptions keep this destruction order.
    struct stream_owner {
        IStream* value;
        ~stream_owner() { value->Release(); }
    } input_owner{pStream};
	Gdiplus::Bitmap bmFetch(pStream);
    if (bmFetch.GetLastStatus() != Gdiplus::Ok) {
        return {};
    }

	int inWidth = bmFetch.GetWidth();
	int inHeight = bmFetch.GetHeight();
    if (inWidth <= 0 || inHeight <= 0) {
        return {};
    }
	int newWidth = 32;
	int newHeight = 32;
	float ScalingFactor;
	if (inWidth >= inHeight)
		ScalingFactor = (float)newWidth / (float)bmFetch.GetWidth();
	else
		ScalingFactor = (float)newHeight / (float)bmFetch.GetHeight();

	HRESULT hr = S_FALSE;
	IStream* poutStream = nullptr;
	hr = CreateStreamOnHGlobal(NULL, true, &poutStream);
	if (FAILED(hr) || !poutStream) {
		log_msg("Bad global stream allocation for PNG Icon");
		if (poutStream) poutStream->Release();
		return {};
	}

    stream_owner output_owner{poutStream};
	Gdiplus::Bitmap bmIcon = Gdiplus::Bitmap((int)newWidth, (int)newHeight, PixelFormat24bppRGB);
	Gdiplus::Graphics gmini(&bmIcon);
    if (bmIcon.GetLastStatus() != Gdiplus::Ok || gmini.GetLastStatus() != Gdiplus::Ok ||
        gmini.ScaleTransform(ScalingFactor, ScalingFactor) != Gdiplus::Ok) return {};
	Gdiplus::Status status = gmini.DrawImage(&bmFetch, 0, 0);
    if (status != Gdiplus::Ok) return {};

	CLSID ClsidPNG{};
	HRESULT hres = CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}", &ClsidPNG);
    if (FAILED(hres)) return {};

	LARGE_INTEGER   li;
	li.QuadPart = 0;

	status = bmIcon.Save(poutStream, &ClsidPNG, NULL);
	if (status != Gdiplus::Status::Ok) {
		pfc::string8 err = "Bad result saving to PNG Icon stream";
		GdipErrorMsg(hres, "memory", err);
		log_msg(err);


		return {};
	}

	hres = poutStream->Seek(li, STREAM_SEEK_SET, NULL);
	MemoryBlock newbuffer = {};
	STATSTG outstats = {};
	// Never expose an incomplete PNG: Read can return S_FALSE with a short count.
	if (FAILED(hres) || FAILED(poutStream->Stat(&outstats, STATFLAG_NONAME)) ||
		outstats.cbSize.HighPart != 0 || outstats.cbSize.LowPart == 0) {
		log_msg("Bad PNG Icon stream seek or size");
	}
	else {
		const ULONG length = outstats.cbSize.LowPart;
		std::vector<BYTE> out_stream_bytes(length);
		ULONG read = 0;
		hr = poutStream->Read(out_stream_bytes.data(), length, &read);
		if (hr == S_OK && read == length) {
			newbuffer.set_data_fromptr(out_stream_bytes.data(), length);
		}
		else {
			log_msg("Bad or incomplete result reading from PNG Icon stream");
		}
	}

	return newbuffer;

}

int static ReadSizeFromFile(pfc::string8 full_path) {

	std::filesystem::path p = std::filesystem::u8path(full_path.get_ptr());

	return std::filesystem::exists(p) ? std::filesystem::file_size(p) : -1;
}

std::pair<pfc::string8, pfc::string8> ReadDimSizeFromFile(pfc::string8 path, pfc::string8 file_name) {

	pfc::string8 full_path(path << "\\" << file_name);

	if (int filesize = ReadSizeFromFile(full_path); filesize != -1) {

		pfc::string8 dims, size;
		size = round_file_size_units(filesize);
		pfc::stringcvt::string_os_from_utf8 cvt(full_path);

		Bitmap local_bitmap(cvt.get_ptr(), false);

		UINT w = local_bitmap.GetWidth();
		UINT h = local_bitmap.GetHeight();

		dims << std::to_string(w).c_str() << "x" << std::to_string(h).c_str();

		return std::pair(dims, size);

	}
	else {
		return std::pair("", "");
	}
}
