#include "discogger_artist_selection_completion.h"
#include "stdafx.h"

#include "libPPUI\clipboard.h"

#include "discogs_interface.h"
#include "find_release_dialog.h"
#include "find_artist_list.h"
#include "discogger_artist_activation.h"
#include "discogger_artist_numeric.h"
#include "discogger_artist_projection.h"
#include <limits>
#include <unordered_map>
#include <unordered_set>

const size_t TRACER_IMG_NDX = 3;
const size_t LOADED_RELEASES_IMG_NDX = 6;
const size_t SHOWING_IMAGE_NDX = 1;

namespace {
// Delayed invalidation must not retain the artist-list object after the
// modeless Find Releases dialog is destroyed.
void queue_artist_redraw(HWND window) {
    fb2k::inMainThread([window] {
        if (::IsWindow(window) && ::GetDlgCtrlID(window) == IDC_ARTIST_LIST)
            ::InvalidateRect(window, nullptr, TRUE);
    });
}

// Two asynchronous provider phases can describe the SAME artist ID with
// disjoint release/master IDs. Build a search-only projection rather than
// mutating the first (possibly canonical cached) Artist or losing late IDs.
// Identical/repeated payload is a strict no-op: preserve the original pointer.
Artist_ptr union_search_artist_payload(const Artist_ptr& retained,
                                       const Artist_ptr& delta) {
    if (!retained || !delta ||
        !discogger_search::same_artist_preview_identity(
            retained->id.get_ptr(), delta->id.get_ptr()))
        return retained;

    std::unordered_set<std::string> known_releases, known_masters;
    for (const auto& release : retained->releases)
        if (release)
            discogger_search::insert_preview_release_identity(
                known_releases, release->id.get_ptr());
    for (const auto& master : retained->master_releases)
        if (master)
            discogger_search::insert_preview_release_identity(
                known_masters, master->id.get_ptr());

    bool adds_new = false;
    for (const auto& release : delta->releases)
        if (release && discogger_search::insert_preview_release_identity(
                known_releases, release->id.get_ptr()))
            adds_new = true;
    for (const auto& master : delta->master_releases)
        if (master && discogger_search::insert_preview_release_identity(
                known_masters, master->id.get_ptr()))
            adds_new = true;
    if (!adds_new) return retained;

    Artist_ptr merged = std::make_shared<Artist>(retained->id.get_ptr());
    merged->name = retained->name.get_length() ? retained->name : delta->name;
    merged->profile = retained->profile;
    merged->realname = retained->realname;
    merged->images = retained->images;
    merged->urls = retained->urls;
    merged->aliases = retained->aliases;
    merged->ingroups = retained->ingroups;
    merged->anvs = retained->anvs;
    merged->members = retained->members;
    merged->loaded_preview = true;
    // This union is a partial search projection, never a fully fetched
    // artist cache. Default_Action must show it without pretending a full
    // catalog has been loaded or silently committing any tags.
    merged->loaded_releases = false;
    merged->search_role_list_pos = retained->search_role_list_pos;

    std::unordered_set<std::string> emitted_releases, emitted_masters;
    auto add_release = [&](const Release_ptr& release) {
        if (release && discogger_search::insert_preview_release_identity(
                emitted_releases, release->id.get_ptr())) {
            merged->releases.append_single(release);
            merged->search_order_master.append_single(false);
        }
    };
    auto add_master = [&](const MasterRelease_ptr& master) {
        if (master && discogger_search::insert_preview_release_identity(
                emitted_masters, master->id.get_ptr())) {
            merged->master_releases.append_single(master);
            merged->search_order_master.append_single(true);
        }
    };
    for (const auto& artist : {retained, delta}) {
        size_t master_index = 0, release_index = 0;
        for (const bool is_master : artist->search_order_master) {
            if (is_master) {
                if (master_index < artist->master_releases.get_count())
                    add_master(artist->master_releases[master_index]);
                ++master_index;
            } else {
                if (release_index < artist->releases.get_count())
                    add_release(artist->releases[release_index]);
                ++release_index;
            }
        }
        // Missing order flags must not hide valid provider releases.
        while (master_index < artist->master_releases.get_count())
            add_master(artist->master_releases[master_index++]);
        while (release_index < artist->releases.get_count())
            add_release(artist->releases[release_index++]);
    }
    return merged;
}
} // namespace

CArtistList::CArtistList(IListControlOwnerDataSource* ilo, id_tracer* idtracer_p)
	: CListControlOwnerData(ilo), m_idtracer_p(idtracer_p) {
	//..
}

size_t CArtistList::get_next_role_pos() {

	if (m_last_role_pos > MAX_ARTISTS) m_last_role_pos = 0;
	return ++m_last_role_pos;
}

void CArtistList::on_get_artist_done(cupdRelSrc updsrc, const Artist_ptr artist) {

	if (CONF.awt_get_alt_mode()) {
		return;
	}

	if (updsrc == updRelSrc::Undef || updsrc == updRelSrc::UndefFast || updsrc == updRelSrc::ArtistSearchAT) {

		//from on init

		m_find_release_artist = artist;
		m_artist_exact_matches.force_reset();
		m_artist_other_matches.force_reset();

		if (updsrc == updRelSrc::ArtistSearchAT) {

			CFindReleaseDialog* dlg = static_cast<CFindReleaseDialog*>(m_host);
			rppair rpempty;
			dlg->print_root_stats(rpempty, false);

            // Resolve the live dialog on the main thread instead of
            // dereferencing a stale object captured before close/reopen.
            const HWND expected_dialog = dlg->m_hWnd;
            fb2k::inMainThread([expected_dialog, rpempty] {
                if (!g_discogs || !g_discogs->find_release_dialog ||
                    !::IsWindow(expected_dialog) ||
                    g_discogs->find_release_dialog->m_hWnd != expected_dialog)
                    return;
                g_discogs->find_release_dialog->print_root_stats(rpempty, false);
            });

		}

		set_artists(true, false, artist, m_artist_exact_matches, m_artist_other_matches);

		queue_artist_redraw(m_hWnd);

		return;
	}
	else if (updsrc == updRelSrc::ArtistProfile) {

		//update profile

		CFindReleaseDialog* dlg = static_cast<CFindReleaseDialog*>(m_host);

        bool accepted = false;
        {
            std::lock_guard<std::mutex> guard(dlg->m_loading_selection_rw_mutex);
            const auto profile_id = artist ? discogger_ui::artist_id_or_invalid(artist->id.get_ptr()) : pfc_infinite;
            accepted = profile_id != pfc_infinite && dlg->m_loading_selection_id == profile_id;
            if (accepted) dlg->m_loading_selection_id = pfc_infinite;
        }
        if (accepted) dlg->UpdateArtistProfile(artist);
		return;
	}
	else if (updsrc == updRelSrc::ArtistList) {
		Artist_ptr selected_artist = get_selected_artist();
		size_t selected_id = selected_artist ? discogger_ui::artist_id_or_invalid(selected_artist->id.get_ptr(), true) : pfc_infinite;
		const size_t completed_id = artist ? discogger_ui::artist_id_or_invalid(artist->id.get_ptr(), true) : pfc_infinite;
		if (completed_id != pfc_infinite) {

			CFindReleaseDialog* dlg = static_cast<CFindReleaseDialog*>(m_host);
            bool accepted = false;
            {
                std::lock_guard<std::mutex> guard(dlg->m_loading_selection_rw_mutex);
                accepted = discogger_ui::accept_artist_list_completion(
                    completed_id, selected_id, dlg->m_loading_selection_id, pfc_infinite);
                if (accepted) dlg->m_loading_selection_id = pfc_infinite;
            }
            if (accepted) {
                fill_artist_list(false /*not from dlg*/, true, updsrc);
                set_find_release_artist(artist);
            }
			queue_artist_redraw(m_hWnd);

		}
	}
}

void CArtistList::fill_artist_list(bool dlgexact, bool force_exact, updRelSrc updsrc) {

	if (updsrc == updRelSrc::ArtistSearch) {


		// ARTIST-SEARCH

		// search button callback with text

		// both search artist name and by id

		// set_artist(exact, artist, exactmatch, othermatch) already called


		m_idtracer_p->artist_reset();
	}

	else if (updsrc == updRelSrc::ArtistListCheckExact) {

		// EXACT CHECKBOX

		switch_exact_matches(dlgexact, false);
	}

	else if (updsrc == updRelSrc::Undef || updsrc == updRelSrc::UndefFast ) {

		//  ON INIT DIALOG

		if (!get_size() || updsrc == updRelSrc::ArtistSearchAT) {

			set_artists(true, false, m_find_release_artist, m_artist_exact_matches, m_artist_other_matches);
		}
	}
	else if (updsrc == updRelSrc::ArtistList || updsrc == updRelSrc::ArtistSearchAT || updsrc != updRelSrc::ArtistProfile ) {

		// ARTIST LIST AND .ANY NON-ARTIST PROFILE. ?

		// get artist callback:
		// on change list selection with profile unavailable 
		// on artist list doubled clicked on enter key

		size_t prev_role_pos = m_find_release_artist ? m_find_release_artist->search_role_list_pos : 0/*~0*/;
		// Owner-data ListView rows are zero-based. The previous code stored
		// w + 1 and could redraw the next row (or an out-of-range final row).
		size_t prev_list_pos = SIZE_MAX;
		for (size_t w = 0; w < m_find_release_artists.get_count(); w++) {
			if (m_find_release_artists[w] &&
                m_find_release_artists[w]->search_role_list_pos == prev_role_pos) {
				prev_list_pos = discogger_ui::previous_artist_redraw_row(
                    w, m_find_release_artists.get_count());
				break;
			}
		}

		t_size pos = ~0;
		if (updsrc == updRelSrc::ArtistSearchAT) {
			if (Get_Artists().get_count()) {
				pos = 0;
			}
		}
		else {
			pos = GetFirstSelected();
		}

		// * CHANGE CURRENT ARTIST

		if (pos != SIZE_MAX && Get_Artists().get_count() > pos && Get_Artists()[pos]) {
			m_find_release_artist = Get_Artists()[pos];
			m_idtracer_p->artist_check(m_find_release_artist->id, 0);
		}
		else {
			m_idtracer_p->artist_check(0, 0);
		}

		//..
		//refresh lv images

		if (discogger_ui::valid_artist_redraw_row(pos, Get_Artists().get_count())) {
			ListView_RedrawItems(this->m_hWnd, pos, pos);
		}

		if (prev_list_pos != pos &&
            discogger_ui::valid_artist_redraw_row(prev_list_pos, Get_Artists().get_count())) {

			//refresh prev item
			ListView_RedrawItems(this->m_hWnd, prev_list_pos, prev_list_pos);
		}
	}
}

void CArtistList::set_artists(bool bexact_matches, bool append, const Artist_ptr p_get_artist, const pfc::array_t<Artist_ptr>& p_artist_exact_matches,
	const pfc::array_t<Artist_ptr>& p_artist_other_matches) {

	//0 exact, 1 single, 3 exact+other

	if (p_get_artist) {
		switch_find_releases(1, append);
	}
	else {
		if (!append) {
			m_artist_exact_matches = p_artist_exact_matches;
			m_artist_other_matches = p_artist_other_matches;
		}
		else {
			m_artist_exact_matches.append(p_artist_exact_matches);
			m_artist_other_matches.append(p_artist_other_matches);
		}
		switch_exact_matches(bexact_matches, append);
	}
}

void CArtistList::switch_exact_matches(bool exact_matches, bool append) {

	if (exact_matches) {
		switch_find_releases(0, append);
	}
	else {
		switch_find_releases(3, append);
	}
}

void CArtistList::switch_find_releases(size_t op, bool append) {

    // A late worker update carries the cumulative exact/alternative buckets.
    // Preserve per-artist row identities across either visible projection,
    // including the exact-only checkbox, and allocate new roles only for
    // identities not previously shown.
    std::unordered_map<std::string, size_t> prior_roles;
    std::unordered_map<std::string, Artist_ptr> prior_previews;
    if (append && (op == 0 || op == 3)) {
        for (const auto& previous_artist : m_find_release_artists) {
            if (previous_artist) {
                const auto key = discogger_search::artist_preview_identity(
                    previous_artist->id.get_ptr());
                if (!key.empty()) {
                    prior_roles.emplace(key, previous_artist->search_role_list_pos);
                    prior_previews.emplace(key, previous_artist);
                }
            }
        }
    }

    switch (op) {
    case 0:
        m_find_release_artists = m_artist_exact_matches;
        break;
    case 1:
        if (m_find_release_artist)
            m_artist_exact_matches.add_item(m_find_release_artist);
        m_find_release_artists = m_artist_exact_matches;
        break;
    case 2:
        break;
    case 3:
        // Both source arrays are cumulative, whereas the current visible
        // list may include other artists. The old base/cadd arithmetic
        // discarded late exact matches and repeatedly duplicated others.
        m_find_release_artists = m_artist_exact_matches;
        m_find_release_artists.append(m_artist_other_matches);
        break;
    }

    if (op == 0 || op == 3) {
        // Different search phases may return the same Discogs artist ID,
        // or a failed asynchronous lookup may contribute a null pointer.
        // Keep exact matches first, preserve the first valid identity and
        // never expose null/duplicate owner-data rows to native callbacks.
        std::unordered_map<std::string, size_t> visible_positions;
        pfc::array_t<Artist_ptr> unique_artists;
        for (const auto& candidate : m_find_release_artists) {
            if (!candidate) continue;
            const auto key = discogger_search::artist_preview_identity(
                candidate->id.get_ptr());
            if (key.empty()) continue;
            const auto inserted = visible_positions.emplace(
                key, unique_artists.get_count());
            if (inserted.second) {
                unique_artists.append_single(candidate);
            } else {
                const size_t index = inserted.first->second;
                unique_artists[index] =
                    union_search_artist_payload(unique_artists[index], candidate);
            }
        }
        // Rebuilding cumulative buckets must not replace an unchanged
        // search-only projection on every duplicate callback. Use the
        // previous projection as the retained side of the same typed-ID
        // union, adding genuinely new children without mutating caches.
        if (append) {
            for (auto& projected : unique_artists) {
                const auto key = discogger_search::artist_preview_identity(
                    projected->id.get_ptr());
                const auto prior = prior_previews.find(key);
                if (prior != prior_previews.end())
                    projected = union_search_artist_payload(prior->second, projected);
            }
        }
        m_find_release_artists = unique_artists;
    }

    for (auto& current_artist : m_find_release_artists) {
        if (!current_artist) continue;
        if (!append) {
            current_artist->search_role_list_pos = get_next_role_pos();
        } else if (op == 0 || op == 3) {
            const auto previous = prior_roles.find(
                discogger_search::artist_preview_identity(current_artist->id.get_ptr()));
            current_artist->search_role_list_pos =
                previous != prior_roles.end() && previous->second
                    ? previous->second : get_next_role_pos();
        }
    }

	queue_artist_redraw(m_hWnd);

	auto citems = get_size();
	bool bskip_idded_release_dlg = CONF.skip_mng_flag & SkipMng::RELEASE_DLG_IDED;
	if (!bskip_idded_release_dlg
		|| (bskip_idded_release_dlg && !m_idtracer_p->has_release()) && !append == true && ((CONF.enable_autosearch && op == 3)
		|| (CONF.auto_rel_load_on_open && op == 1 && citems == 1)
		|| (CONF.auto_rel_load_on_open && op == 3)
		|| (op == 0 && citems == 1 && append == false)))
	{
		queue_artist_redraw(m_hWnd);

	}
}

void CArtistList::set_image_list() {

	m_hImageList.Create(IDB_BITMAP_TRACER, 16, ILC_COLOR4, RGB(255, 255, 255));
	ListView_SetImageList(m_hWnd, m_hImageList, LVSIL_SMALL);
}

bool CArtistList::OnDisplayCellImage(int item, int subitem, int& result) const {

	result = I_IMAGENONE;
	if (subitem != 0 || !m_idtracer_p ||
        !discogger_ui::valid_artist_list_row(item, m_find_release_artists.get_count()) ||
        !m_find_release_artists[item]) return false;

	int img_ndx = I_IMAGENONE;
	bool is_traced = false;
	const auto preview_id = discogger_ui::artist_id_or_invalid(m_find_release_artists[item]->id.get_ptr());

	if (discogger_ui::is_tracer_artist_id(preview_id) && m_idtracer_p->is_multi_artist()) {

		auto v = m_idtracer_p->get_vartist_ids();
		auto fit = std::find(v.begin(), v.end(), discogger_ui::artist_id_or_invalid(m_find_release_artists[item]->id.get_ptr()));
		is_traced = fit != v.end();
	}
	else if (discogger_ui::is_tracer_artist_id(preview_id)) {
		is_traced = preview_id == static_cast<size_t>(m_idtracer_p->get_artist_id());
	}

	if (is_traced) {
		img_ndx = TRACER_IMG_NDX;
	}
	else {

		CFindReleaseDialog* dlg = static_cast<CFindReleaseDialog*>(m_host);
		size_t artist_pos_showing = dlg->get_tree_artist_list_pos();
		size_t item_rol_pos = m_find_release_artists[item]->search_role_list_pos;
		if (item_rol_pos == artist_pos_showing) {
			img_ndx = SHOWING_IMAGE_NDX;
		}
	}
	result = img_ndx;
	return img_ndx != I_IMAGENONE;
}

bool CArtistList::OnDisplayCellString(int item, int subitem, pfc::string8& result) {

	result = "";
    if (subitem != 0 ||
        !discogger_ui::valid_artist_list_row(item, m_find_release_artists.get_count()) ||
        !m_find_release_artists[item]) return false;
	result = m_find_release_artists[item]->name;
	return true;
}

size_t CArtistList::get_artist_id(size_t pos) {

	if (get_size() > pos && m_find_release_artists[pos])
		return discogger_ui::artist_id_or_invalid(m_find_release_artists[pos]->id.get_ptr(), true);

	if (m_find_release_artist)
		return discogger_ui::artist_id_or_invalid(m_find_release_artist->id.get_ptr(), true);

	return pfc_infinite;
}

size_t CArtistList::get_size() {
	return m_find_release_artists.get_count() ?
		m_find_release_artists.get_count() : 0;
}

Artist_ptr CArtistList::get_artist_inlist(size_t list_index) {

	if (list_index != pfc::infinite_size && m_find_release_artists.get_count() > list_index) {
		return m_find_release_artists[list_index];
	}
	return nullptr;
}

Artist_ptr CArtistList::get_selected_artist() {

	const size_t pos = GetSingleSel();
	return get_artist_inlist(pos);
}

size_t CArtistList::get_artist_role_pos(size_t szartist_id) {
	if (szartist_id == pfc_infinite) return ~0;

	if (!get_size()) {
		return ~0;
	}

	if (m_find_release_artist) {

		if (discogger_ui::artist_role_identity_matches(discogger_ui::artist_id_or_invalid(m_find_release_artist->id.get_ptr(), true), szartist_id, pfc_infinite)) {
			return m_find_release_artist->search_role_list_pos;
		}
	}
	// A current preview may differ from the requested artist. Still search
	// visible rows rather than treating the current pointer as exclusive.
	if (m_find_release_artists.get_count()) {
		for (size_t walk = 0; walk < m_find_release_artists.get_count(); walk++) {

			if (m_find_release_artists[walk] &&
                discogger_ui::artist_role_identity_matches(discogger_ui::artist_id_or_invalid(m_find_release_artists[walk]->id.get_ptr(), true), szartist_id, pfc_infinite)) {

				return m_find_release_artists[walk]->search_role_list_pos;
			}
		}
	}
	return 0;
}

// on context menu

LRESULT CArtistList::OnContextMenu(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled) {

	CPoint p = GetContextMenuPoint(lParam);

	bHandled = FALSE; // tree handle needs event too. todo: rev own message loops

	HWND hwndCtrl = (HWND)wParam;
	CFindReleaseDialog* dlg = static_cast<CFindReleaseDialog*>(m_host);
	if (hwndCtrl != this->m_hWnd) return FALSE;

	CPoint screen_position;

	size_t list_index = GetSingleSel();

	if (lParam != -1) {

		screen_position = CPoint(LOWORD(lParam), HIWORD(lParam));
	}
	else {
		::GetCursorPos(&screen_position);
	}

	context_menu(list_index, screen_position);
	bHandled = TRUE;
	return FALSE;
}

//default action for artist list item

void CArtistList::Default_Action() {

	size_t pos = GetFirstSelected();

	if (pos == ~0 || pos >= m_find_release_artists.get_count()) return;

	Artist_ptr artist = m_find_release_artists[pos];
    if (!artist || !m_idtracer_p) return;
    const auto selected_id = discogger_ui::artist_id_or_invalid(artist->id.get_ptr(), true);
    if (selected_id == pfc_infinite) return;
    // Aggregate preview "0" is not a physical artist tracer identity.
    if (discogger_ui::is_tracer_artist_id(selected_id) &&
        selected_id != static_cast<size_t>(m_idtracer_p->get_artist_id()))
        set_artist_tracer_ovr(selected_id);

	// * CONVEY ARTIST-LIST

	CFindReleaseDialog* dlg = static_cast<CFindReleaseDialog*>(m_host);

	if (!artist->loaded_releases && (artist->search_order_master.get_count() || artist->releases.get_count())) {
		dlg->ShowArtistSearchResults(artist);
		return;
	}

	cupdRelSrc upd(updRelSrc::ArtistList);
	upd.extended = true;
	dlg->convey_artist_list_selection(upd);
}

// CListControlOwnerData overrides

bool CArtistList::RenderCellImageTest(size_t item, size_t subItem) const {
	if (item > static_cast<size_t>((std::numeric_limits<int>::max)())) return false;
	int dummy = I_IMAGENONE;
	OnDisplayCellImage(static_cast<int>(item), static_cast<int>(subItem), dummy);
	return dummy == TRACER_IMG_NDX;
}

void CArtistList::RenderCellImage(size_t item, size_t subItem, CDCHandle dc, const CRect& rc) const  {

	// A paint callback must not call GetIconInfo: that allocates GDI bitmaps
    // whose ownership previously leaked on every list repaint. Use the
    // system's small-icon metrics, avoiding temporary bitmap handles entirely.
    if (!g_hIcon_quian || item >= m_find_release_artists.get_count()) return;
    const int cx = ::GetSystemMetrics(SM_CXSMICON);
    const int cy = ::GetSystemMetrics(SM_CYSMICON);
    if (cx <= 0 || cy <= 0) return;
    dc.DrawIconEx(rc.TopLeft(), g_hIcon_quian, CSize(cx, cy));
}

// open artist profile panel

void CArtistList::ShowArtistProfile() {

	//serves dlg bind panel checkbox

	size_t pos = GetFirstSelected();

	open_artist_profile(pos);
}


void CArtistList::open_artist_profile(size_t list_index) {

	if (!g_discogs->find_release_artist_dialog) {
		g_discogs->find_release_artist_dialog = fb2k::newDialog<CFindReleaseArtistDialog>(core_api::get_main_window(), SW_SHOW);
	}

	if (list_index != pfc_infinite) {

		Artist_ptr artist = get_artist_inlist(list_index);

		if (artist) {

			g_discogs->find_release_dialog->UpdateArtistProfile(artist);
		}
	}

	::SetFocus(g_discogs->find_release_artist_dialog->m_hWnd);
}


void CArtistList::context_menu(size_t list_index, POINT screen_pos) {

	bool empty_sel = (list_index == ~0);

	CFindReleaseDialog* dlg = static_cast<CFindReleaseDialog*>(m_host);

	Artist_ptr artist;
	if (!empty_sel) artist = get_selected_artist();

	pfc::string8 sourcepage = "Web &artist page";
	pfc::string8 copyrow = "&Copy";

	try {

		enum { ID_CMD_LOAD_RELEASES = 1, ID_VIEW_PAGE, ID_CLP_COPY_ROW, ID_ARTIST_DEL_CACHE, ID_ARTIST_EXACT_MATCHES, ID_ARTIST_PROFILE };
		HMENU menu = CreatePopupMenu();

		if (!empty_sel) {

			bool bexact_matches = ::IsDlgButtonChecked(dlg->m_hWnd, IDC_CHK_ONLY_EXACT_MATCHES);

			uAppendMenu(menu, MF_STRING | (!artist ? MF_DISABLED | MF_GRAYED : 0), ID_CMD_LOAD_RELEASES, dlg->m_query_mode& SearchMode::AT ? "L&oad releases (partial)" : "&Load releases");
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			uAppendMenu(menu, MF_STRING | (!artist ? MF_DISABLED | MF_GRAYED : 0), ID_CLP_COPY_ROW, copyrow);
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			uAppendMenu(menu, MF_STRING | (bexact_matches? MF_CHECKED : MF_UNCHECKED), ID_ARTIST_EXACT_MATCHES, "&exact matches");
			uAppendMenu(menu, MF_STRING, ID_ARTIST_PROFILE, "&profile panel");
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			uAppendMenu(menu, MF_STRING | (!artist ? MF_DISABLED | MF_GRAYED : 0), ID_ARTIST_DEL_CACHE, "&Refresh artist releases (online)");
            uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			uAppendMenu(menu, MF_STRING | (!artist ? MF_DISABLED | MF_GRAYED : 0), ID_VIEW_PAGE, sourcepage);
		}

		int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, screen_pos.x, screen_pos.y, 0, dlg->m_hWnd, 0);
		DestroyMenu(menu);

		if (!cmd) return;

        // The selected row can change while TrackPopupMenu is open.
        // Fail closed rather than copy, open, or refresh the wrong artist.
        const Artist_ptr current_artist = get_selected_artist();
        if (!discogger_ui::valid_artist_context_target(
                list_index, GetSingleSel(),
                artist && current_artist && discogger_search::same_artist_preview_identity(
                    current_artist->id.get_ptr(), artist->id.get_ptr())))
            return;

		switch (cmd)
		{
		case ID_CMD_LOAD_RELEASES:
		{
			Default_Action();
			break;
		}
		case ID_VIEW_PAGE:
		{
            if (!artist || !discogger_ui::is_tracer_artist_id(
                    discogger_ui::artist_id_or_invalid(artist->id.get_ptr()))) break;
			pfc::string8 url;
			url << "https://www.discogs.com/artist/" << artist->id;
			display_url(url);
			break;
		}
		case ID_CLP_COPY_ROW:
		{
			auto isel = GetSingleSel();
			if (isel != ~0) {
				pfc::string8 out;
				GetSubItemText(isel, 0, out);
				ClipboardHelper::OpenScope scope;
				scope.Open(core_api::get_main_window());
				ClipboardHelper::SetString(out);
				scope.Close();
			}
			break;
		}
		case ID_ARTIST_DEL_CACHE:
		{
			if (!artist || !discogs_interface || !discogger_ui::is_tracer_artist_id(
                    discogger_ui::artist_id_or_invalid(artist->id.get_ptr()))) break;
            // Artist search rows can differ from the canonical cached object.
            // Keep original profile, cached thumbnails, and last good releases.
            auto cached_artist = discogs_interface->get_artist(artist->id);
            if (!cached_artist) break;
            cached_artist->release_refresh.request();
            cupdRelSrc refresh(updRelSrc::ArtistList);
            refresh.extended = true;
            dlg->convey_artist_list_selection(refresh);
			break;
		}
		case ID_ARTIST_EXACT_MATCHES: {

			bool prev = ::IsDlgButtonChecked(dlg->m_hWnd, IDC_CHK_ONLY_EXACT_MATCHES);
			uButton_SetCheck(dlg->m_hWnd, IDC_CHK_ONLY_EXACT_MATCHES, !prev);
			::SendMessage(dlg->m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_CHK_ONLY_EXACT_MATCHES, BN_CLICKED), 0);

			break;
		}
		case ID_ARTIST_PROFILE: {

			open_artist_profile(list_index);
			break;
		}
		}
	}
	catch (...) {}
}
