#include "stdafx.h"

#include "libPPUI\clipboard.h"

#include "discogs_interface.h"
#include "foo_discogs.h"
#include "multiformat.h"

#include "find_release_utils.h"
#include "find_release_dialog.h"
#include "find_release_tree.h"
#include "discogger_tree_snapshot.h"
#include "discogger_tree_text.h"
#include "discogger_version_publication.h"
#include "discogger_version_insert.h"
#include "discogger_win32_version_tree.h"
#include "discogger_release_id.h"
const size_t WINE_CHILDREN = 99999;

const size_t TRACER_IMG_NDX = 3;
const size_t CHILDREN_DONE_IMG_NDX = 6;
const size_t TRACER_CHILDREN_DONE_IMG_NDX = 7;

//
namespace fs = std::filesystem;

pfc::string8 CFindReleaseTree::run_hook_columns(row_col_data& row_data, int item_data,
        const MasterRelease_ptr& staged_master) {
    const mounted_param myparam(static_cast<LPARAM>(item_data));
    row_data.col_data_list.clear();
    row_data.id = -1;
    const auto unavailable = [&]() -> pfc::string8 {
        pfc::string8 label("[Release unavailable]");
        row_data.col_data_list.emplace_back(0, label);
        return label;
    };
    // Pin the artist and the exact objects for this one synchronous formatting
    // call. Do not retain borrowed pointers into a caller or mutable array.
    const Artist_ptr artist = m_find_release_artist;
    if (!artist) return unavailable();
    const auto kind = myparam.is_master() ? discogger_tree::row_kind::master :
        myparam.is_release() ? discogger_tree::row_kind::subrelease :
        myparam.is_nmrelease() ? discogger_tree::row_kind::standalone :
                                discogger_tree::row_kind::invalid;
    if (kind == discogger_tree::row_kind::invalid) return unavailable();
    const bool needs_master = kind == discogger_tree::row_kind::master ||
                              kind == discogger_tree::row_kind::subrelease;
    MasterRelease_ptr master;
    if (needs_master) {
        if (myparam.master_ndx >= artist->master_releases.get_count()) return unavailable();
        master = artist->master_releases[myparam.master_ndx];
        if (!master) return unavailable();
    }
    // Only complete, private versions of the exact selected master can be
    // formatted before publication. Master fields come from the live parent,
    // not the worker's potentially preview-only copy. Child fields come from
    // the staged child. No explicit graph, cache, shared hook or HWND writes.
    if (staged_master && (kind != discogger_tree::row_kind::subrelease ||
        !staged_master->loaded_releases || staged_master == master ||
        staged_master->id != master->id)) return unavailable();
    unsigned long id = 0;
    if (master && !discogger_search::parse_positive_discogs_id(master->id.get_ptr(), id))
        return unavailable();
    const MasterRelease_ptr children = staged_master ? staged_master : master;
    const size_t child_count = children ? children->sub_releases.get_count() : 0;
    if (!discogger_tree::valid_row_indices(kind, myparam.master_ndx,
            myparam.release_ndx, artist->master_releases.get_count(),
            child_count, artist->releases.get_count())) return unavailable();
    Release_ptr release;
    if (kind == discogger_tree::row_kind::subrelease)
        release = children->sub_releases[myparam.release_ndx];
    else if (kind == discogger_tree::row_kind::standalone)
        release = artist->releases[myparam.release_ndx];
    if (kind != discogger_tree::row_kind::master && !release) return unavailable();
    if (release && !discogger_search::parse_positive_discogs_id(release->id.get_ptr(), id))
        return unavailable();
    titleformat_hook_impl_multiformat hook(&artist);
    if (master) hook.set_master(&master);
    if (release) hook.set_release(&release);
    file_info_impl row_info;
    pfc::string8 search_formatted;
    try {
        if (kind == discogger_tree::row_kind::master)
            CONF.search_master_format_string->run_hook(m_location, &row_info, &hook, search_formatted, nullptr);
        else if (kind == discogger_tree::row_kind::subrelease)
            CONF.search_master_sub_format_string->run_hook(m_location, &row_info, &hook, search_formatted, nullptr);
        else
            CONF.search_release_format_string->run_hook(m_location, &row_info, &hook, search_formatted, nullptr);
    } catch (const exception_aborted&) {
        throw;
    } catch (const foo_discogs_exception&) {
        // Keep the validated ID and title if optional display metadata is absent.
        search_formatted = master && !release ? master->title : release->title;
        if (!search_formatted.get_length()) return unavailable();
    }
    row_data.col_data_list.emplace_back(0, search_formatted);
    row_data.id = static_cast<int>(id);
    return search_formatted;
}

void CFindReleaseTree::rebuild_treeview() {
	//todo: rev setredraw
	//fix crash - dbl click artists (1)
	bool bak_disp_info = m_dispinfo_enabled;
	if (!m_dlg->config().auto_load_releases_on_select_ready()) {
		m_dispinfo_enabled = false;
	}

	SendMessage(m_hwndTreeView, WM_SETREDRAW, 0, 0);
	m_hit = nullptr;
    m_pending_version_hits.clear();
		TreeView_DeleteAllItems(m_hwndTreeView);
	SendMessage(m_hwndTreeView, WM_SETREDRAW, 1, 0);

	std::shared_ptr<vec_t>& priv_vec = m_rt_cache.get_vec_ref();

	SendMessage(m_hwndTreeView, WM_SETREDRAW, 0, 0);

	for (auto& walk : *priv_vec)
	{
		TVINSERTSTRUCT tvis = { 0 };

		tvis.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN | TVIF_PARAM | TVIF_STATE;
		tvis.item.pszText = LPSTR_TEXTCALLBACK;
		tvis.item.iSelectedImage = I_IMAGECALLBACK;

		tvis.item.cChildren = I_CHILDRENCALLBACK;
		tvis.item.lParam = walk.first->first;
		tvis.hParent = TVI_ROOT;
		tvis.hInsertAfter = TVI_LAST;
		mounted_param myparam(walk.first->first);
		bool bbold = (walk.first->second.first.id == m_idtracer_p->master_id) && myparam.is_master();
		bbold |= (walk.first->second.first.id == m_idtracer_p->release_id) && myparam.is_nmrelease();

		int img_ndx;
		on_tree_display_cell_image(myparam.master_ndx, myparam.release_ndx, walk.first->second.first.id, walk.first, img_ndx);

		if (bbold) {
			tvis.item.iImage = TRACER_IMG_NDX;
			tvis.item.iSelectedImage = TRACER_IMG_NDX;
			tvis.item.state = TVIS_BOLD;
			tvis.item.stateMask = TVIS_BOLD;
		}
		else {
			tvis.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN | TVIF_PARAM | TVIF_STATE;
			tvis.item.iImage = -1;
			tvis.item.iSelectedImage = -1;
		}

		HTREEITEM newnode = TreeView_InsertItem(m_hwndTreeView, &tvis);
		walk.second = newnode;
	}

	SendMessage(m_hwndTreeView, WM_SETREDRAW, 1, 0);
	//fix crash - dbl click artists (2)
	if (!m_dlg->config().auto_load_releases_on_select_ready()) {
		m_dispinfo_enabled = bak_disp_info;
	}
}

void release_tree_cache::vec_PushBack(std::pair<cache_iterator_t, HTREEITEM> item) {
	m_vec_ptr->push_back(item);
}
bool release_tree_cache::get_cached_find_release_node(int lparam, pfc::string8& item, row_col_data& row_data) {
    // A missing/partially rebuilt cache row is a miss, not a valid release.
    return discogger_tree::copy_cached_display_row(
        m_cache_ptr ? &m_cache_ptr->cache : nullptr, lparam, item, row_data);
}

bool check_match(const pfc::string8& str, const pfc::string8& filter, const pfc::array_t<pfc::string>& filter_words_lowercase) {
	bool bres = true;
	if (filter.get_length()) {
		pfc::string item_lower = pfc::string(str.get_ptr()).toLower();
		for (size_t j = 0; j < filter_words_lowercase.get_count(); j++) {
			bres = item_lower.contains(filter_words_lowercase[j]);
			if (!bres) {
				break;
			}
		}
	}
	return bres;
}

//

// release_tree_cache :: update releases

//

void fake_hook_undefined_release(Release_ptr r, pfc::string8 &out) {

	out << r->title;
	out << ", " << pfc::format_array(r->search_major_formats);
	out << ", " << r->search_formats;
	out << ", " << r->search_labels;

	if (r->search_catno.get_length())
		out << ", " << r->search_catno;
	if (r->barcode.get_length())
		out << ", " << r->barcode;
	if (r->country.get_length())
		out << ", " << r->country;
	if (r->release_year.get_length())
		out << ", " << r->release_year;

}

void fake_hook_undefined_master(MasterRelease_ptr mr, pfc::string8& out) {

	out << mr->title;

	if (mr->release_year.get_length())
		out << ", " << mr->release_year;

}

std::pair<rppair_t, rppair_t> release_tree_cache::update_releases(const pfc::string8& filter, updRelSrc updsrc, bool init_expand, id_tracer* tracer_p, bool brolemain_filter) {

	std::pair<size_t, size_t> vec_lv_reserve_slow;
	std::pair<size_t, size_t> vec_lv_reserve_fast;
	std::pair<size_t, size_t> master_rel_stat_slow;
	std::pair<size_t, size_t> master_rel_stat_fast;


	bool delete_on_enter = true;

	bool rebuild_tree_cache = true;

	if (updsrc == updRelSrc::Filter || delete_on_enter) {
		tracer_p->release_reset();
	}

	pfc::array_t<pfc::string> lcf_words;
	bool filtered = filter.get_length() && tokenize_filter(filter, lcf_words);
	Artist_ptr find_release_artist = m_rt_manager->get_find_release_artist();

	if (delete_on_enter) {

		//CALC CACHE - FILTERED
		rppair_t r = init_filter(find_release_artist, filter, brolemain_filter, true, false, true,tracer_p);
		vec_lv_reserve_slow = r.first;
		master_rel_stat_slow = r.second;
		//CLEAR AND RESERVE NEW REF CACHE
		m_vec_ptr->clear();
		m_vec_ptr->reserve(vec_lv_reserve_slow.first + vec_lv_reserve_slow.second);

		if (updsrc != updRelSrc::Filter) {
			//DESTROY BULK CACHE
			if (m_cache_ptr != nullptr)
				m_cache_ptr->cache.clear();

			rebuild_tree_cache = true;
		}
		else {
			rebuild_tree_cache = false;
		}
	}

	//exit on empty source
	if (!find_release_artist) {
		return std::pair(rppair_t(), rppair_t());
	}

	t_size list_index = 0;
	t_size master_index = 0, release_index = 0;

	int item_data;
	std::pair<cache_iterator_t, bool> last_cache_emplaced;
	row_col_data row_data{};

	rppair_t  reserve;
	if (rebuild_tree_cache) {

		//CALC CACHE - NOT FILTERED
		reserve = init_filter(find_release_artist, "", brolemain_filter, true, true, true, tracer_p);
		vec_lv_reserve_fast = reserve.first;
		master_rel_stat_fast = reserve.second;
        // Cache iterators stay valid as child rows are inserted.
	}

	std::string str_role;

	try {

		Artist_ptr find_release_artist = m_rt_manager->get_find_release_artist();

		for (t_size walk = 0; walk < find_release_artist->search_order_master.get_size(); walk++) {

			bool is_master = find_release_artist->search_order_master[walk];
			pfc::string8 item; 

			if (is_master) {

				//master

				str_role = std::string(find_release_artist->master_releases[master_index]->search_role);
				mounted_param thisparam(master_index, ~0, true, false);
				item_data = thisparam.lparam();

				if (updsrc != updRelSrc::Filter)
				{

					if (search_query::is_undefined_artist(find_release_artist->id, true)) {
						mounted_param myparam((LPARAM)item_data);

						pfc::string8 search_formatted;
						fake_hook_undefined_master(find_release_artist->master_releases[master_index], search_formatted);

						pfc::string8 id = find_release_artist->master_releases[master_index]->id;

						row_data.col_data_list.clear();
						row_data.col_data_list.emplace_back(std::make_pair(0, search_formatted));
						row_data.id = atoi(id);

						item = search_formatted;
					}
					else {
						item = m_rt_manager->run_hook_columns(row_data, item_data);
					}
				}
				else
					get_cached_find_release_node(item_data, item, row_data);
			}
			else {

				//no master release

				str_role = std::string(find_release_artist->releases[release_index]->search_role);
				mounted_param thisparam(~0, release_index, false, true);
				item_data = thisparam.lparam();
				if (updsrc != updRelSrc::Filter)
				{

					if (search_query::is_undefined_artist(find_release_artist->id, false)) {


						mounted_param myparam((LPARAM)item_data);
						pfc::string8 search_formatted;

						fake_hook_undefined_release(find_release_artist->releases[release_index], search_formatted);

						pfc::string8 id = find_release_artist->releases[release_index]->id;

						row_data.col_data_list.clear();
						row_data.col_data_list.emplace_back(std::make_pair(0/*walk_cfg.icol*/, search_formatted));
						row_data.id = atoi(id);

						item = search_formatted;

					}
					else {

						item = m_rt_manager->run_hook_columns(row_data, item_data);
					}

				}
				else
					get_cached_find_release_node(item_data, item, row_data);
			}

			if (rebuild_tree_cache) {

				// *** BULK CACHE EMPLACE (master or no master release) ***

				last_cache_emplaced = m_cache_ptr->cache.emplace(
					item_data, std::pair<row_col_data, flagreg>	{row_data, { m_cache_ptr->_ver, 0 }});
			}

			bool inserted = false; bool expanded = false;

			//>> check
			bool matches = !filtered || check_match(item, filter, lcf_words);
			bool matches_role = !brolemain_filter || (str_role.find("Main") != str_role.npos);
			matches &= matches_role;
			//<< check

			int prev_expanded = 0;
			if (matches) {

				if (is_master)
					tracer_p->release_check(find_release_artist->master_releases[master_index]->id, list_index,
						is_master, list_index, master_index);
				else
					tracer_p->release_check(find_release_artist->releases[release_index]->id, list_index,
						mounted_param(~0, release_index, false, true), list_index, master_index);

				// MASTER OR NO MASTER RELEASES

				if (delete_on_enter) {
					mounted_param myparam((LPARAM)item_data);

					if (myparam.is_master()) {

						cache_iterator_t insert_cache_it = m_cache_ptr->cache.find(myparam.lparam());
						insert_cache_it->second.second.flag = 0;
						insert_cache_it->second.second.ver = m_cache_ptr->_ver;
						int ival = 1;
						m_cache_ptr->SetCacheFlag(insert_cache_it, NodeFlag::none, &ival);
						std::pair<cache_iterator_t, HTREEITEM> vec_row(insert_cache_it, nullptr);

						// *** VEC PUSH (MASTER) ***

						m_vec_ptr->push_back(std::pair<cache_iterator_t, HTREEITEM>(insert_cache_it, (HTREEITEM)nullptr));
					}
					else {

						if (myparam.is_release()) {

							//  no push here for releases (see below)

						}
						else {

							tracer_p->release_check(find_release_artist->releases[release_index]->id, list_index,
								myparam, ~0, ~0);

							cache_iterator_t insert_cache_it = m_cache_ptr->cache.find(myparam.lparam());
							insert_cache_it->second.second.flag = 0;
							insert_cache_it->second.second.ver = m_cache_ptr->_ver;
							int ival = 0;
							m_cache_ptr->SetCacheFlag(insert_cache_it, NodeFlag::added, &ival);
							flagreg& insfr = insert_cache_it->second.second;
							std::pair<cache_iterator_t, HTREEITEM> vecrow(insert_cache_it, (HTREEITEM)nullptr);

							// *** VEC PUSH (non master release) ***

							m_vec_ptr->push_back(std::pair<cache_iterator_t, HTREEITEM>(vecrow));
						}
					}
				}
				list_index++;
				inserted = true;
			}

			if (is_master) {

				// SUB-RELEASES LOOP

				const MasterRelease_ptr* master_release = &(find_release_artist->master_releases[master_index]);

				for (size_t j = 0; j < master_release->get()->sub_releases.get_size(); j++) {

					mounted_param thisparam = { master_index, j, true, true };

					item_data = thisparam.lparam();

					pfc::string8 sub_item;
					if (updsrc != updRelSrc::Filter)
					{

						if (search_query::is_undefined_artist(find_release_artist->id, true)) {

							mounted_param myparam((LPARAM)item_data);

							pfc::string8 search_formatted;

							fake_hook_undefined_release(find_release_artist->master_releases[master_index]->sub_releases[j], search_formatted);

							pfc::string8 id = find_release_artist->master_releases[master_index]->sub_releases[j]->id;

							row_data.col_data_list.clear();
							row_data.col_data_list.emplace_back(std::make_pair(0/*walk_cfg.icol*/, search_formatted));
							row_data.id = atoi(id);

							sub_item = search_formatted;

						}
						else {

							sub_item = m_rt_manager->run_hook_columns(row_data, item_data);
						}
					}
					else
						get_cached_find_release_node(item_data, sub_item, row_data);

					std::pair<cache_iterator_t, bool> last_cache_subitem_emplaced =
					{ m_cache_ptr->cache.end(), false };

					if (rebuild_tree_cache) {

						// *** BULK CACHE EMPLACE (sub-release) ***

						last_cache_subitem_emplaced =
							m_cache_ptr->cache.emplace(
								item_data, std::pair<row_col_data, flagreg> {row_data, { m_cache_ptr->_ver, 0 }}
						);
					}
					bool matches = !filtered || check_match(sub_item, filter, lcf_words);
					Release_ptr release = find_release_artist->master_releases[master_index]->sub_releases[j];
					str_role = std::string(release->search_role);
					bool release_roles_todo = !str_role.size();
					matches_role = release_roles_todo || !brolemain_filter || (str_role.find("Main") != str_role.npos);
					matches &= matches_role;

					if (matches) {

						int master_id = atoi(find_release_artist->master_releases[master_index]->id);

						vec_iterator_t parent;
						find_vec_by_master_id(*m_vec_ptr, master_id, parent);
						inserted = parent != m_vec_ptr->end();

						bool master_match_role = inserted;

						if (!inserted) {

							// ADD NOT INSERTED PARENT
							if (delete_on_enter) {

								std::string master_str_rol = find_release_artist->master_releases[master_index]->search_role.get_ptr();
								master_match_role = !brolemain_filter || (master_str_rol.find("Main") != master_str_rol.npos);
								if (master_match_role) {

									mounted_param not_matching_master_param(master_index, ~0, true, false);
									cache_iterator_t insert_cache_it = m_cache_ptr->cache.find(not_matching_master_param.lparam());
									insert_cache_it->second.second.flag = 0;
									insert_cache_it->second.second.ver = m_cache_ptr->_ver;
									int ival = 1;
									m_cache_ptr->SetCacheFlag(insert_cache_it, NodeFlag::none, &ival);

									// *** VEC PUSH (not matching master) ***

									std::pair<cache_iterator_t, HTREEITEM> vec_row(insert_cache_it, nullptr);
									m_vec_ptr->push_back(vec_row);

								}

							}
						}

						// SUBRELEASE

						if (master_match_role && init_expand && prev_expanded == 1) {

							tracer_p->release_check(master_release->get()->sub_releases[j]->id, j, (mounted_param((LPARAM)item_data)), ~0, master_index);

							// insert

							if (delete_on_enter) {
								mounted_param myparam((LPARAM)item_data);
								if (myparam.is_master()) {
									cache_iterator_t insit = last_cache_emplaced.first;
									flagreg& insfr = last_cache_emplaced.first->second.second;

									// *** VEC PUSH (release) ***

									m_vec_ptr->push_back(std::pair<cache_iterator_t, HTREEITEM>
										(last_cache_emplaced.first, nullptr));
								}
								else {
									if (myparam.is_release()) {
										;
									}
									else {
										cache_iterator_t insit = last_cache_emplaced.first;
										flagreg& insfr = last_cache_emplaced.first->second.second;
									}
								}
							}
							list_index++;
						}
					}
				}
			}

			if (is_master) {
				master_index++;
			}
			else {
				release_index++;
			}
		}
	}
	catch (foo_discogs_exception& e) {

		throw e;
	}

	int list_count = m_vec_ptr->size();

	rppair_t full_master_rel_stat = { master_rel_stat_slow, master_rel_stat_fast };
	rppair_t full_lv_reserve = rppair_t(vec_lv_reserve_slow, vec_lv_reserve_fast);

	return std::pair(full_lv_reserve, full_master_rel_stat);
}

//

// CFindReleaseTree :: update_releases

// from get_artist_done() and apply_filter()

std::pair<rppair_t, rppair_t> CFindReleaseTree::update_releases(const pfc::string8& filter, updRelSrc updsrc, bool init_expand, bool brolemain_filter) {

	std::pair<rppair_t, rppair_t> res;

	try {

		//

		// forward UPDATE RELEASES

		//

		res = m_rt_cache.update_releases(filter, updsrc, init_expand, m_idtracer_p, brolemain_filter);

	}
	catch (foo_discogs_exception& e) {

		foo_discogs_exception ex;
		ex << "Error formating release list item [" << e.what() << "]";
		throw ex;
	}

	rebuild_treeview();

	return res;
}

void CFindReleaseTree::init_tracker_i(Artist_ptr artist, pfc::string8 filter_master, pfc::string8 filter_release, bool /*expanded*/, bool fast) {
    if (!m_idtracer_p) return;
    auto& tracer = *m_idtracer_p;
    const bool requested = tracer.has_amr() || tracer.release_tag;
    const size_t none = pfc_infinite;
    tracer.master_i = tracer.master_pos = tracer.release_pos = none;
    tracer.release_i = mounted_param();
    if (!artist || !requested) return;

    const auto valid_id = [](size_t id) { return id > 0 && id <= static_cast<size_t>(INT_MAX); };
    const auto matches_id = [&](const pfc::string8& raw, size_t expected) {
        unsigned long parsed = 0;
        return valid_id(expected) && discogger_search::parse_positive_discogs_id(raw.get_ptr(), parsed) &&
            static_cast<size_t>(parsed) == expected;
    };
    const auto matches_title = [](const pfc::string8& title, const pfc::string8& filter) {
        return !filter.get_length() || !stricmp_utf8(title, filter);
    };
    // Validate the search order before deriving any positional identity.
    size_t master_count = 0, release_count = 0;
    for (size_t walk = 0; walk < artist->search_order_master.get_count(); ++walk) {
        if (artist->search_order_master[walk]) ++master_count;
        else ++release_count;
    }
    if (master_count != artist->master_releases.get_count() ||
        release_count != artist->releases.get_count()) return;

    const bool explicit_master = tracer.has_master();
    if (explicit_master && !valid_id(tracer.master_id)) return;
    size_t master_ndx = 0, release_ndx = 0, pos = 0;
    for (size_t walk = 0; walk < artist->search_order_master.get_count(); ++walk) {
        if (artist->search_order_master[walk]) {
            const size_t mi = master_ndx++;
            const auto& master = artist->master_releases[mi];
            const size_t parent_pos = pos++;
            if (!master) continue;
            const mounted_param parent(mi, none, true, false);
            unsigned long provider_master = 0;
            const bool master_ok = parent.is_master() &&
                discogger_search::parse_positive_discogs_id(master->id.get_ptr(), provider_master) &&
                (!explicit_master || static_cast<size_t>(provider_master) == tracer.master_id) &&
                matches_title(master->title, filter_master);
            if (master_ok && explicit_master && tracer.master_i == none) {
                tracer.master_i = mi;
                tracer.master_pos = parent_pos;
            }
            for (size_t j = 0; j < master->sub_releases.get_count(); ++j) {
                const size_t child_pos = pos++;
                const auto& child = master->sub_releases[j];
                const mounted_param coord(mi, j, true, true);
                if (!master_ok || !child || !coord.is_release() ||
                    tracer.release_i.valid_coordinates() ||
                    !matches_id(child->id, tracer.release_id) ||
                    !matches_title(child->title, filter_release)) continue;
                // A tagged master must never be replaced by a different parent.
                // With only a release tag, infer coordinates but not tag provenance.
                tracer.master_i = mi;
                tracer.master_pos = parent_pos;
                tracer.release_i = coord;
                tracer.release_pos = child_pos;
                if (fast) return;
            }
        } else {
            const size_t ri = release_ndx++;
            const size_t release_pos = pos++;
            const auto& release = artist->releases[ri];
            const mounted_param coord(none, ri, false, true);
            // A standalone row cannot corroborate an explicit master/release pair.
            if (explicit_master || !release || !coord.is_nmrelease() ||
                tracer.release_i.valid_coordinates() ||
                !matches_id(release->id, tracer.release_id) ||
                !matches_title(release->title, filter_release)) continue;
            tracer.release_i = coord;
            tracer.release_pos = release_pos;
            if (fast) return;
        }
    }
}

void CFindReleaseTree::init_titles(Artist_ptr artist, pfc::string8 & filter_hint) {

	if (!artist) {
		init_tracker_i(artist, "", "", false, true);
		m_init_master_title = "";
		m_init_release_title = "";
		return;
	}


	pfc::string8 frm_album;
	pfc::string8 frm_artist_from_album;
	pfc::string8 frm_title_from_album;

	service_ptr_t<titleformat_object> m_album_name_script;
	static_api_ptr_t<titleformat_compiler>()->compile_force(m_album_name_script, "[%album%]");
	metadb_handle_ptr item = m_items[0];
	item->format_title(nullptr, frm_album, m_album_name_script, nullptr);	//ALBUM

	pfc::string8 filter;
	bool bart_title = false;
	std::pair < pfc::string8, pfc::string8> at_pair;
	if (bart_title = title_seams_artist_title(artist->name, frm_album, at_pair)) {
		frm_artist_from_album = at_pair.first;
		frm_title_from_album = at_pair.second;
		filter = frm_title_from_album;
	}
	else {
		filter = frm_album;
	}

	if (m_idtracer_p->has_amr() && find_release_artist_releases_available()) {

		init_tracker_i(artist, "", "", false, true);
		//m_inits empty on first call
		init_tracker_i(artist, m_init_master_title, m_init_release_title, false, true);

		pfc::string8 mtitle;
		pfc::string8 rtitle;

		if (m_idtracer_p->master_i != ~0) {
			MasterRelease_ptr master_p = artist->master_releases[m_idtracer_p->master_i];
			mtitle = master_p->title;
			if (m_idtracer_p->release_i.lparam() != -1) {
				size_t rel_ndx = m_idtracer_p->release_i.release_ndx;
				rtitle = master_p->sub_releases[rel_ndx]->title;
			}
			else {
				rtitle = "";
			}
		}
		else {
			if (m_idtracer_p->release_i.lparam() != -1) {
				size_t rel_ndx = m_idtracer_p->release_i.release_ndx;
				Release_ptr release_p = artist->releases[rel_ndx];
				rtitle = release_p->title;
			}
		}

		if (mtitle.get_length()) {
			if (stricmp_utf8(filter, mtitle))
			{
				pfc::string8 buffer(filter);

				if (buffer.has_prefix(mtitle))
				{
					filter.set_string(mtitle);
				}
				else {

					//until disabled filter in edit box amended
					m_filter_disabled_title_mismatch = true;
					//todo: rev title mismatch disabled filter != empty filter
					filter = " ";

					log_msg("Please, amend release title mismatch... tree filter is now DISABLED.");
				}
			}
		}

		m_init_master_title = mtitle;
		m_init_release_title = rtitle;
	}

	filter_hint = filter;
}

void CFindReleaseTree::on_get_artist_done(cupdRelSrc cupdsrc, const Artist_ptr artist) {

	if (CONF.awt_get_alt_mode()) {
		return;
	}

	size_t artist_id = artist ? atoi(artist->id) : ~0;
	size_t frartist_id = m_find_release_artist ? atoi(m_find_release_artist->id) : ~0;

	bool b_same_id = artist_id == frartist_id;
	bool b_same_artist_instance = m_find_release_artist.get() == artist.get();

	FieldValPair fvp_curr_qdm;
	FieldValPair fvp_new_qdm;

	bool b_same_qdm = false;
	bool b_qdm_skip = false;
	bool b_no_qdm_skip = false;

	search_query::MapToText(m_current_qdm,fvp_curr_qdm, false);
	search_query::MapToText(m_dlg->m_qdm_search_query,fvp_new_qdm, false);

	b_same_qdm = !fvp_curr_qdm.first.compare(fvp_new_qdm.first);
	b_qdm_skip = m_current_qdm.size() && Get_Size() && m_find_release_artist.get() && m_find_release_artist.get()->releases.get_count() && b_same_qdm;
	b_qdm_skip &= b_same_id;

	b_no_qdm_skip = Get_Size() && m_find_release_artist.get() && m_find_release_artist.get()->loaded_releases && b_same_id;

	bool bskip = m_dlg->m_qdm_search_query.size() ? b_qdm_skip : b_no_qdm_skip;
    bskip |= b_same_artist_instance;
    const bool direct_catalog = cupdsrc == updRelSrc::Undef && !cupdsrc.oninit && artist;
    if (direct_catalog) bskip = false;
	// Search preview artist ID 0 is a synthetic bucket, not a stable artist.
	// A repeated or refreshed search must render its new release candidates.
	if (cupdsrc == updRelSrc::ArtistSearchAT && artist && artist_id == 0)
		bskip = b_same_artist_instance;

	if (bskip) {
		//Still same 194 ?
		bool check_same_various = true;
		if (artist.get() && atoi(m_find_release_artist->id) == 194) {
			check_same_various = b_same_artist_instance;
		}
		if (check_same_various) {
			return;
		}
	}

	if (cupdsrc == updRelSrc::ArtistProfile && !cupdsrc.extended) {

		if (artist.get()) {

			g_discogs->find_release_dialog->UpdateArtistProfile(artist);
		}
		return;
	}

	m_current_qdm = m_dlg->m_qdm_search_query;

	{
		try {
			discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);

            m_hit = nullptr;
            m_pending_version_hits.clear();
			m_rt_cache.vec_Clear();
			m_rt_cache.bulk_Clear();
			m_rt_cache.new_Version();

		}
		catch (...) {
			pfc::string8 kk;
			kk = kk;
			return;
		}
	}

	if (artist) {
		m_idtracer_p->set_artist_ovr_id(atoi(artist->id));
	}
	else {
		m_idtracer_p->set_artist_ovr_id(~0);
	}

	g_discogs->find_release_dialog->UpdateArtistProfile(artist);

	set_find_release_artist(artist);

	// INIT HOOK
	pfc::string8 hint;
    if (direct_catalog || cupdsrc == updRelSrc::ArtistSearchAT) {
        // Respect what the user typed or cleared while the request was in flight.
        m_results_filter = trim(uGetWindowText(m_edit_filter));
    }
    else {
        init_titles(artist, hint);
    }
    if (direct_catalog || cupdsrc == updRelSrc::ArtistSearchAT) {
        m_init_master_title = "";
        m_init_release_title = "";
    }
    else if (m_dlg->is_filter_autofill_enabled() && artist.get()) {

		m_results_filter.set_string(hint);

        if (!m_filter_disabled_title_mismatch && hint.get_length()) {

			CFindReleaseDialog* dlg = (CFindReleaseDialog*)m_dlg;

			if (dlg->is_filter_autofill_enabled()) {

				dlg->block_filter_box_events(true);

				uSetWindowText(m_edit_filter, hint/*filter*/);

				dlg->block_filter_box_events(false);
			}
		}

	}
	else {
		if (cupdsrc == updRelSrc::Undef || cupdsrc == updRelSrc::UndefFast) {
			m_results_filter.set_string(hint);
			uSetWindowText(m_edit_filter, hint/*filter*/);
		}
	}

	//filter string...
	if (m_idtracer_p->has_amr()) {

		init_tracker_i(artist, m_results_filter, m_results_filter, false, true);
	}

	bool rolemainAT = m_dlg->m_query_mode & SearchMode::AT || m_dlg->m_query_mode & SearchMode::VA;  //m_dlg->config().find_release_dlg_flags & FilterFlag::RoleMainAT;
	bool brolemain_filter = !rolemainAT &&  (m_dlg->config().find_release_filter_flag & FilterFlag::RoleMain);

	//

	// update releases

	//

	std::pair<rppair_t, rppair_t>  res = {};

	{
		try {
			discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);
			bool bak_disp_info = m_dispinfo_enabled;
			if (!m_dlg->config().auto_load_releases_on_select_ready()) {
				m_dispinfo_enabled = false;
			}

				if (m_results_filter.get_length() && cupdsrc == updRelSrc::ArtistProfile/* && init_expand*/) {

					res = update_releases(m_results_filter, cupdsrc, false, brolemain_filter);

					//moved from another artist with an active filter
					//TODO!
					abort_callback_dummy dummy_abort;
					fake_threaded_process_status fake_ps_status;
					apply_filter(m_results_filter, brolemain_filter, true, true, fake_ps_status, dummy_abort);
				}
				else {
					res = update_releases(m_results_filter, cupdsrc, true, brolemain_filter);
				}

				if (!m_dlg->config().auto_load_releases_on_select_ready()) {
					m_dispinfo_enabled = bak_disp_info;
				}

		}
        catch (...) {
            m_dispinfo_enabled = true;
            m_dlg->SetSearchModeText("Unable to display this catalog. Search by title or enter a release ID.", false);
            throw;
        }
    }

    std::pair<pfc::string8, pfc::string8> pair_name_id = std::pair("", "");
	if (artist) {
		pair_name_id = std::pair(artist->name, artist->id);
        if (artist->missing_release_rows) {
            pfc::string8 warning;
            warning << "Partial catalog: Discogs returned " << artist->missing_release_rows
                    << " fewer entries than listed. Search by title or enter a release ID if needed.";
            m_dlg->SetSearchModeText(warning, false);
        }
        if (!artist->loaded_releases) {
            bool bpartial = cupdsrc == updRelSrc::ArtistSearchAT || (artist->master_releases.get_count() || artist->releases.get_count());
			pair_name_id.first << (bpartial ? " (partial)" : "");
		}
	}

	auto ut = [res, pair_name_id] {
		try {
			g_discogs->find_release_dialog->InvalidateSearchDisplay(true);

			rppair rp = rppair(std::pair(std::to_string(res.second.first.first).c_str(), std::to_string(res.second.first.second).c_str()),
				pair_name_id);
			g_discogs->find_release_dialog->print_root_stats(rp);
		}
		catch (...) {}
	};

	fb2k::inMainThread(ut);

}

const foo_conf* release_tree_cache::get_conf() { return &m_rt_manager->m_dlg->config(); }

rppair_t release_tree_cache::init_filter(const Artist_ptr artist, pfc::string8 filter, bool brolemain_filter, bool expanded, bool fast, bool no_alloc, id_tracer* tracer_p,
	std::vector<std::pair<size_t, size_t>>* staged_filter) {

	int pos = -1;
	int master_ndx = 0;
	int release_ndx = 0;
	bool master_done = false;
	bool release_done = false;
	std::pair<t_size, t_size> reserve = std::pair(0, 0);

	if (!artist) {
		return rppair_t(reserve, { master_ndx, release_ndx });
	}


	bool bversions_filter = get_conf()->find_release_filter_flag & FilterFlag::Versions;

	if (no_alloc) {
		fast = false; expanded = true;
	}

	auto& filter_rows = staged_filter ? *staged_filter : m_vec_filter;
	filter_rows.clear();

	pfc::array_t<pfc::string> lcf_words;
	bool filtered = filter.get_length() && tokenize_filter(filter, lcf_words);


	for (size_t walk = 0; walk < artist->search_order_master.get_size(); walk++) {

		bool matches_master = false;
		bool matches_release = false;

		if (master_done && release_done && fast)
			break;

		bool bmaster = artist->search_order_master[walk];

		if (bmaster) {

			// ---- MASTERS ----

			MasterRelease_ptr mr_p = artist->master_releases[master_ndx];
			//>check
			matches_master = true;
			if (filtered) {

				row_col_data row_data{};

				pfc::string8 item;

				if (search_query::is_undefined_artist(artist->id, true)) {

					pfc::string8 search_formatted;

					fake_hook_undefined_master(mr_p, search_formatted);

					pfc::string8 id = mr_p->id;
					row_data.col_data_list.emplace_back(std::make_pair(0, search_formatted));
					row_data.id = atoi(id);

					item = search_formatted;
				}
				else {
					const mounted_param row(master_ndx, ~size_t(0), true, false);
					item = m_rt_manager->run_hook_columns(row_data,
						row.valid_coordinates() ? static_cast<int>(row.lparam()) : -1);
				}

				matches_master = check_match(item, filter, lcf_words);
			}

			if (brolemain_filter) {
				std::string str_role = std::string(mr_p->search_role);
				matches_master &= (str_role.find("Main") != str_role.npos);
			}
			//<check

			if (matches_master) {
				pos++;

				if (atoi(artist->master_releases[master_ndx]->id) == tracer_p->master_id) {
					tracer_p->master_pos = pos;
				}

				// ** EMPLACE MASTER FILTER

				if (!no_alloc)
					filter_rows.emplace_back(std::pair<int, int>(master_ndx, pfc_infinite));

				reserve.first++;

				master_done = true;
			}

			for (size_t j = 0; j < artist->master_releases[master_ndx]->sub_releases.size(); j++) {

				// ---- SUB-RELEASES ----

				Release_ptr r_p = artist->master_releases[master_ndx]->sub_releases[j];

				matches_release = true;
				//>check sub-release
				if (bversions_filter && filtered) {

					pfc::string8 sub_item;
					row_col_data row_data{};
					if (search_query::is_undefined_artist(artist->id, true)) {
						pfc::string8 search_formatted;
						fake_hook_undefined_release(artist->master_releases[master_ndx]->sub_releases[j], search_formatted);

						pfc::string8 id = artist->master_releases[master_ndx]->sub_releases[j]->id;
						row_data.col_data_list.emplace_back(std::make_pair(0, search_formatted));
						row_data.id = atoi(id);

						sub_item = search_formatted;
					}
					else {
						const mounted_param row(master_ndx, j, true, true);
						sub_item = m_rt_manager->run_hook_columns(row_data,
							row.valid_coordinates() ? static_cast<int>(row.lparam()) : -1);
					}

					matches_release = check_match(sub_item, filter, lcf_words);
				}
				//<end check

				if (matches_release) {

					pos++;

					if (atoi(artist->master_releases[master_ndx]->sub_releases[j]->id) == tracer_p->release_id) {
						tracer_p->release_pos = pos + j;
					}

					// ** EMPLACE SUB-RELEASE FILTER

					if (!no_alloc)
						filter_rows.emplace_back(std::pair<size_t, size_t>(master_ndx, j));

					reserve.second++;

					release_done = true;
				}
			}
		}
		else {

			// ---- NON-MASTER RELEASES

			Release_ptr non_master = artist->releases[release_ndx];

			//>check non-master release
			matches_release = true;
			if (filtered) {

				row_col_data row_data{};
				pfc::string8 item;

				if (search_query::is_undefined_artist(artist->id, false)) {
					pfc::string8 search_formatted;

					fake_hook_undefined_release(artist->releases[release_ndx], search_formatted);

					pfc::string8 id = artist->releases[release_ndx]->id;
					row_data.col_data_list.emplace_back(std::make_pair(0, search_formatted));
					row_data.id = atoi(id);

					item = search_formatted;
				}
				else {

					const mounted_param row(~size_t(0), release_ndx, false, true);
					item = m_rt_manager->run_hook_columns(row_data,
						row.valid_coordinates() ? static_cast<int>(row.lparam()) : -1);
				}

				matches_release = check_match(item, filter, lcf_words);
			}

			if (brolemain_filter) {
				std::string str_role = std::string(non_master->search_role);
				pfc::array_t<pfc::string8> search_roles = non_master->search_roles;
				for (auto it : search_roles) {
					if (it.equals("Main"))
						break;
				}

				matches_release &= (str_role.find("Main") != str_role.npos);
			}
			//<end check

			if (matches_release) {

				pos++;

				if (tracer_p->need_release()) {
					tracer_p->release_check(non_master->id, pos, mounted_param(pfc_infinite, release_ndx, false, true), pfc_infinite, pfc_infinite);
				}
				// ** EMPLACE NON-MASTER RELEASE FILTER

				if (!no_alloc)
					filter_rows.emplace_back(std::pair<int, int>(pfc_infinite, release_ndx));

				reserve.second++;
				release_done = true; master_done = true;
			}
		}

		if (bmaster)
			master_ndx++;
		else
			release_ndx++;
	}
	return rppair_t(reserve, { master_ndx, release_ndx });
}

pfc::string8 CFindReleaseTree::get_param_id(mounted_param myparam) {

    pfc::string8 id;
    if (!m_find_release_artist) return id;

    const auto kind = myparam.is_master() ? discogger_tree::row_kind::master :
        myparam.is_release() ? discogger_tree::row_kind::subrelease :
        myparam.is_nmrelease() ? discogger_tree::row_kind::standalone :
                                discogger_tree::row_kind::invalid;
    if (kind == discogger_tree::row_kind::invalid) return id;

    MasterRelease_ptr master;
    if (kind == discogger_tree::row_kind::master ||
        kind == discogger_tree::row_kind::subrelease) {
        if (myparam.master_ndx >= m_find_release_artist->master_releases.get_count())
            return id;
        master = m_find_release_artist->master_releases[myparam.master_ndx];
        if (!master) return id;
    }
    const size_t child_count = master ? master->sub_releases.get_count() : 0;
    if (!discogger_tree::valid_row_indices(kind, myparam.master_ndx,
            myparam.release_ndx, m_find_release_artist->master_releases.get_count(),
            child_count, m_find_release_artist->releases.get_count()))
        return id;

    if (kind == discogger_tree::row_kind::master)
        return master->main_release_id;
    if (kind == discogger_tree::row_kind::subrelease) {
        const auto& child = master->sub_releases[myparam.release_ndx];
        return child ? child->id : id;
    }
    const auto& release = m_find_release_artist->releases[myparam.release_ndx];
    return release ? release->id : id;
}

int release_tree_cache::get_src_param(updRelSrc updsrc, id_tracer* tracer_p) {

	int src_lparam = -1;

	if (m_vec_ptr->size()) {

		mounted_param myparam;
		if (tracer_p->has_amr()) {
			myparam = tracer_p->release_i.lparam();

			vec_iterator_t vec_lv_it;
			find_vec_by_lparam(*m_vec_ptr, src_lparam, vec_lv_it);

			if (vec_lv_it != m_vec_ptr->end()) {
				src_lparam = myparam.lparam();
				return src_lparam;
			}
			else {

				//release not loaded, try to select master and expand

				mounted_param not_found;
				myparam = mounted_param(tracer_p->master_i, ~0, tracer_p->master_tag, false);
				src_lparam = myparam.lparam();
				vec_iterator_t vec_lv_it;
				find_vec_by_lparam(*m_vec_ptr, src_lparam, vec_lv_it);

				if (vec_lv_it != m_vec_ptr->end()) {

					src_lparam = myparam.lparam();

					int ival = 1;
					if (updsrc == updRelSrc::Undef) {

						m_cache_ptr->SetCacheFlag(vec_lv_it->first, NodeFlag::expanded, &ival);

						m_rt_manager->SetHit(src_lparam);
					}

					return src_lparam;
				}
				else {
					//release not loaded, trying to select master to expand
					src_lparam = tracer_p->release_i.lparam();
					vec_iterator_t vec_lv_it;
					find_vec_by_lparam(*m_vec_ptr, src_lparam, vec_lv_it);

					if (vec_lv_it != m_vec_ptr->end()) {
						src_lparam = myparam.lparam();
						int ival = 1;
						m_cache_ptr->SetCacheFlag(vec_lv_it->first, NodeFlag::expanded, &ival);
						return src_lparam;
					}
				}
			}
		}
		else {
			vec_iterator_t vec_lv_it;
			find_vec_by_master_id(*m_vec_ptr, tracer_p->master_id, vec_lv_it);

			if (vec_lv_it != m_vec_ptr->end()) {
				src_lparam = vec_lv_it->first->first;

				return src_lparam;
			}
		}
	}
	return src_lparam;
}

bool CFindReleaseTree::on_tree_display_cell_image(size_t item, size_t subitem, size_t id, cache_iterator_t cache_it, int& result) {

	bool children_done = false;
	m_rt_cache.get_bulk()->GetCacheFlag(cache_it, NodeFlag::added, &children_done);

	bool tree_children_done = false;
	bool tree_children_done_ver = m_rt_cache.get_bulk()->GetCacheFlag(cache_it, NodeFlag::tree_created, &tree_children_done);

	bool is_traced;
	if (item != pfc_infinite) {
		if (subitem != pfc_infinite)
			is_traced = (id == m_idtracer_p->release_id);
		else
			is_traced = (id == m_idtracer_p->master_id);
	}
	else {
		is_traced = (id == m_idtracer_p->release_id);
	}
	result = is_traced ? TRACER_IMG_NDX + (tree_children_done ? 1: 0) : tree_children_done ? CHILDREN_DONE_IMG_NDX : I_IMAGENONE/*-1*/;
	return true;
}

void CFindReleaseTree::set_image_list() {
	bool bdark = fb2k::isDarkMode() || check_os_wine_dark_no_theme();
	m_hImageList.Create(bdark ? IDB_BITMAP_TRACER_EXT_DRK : IDB_BITMAP_TRACER_EXT, 16, ILC_COLOR4, bdark ? RGB(0, 0, 0) : RGB(255, 255, 255));
	SendMessage(m_hwndTreeView, TVM_SETIMAGELIST, 0, (LPARAM)(HIMAGELIST)m_hImageList);
}

void CFindReleaseTree::Inititalize(HWND treeview, HWND filter_edit, HWND url_edit,
	metadb_handle_list items, pfc::string8 filter_hint) {

	m_idtracer_p->enabled = true;
	m_edit_filter = filter_edit;
	m_edit_release = url_edit;
	m_hwndTreeView = treeview;

	m_items = items;
	m_results_filter.set_string(filter_hint);

	set_image_list();

	CWindow(m_hwndTreeView).ModifyStyle(0, TVS_INFOTIP, TVS_INFOTIP);
}

int CFindReleaseTree::get_param_id_master(mounted_param myparam) {
    if (!myparam.is_master() || !m_find_release_artist ||
        myparam.master_ndx >= m_find_release_artist->master_releases.get_count())
        return pfc_infinite;
    const auto& master = m_find_release_artist->master_releases[myparam.master_ndx];
    unsigned long id = 0;
    return master && discogger_search::parse_positive_discogs_id(master->id.get_ptr(), id) ?
        static_cast<int>(id) : -1;
}

// ON RELEASE SELECTED

void CFindReleaseTree::on_release_selected(int src_lparam) {
    if (m_version_native_edit) return;

	const std::shared_ptr<vec_t> vec_items = m_rt_cache.get_vec();
    if (!vec_items || !m_rt_cache.get_bulk()) return;

	vec_iterator_t vecpos;
	find_vec_by_lparam(*vec_items, src_lparam, vecpos);

	if (vecpos == vec_items->end()) {
		//..
		return;
		//..
	}

	int selection_index = std::distance(vec_items->begin(), vecpos);
	mounted_param myparam(vec_items->at(selection_index).first->first);

    if (myparam.is_master()) {
        // Selection notifications can arrive after the tree was rebuilt.
        // Never expand an evicted master from a stale cached row.
        if (!m_find_release_artist ||
            myparam.master_ndx >= m_find_release_artist->master_releases.get_count() ||
            !m_find_release_artist->master_releases[myparam.master_ndx])
            return;
        MasterRelease_ptr master_release = m_find_release_artist->master_releases[myparam.master_ndx];

		pfc::string8 input_edit_release;
		if (m_idtracer_p->has_amr() && (get_param_id_master(myparam) == m_idtracer_p->master_id))
			input_edit_release << m_idtracer_p->release_id;
		else
			input_edit_release << get_param_id(myparam);

		if (m_rt_cache.get_bulk()->GetCacheFlag(src_lparam, NodeFlag::expanded)) {

            if (master_release->loaded_releases || master_release->sub_releases.get_size()) {

				abort_callback_dummy dummy;
				fake_threaded_process_status fstatus;

				on_expand_master_release_done(master_release, selection_index, fstatus, dummy);
			}
			else {
                // Incomplete network-backed rows are admitted only by the
                // exact native expansion notification, never by restoration.
                return;
			}
		}
		else
		{
			//closing master branch
			uSetWindowText(m_edit_release, input_edit_release);
		}
	}
	else {
		uSetWindowText(m_edit_release, get_param_id(myparam).get_ptr());
	}
}

LRESULT CFindReleaseTree::apply_filter(pfc::string8 filter, bool brolemain, bool force_redraw, bool force_rebuild, threaded_process_status& p_status, abort_callback& p_abort) {

	try {


		std::pair<rppair_t, rppair_t> resource_stat;

		size_t cc_filtered_root = 0;
		size_t cc_filtered_expanded = 0;
		size_t cc_non_master = 0;
		size_t cc_filtered_masters = 0;

		filter = trim(filter);

		//pre-condition: artist and filter changed

		bool bfilter_changed = stricmp_utf8(m_results_filter, filter);
		bool has_ra = m_find_release_artist.get();
		bool has_rar_av = find_release_artist_releases_available();
		if (!m_find_release_artist.get() || !find_release_artist_releases_available() || (!bfilter_changed && !m_filter_disabled_title_mismatch && !force_redraw)) {

			m_results_filter.set_string(filter);

			//nothing more to do

			return FALSE;
		}

		if (p_abort.is_aborting()) return FALSE;

		if (!force_rebuild && filter.get_length() == 0) {

			m_filter_disabled_title_mismatch = false;
			m_rt_cache.new_Version();
			m_rt_cache.vec_Clear();
			m_idtracer_p->release_reset();

			resource_stat = update_releases(filter, updRelSrc::Filter, true, brolemain);
			cc_filtered_root = resource_stat.first.first.first;
			cc_filtered_expanded = resource_stat.first.first.second;
		}
		else {
			// Plan on the existing cache before changing visible rows, flags or
			// the live tracer. Cancellation and missing rows leave them intact.
			id_tracer staged_tracer = *m_idtracer_p;
			staged_tracer.release_reset();
			std::vector<std::pair<size_t, size_t>> staged_filter;
			m_rt_cache.init_filter(m_find_release_artist, filter, brolemain,
				false, false, false, &staged_tracer, &staged_filter);
			staged_tracer.release_reset();

			pfc::array_t<pfc::string> lcf_words;
			const bool filtered = tokenize_filter(filter, lcf_words);
			auto cache_ptr = m_rt_cache.get_bulk();
			discogger_tree::filter_row_plan plan;
			std::vector<int> synthesized_parents;
			for (const auto& entry : staged_filter) {
				if (p_abort.is_aborting()) return FALSE;
				const mounted_param row(entry.first, entry.second,
					entry.first != pfc_infinite, entry.second != pfc_infinite);
				if (!row.valid_coordinates()) return FALSE;
				if (row.is_release()) {
					const mounted_param parent(row.master_ndx, pfc_infinite, true, false);
					const int parent_key = static_cast<int>(parent.lparam());
					if (!plan.contains(parent_key)) {
						const bool versions = m_dlg->config().find_release_filter_flag & FilterFlag::Versions;
						if (!versions && filtered) {
							if (row.master_ndx >= m_find_release_artist->master_releases.get_count()) return FALSE;
							const auto master = m_find_release_artist->master_releases[row.master_ndx];
							if (!master) return FALSE;
							const std::string role(master->search_role);
							if ((brolemain && role.find("Main") == role.npos) ||
								!check_match(master->title, filter, lcf_words))
								continue; // rejected child; no unrelated cache flag write
						}
						if (!plan.append(cache_ptr->cache, parent_key)) return FALSE;
						synthesized_parents.push_back(parent_key);
					}
				}
				if (!plan.append(cache_ptr->cache, static_cast<int>(row.lparam())))
					return FALSE;
			}

			vec_t candidate;
			candidate.reserve(plan.keys().size());
			for (int key : plan.keys()) {
				const auto found = cache_ptr->cache.find(key);
				if (found == cache_ptr->cache.end()) return FALSE;
				candidate.emplace_back(found, nullptr);
			}
			if (p_abort.is_aborting()) return FALSE;

			// Commit starts here. Do not interrupt a destructive HWND rebuild
			// on cancellation; the next filter request can supersede it.
			SendMessage(m_hwndTreeView, WM_SETREDRAW, 0, 0);
			m_hit = nullptr;
            m_pending_version_hits.clear();
			TreeView_DeleteAllItems(m_hwndTreeView);
			SendMessage(m_hwndTreeView, WM_SETREDRAW, 1, 0);

			m_filter_disabled_title_mismatch = false;
			m_rt_cache.new_Version();
			m_rt_cache.new_Version();
			*m_idtracer_p = std::move(staged_tracer);
			m_rt_cache.m_vec_filter.swap(staged_filter);
			m_rt_cache.get_vec()->swap(candidate);
			for (int key : synthesized_parents)
				cache_ptr->SetCacheFlag(static_cast<t_size>(key), NodeFlag::added, true);
			for (auto& row : *m_rt_cache.get_vec()) {
				int set = 1;
				cache_ptr->SetCacheFlag(row.first, NodeFlag::filterok, &set);
			}
			cc_filtered_masters = m_rt_cache.vec_Size();
			cc_non_master = m_rt_cache.bulk_Size() - cc_filtered_masters;

			// BUILD TREE ITEMS

			int counter = 0;

			std::vector<HTREEITEM> v_hItem_expanded_masters;
			std::shared_ptr<vec_t>& nu_vec_items = m_rt_cache.get_vec_ref();

			//

			SendMessage(m_hwndTreeView, WM_SETREDRAW, 0, 0);

			//


			for (auto& walk : *nu_vec_items)
			{
				mounted_param wmyparam(walk.first->first);
				if (!wmyparam.is_master() &&
					!wmyparam.is_nmrelease()) {
					continue;
				}

				TVINSERTSTRUCT tvis = { 0 };
				tvis.item.pszText = LPSTR_TEXTCALLBACK;
				tvis.item.iSelectedImage = I_IMAGECALLBACK;
				tvis.item.cChildren = I_CHILDRENCALLBACK;
				tvis.item.lParam = walk.first->first;

				tvis.hParent = TVI_ROOT;
				tvis.hInsertAfter = TVI_LAST;

				bool bbold = wmyparam.is_master() && (walk.first->second.first.id == m_idtracer_p->master_id);
				bbold |= wmyparam.is_nmrelease() && (walk.first->second.first.id == m_idtracer_p->release_id);

				if (bbold) {
					tvis.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN | TVIF_PARAM | TVIF_STATE;
					int img_ndx;
					on_tree_display_cell_image(wmyparam.master_ndx, wmyparam.release_ndx, walk.first->second.first.id, walk.first, img_ndx);

					tvis.item.iImage = TRACER_IMG_NDX/*img_ndx*/;
					tvis.item.iSelectedImage = TRACER_IMG_NDX/*img_ndx*/;
					tvis.item.state = TVIS_BOLD;
					tvis.item.stateMask = TVIS_BOLD;
				}
				else {
					tvis.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN | TVIF_PARAM | TVIF_STATE;
					tvis.item.iImage = -1;
					tvis.item.iSelectedImage = -1;
				}

				HTREEITEM newnode = TreeView_InsertItem(m_hwndTreeView, &tvis);
				walk.second = newnode;
				int ival = 0;
				std::shared_ptr<filter_cache>& cache_ptr = m_rt_cache.get_bulk();
				cache_ptr->SetCacheFlag(walk.first, NodeFlag::tree_created, &ival);
				bool val = false;
				if (cache_ptr->GetCacheFlag(walk.first, NodeFlag::expanded, &val)) {
					v_hItem_expanded_masters.emplace_back(newnode);
				}
			}

            {
                discogger_tree::scoped_version_restore restoring(m_version_restoring);
			    for (auto hnode : v_hItem_expanded_masters) {
				    TreeView_Expand(m_hwndTreeView, hnode, TVE_EXPAND);
			    }
            }

			//

			SendMessage(m_hwndTreeView, WM_SETREDRAW, 1, 0);

			//
		}

		m_results_filter.set_string(filter);
	}
	catch (foo_discogs_exception e) {
		//..
	}

	return FALSE;
}

void CFindReleaseTree::expand_releases(const pfc::string8& filter, t_size master_index, t_size master_list_pos) {

	try {
		//forward expand

		m_rt_cache.expand_releases(filter, master_index, master_list_pos, m_idtracer_p);

		//signal branch hit node to TVM_EXPAND
		ExpandHit(static_cast<int>(mounted_param(master_index, ~0, true, false).lparam()));
	}
	catch (foo_discogs_exception& e) {
		foo_discogs_exception ex;
		ex << "Error formating release list subitem [" << e.what() << "]";
		throw ex;
	}
}


void release_tree_cache::expand_releases(const pfc::string8& filter, t_size master_index, t_size master_list_pos, id_tracer* tracer_p) {


	pfc::array_t<Artist_ptr> m_find_release_artists = m_rt_manager->get_find_release_artists();
	Artist_ptr m_find_release_artist = m_rt_manager->get_find_release_artist();

	bool bversions_filter = get_conf()->find_release_filter_flag & FilterFlag::Versions;

	pfc::array_t<pfc::string> lcf_words;
	bool filtered = tokenize_filter(filter, lcf_words);

	int list_index = master_list_pos + 1;

	int walk_lparam;
	row_col_data row_data;

	try {
		int skipped = 0;
		mounted_param parent_mp(master_index, ~0, true, false);
		int parent_lparam = parent_mp.lparam();
		cache_t::const_iterator parent_cache = m_cache_ptr->cache.find(parent_lparam);
		cache_t::const_iterator new_release_cache;
		if (parent_cache == m_cache_ptr->cache.end() ||
            parent_cache->second.first.col_data_list.empty() || !m_find_release_artist ||
            master_index >= m_find_release_artist->master_releases.get_count() ||
            !m_find_release_artist->master_releases[master_index]) return;
		try {

			for (size_t j = 0; j < m_find_release_artist->master_releases[master_index]->sub_releases.get_size(); j++) {

				row_col_data row_data_subitem;

				mounted_param thisparam = { master_index, j, true, true };
				walk_lparam = thisparam.lparam();
				pfc::string8 sub_item;
				if (!get_cached_find_release_node(thisparam.lparam(), sub_item, row_data)) {

					// CACHE MAP EMPLACE
					sub_item = m_rt_manager->run_hook_columns(row_data, walk_lparam);
					cache_t& cache_map = m_cache_ptr->cache;
					cache_map.emplace(walk_lparam,
						std::pair<row_col_data, flagreg> { row_data, { get_Version(), 0 } });
					//
				}

				bool filter_match = !bversions_filter || !filtered || (filtered && check_match(sub_item, filter, lcf_words));

				if (filter_match) {

					cache_t& cache_map = m_cache_ptr->cache;
					cache_iterator_t walk_children = cache_map.find(walk_lparam);

					int ival = 1;
					//leaf spawned
					m_cache_ptr->SetCacheFlag(walk_children, NodeFlag::spawn, &ival);
					//leaf matched filter
					m_cache_ptr->SetCacheFlag(walk_children, NodeFlag::filterok, &ival);

					//tracer
					int row_pos = list_index + j - skipped;
					Release_ptr release = m_find_release_artist->master_releases[master_index]->sub_releases[j];
					tracer_p->release_check(release->id, row_pos, walk_lparam, master_list_pos, master_index);
				}
				else {

					skipped++;
				}
			}
		}
		catch (foo_discogs_exception& e) {
			foo_discogs_exception ex;
			ex << "Error formating release list item [" << e.what() << "]";
			throw ex;
		}

		//mark as pending (children not done) so branches are generated by OnTreeGetInfo->I_CHILDRENCALLBACK->OnTreeExpanding
		m_cache_ptr->SetCacheFlag(parent_lparam, NodeFlag::tree_created, false);
	}
	catch (foo_discogs_exception& e) {
		foo_discogs_exception ex;
		ex << "Error formating release list subitem [" << e.what() << "]";
		throw ex;
	}
	return;
}

bool CFindReleaseTree::materialize_version_rows(size_t master_index,HTREEITEM owner,size_t& count) {
    PFC_ASSERT(core_api::is_main_thread());
    if (m_version_native_edit || !m_dlg || !g_discogs || g_discogs->find_release_dialog!=m_dlg ||
        !m_idtracer_p || !owner || !m_find_release_artist) return false;
    const auto artist=m_find_release_artist;
    if (master_index>=artist->master_releases.get_count()) return false;
    const auto master=artist->master_releases[master_index];
    if (!master) return false;
    const mounted_param coord(master_index,~size_t(0),true,false);
    if (!coord.is_master()) return false;
    const int parent_key=static_cast<int>(coord.lparam());
    unsigned long parent_id=0;
    if (!discogger_search::parse_positive_discogs_id(master->id.get_ptr(),parent_id)) return false;
    auto* const dialog=m_dlg;
    const HWND dialog_window=dialog->m_hWnd,tree=m_hwndTreeView;
    const auto cache=m_rt_cache.get_bulk();
    const auto rows=m_rt_cache.get_vec();
    const int generation=m_rt_cache.get_Version();
    const auto search=dialog->current_search_request(),filter=dialog->current_filter_request();
    const auto mode=dialog->GetSearchMode();
    const size_t child_count=master->sub_releases.get_count();
    const auto current=[&] {
        return g_discogs && g_discogs->find_release_dialog==dialog && ::IsWindow(dialog_window) &&
            m_dlg==dialog && m_hwndTreeView==tree && ::IsWindow(tree) && m_find_release_artist==artist &&
            m_rt_cache.get_bulk()==cache && m_rt_cache.get_vec()==rows && m_rt_cache.get_Version()==generation &&
            dialog->is_current_search_request(search) && dialog->is_current_filter_request(filter) &&
            dialog->GetSearchMode()==mode && master_index<artist->master_releases.get_count() &&
            artist->master_releases[master_index]==master && master->sub_releases.get_count()==child_count;
    };
    if (!cache || !rows || !current()) return false;
    const auto parent=cache->cache.find(parent_key);
    if (parent==cache->cache.end() || parent->second.first.id!=static_cast<int>(parent_id) ||
        parent->second.first.col_data_list.empty()) return false;
    vec_iterator_t visible;
    find_vec_by_lparam(*rows,parent_key,visible);
    if (visible==rows->end() || visible->second!=owner || visible->first!=parent) return false;
    const uint32_t filter_mask=INDEXTOSTATEIMAGEMASK(static_cast<uint32_t>(NodeFlag::filterok));
    std::vector<int> keys;
    if (!discogger_tree::plan_authoritative_children<mounted_param>(cache->cache,master_index,child_count,
        [&](size_t i) {
            unsigned long id=0; const auto& child=master->sub_releases[i];
            return child && discogger_search::parse_positive_discogs_id(child->id.get_ptr(),id)?static_cast<int>(id):-1;
        },[&](int,const cache_t::mapped_type& r){return r.second.ver==generation && (r.second.flag&filter_mask)==filter_mask;},keys))
        return false;
    discogger_tree::win32_version_tree native(tree);
    struct native_scope{bool& flag;~native_scope(){flag=false;}} scope{m_version_native_edit};
    m_version_native_edit=true;
    const auto result=discogger_tree::ensure_version_children<mounted_param>(native,owner,master_index,keys,current,
        [&](HTREEITEM parent_handle,int key)->HTREEITEM {
            if (!current()) return nullptr;
            const auto row=cache->cache.find(key);
            if (row==cache->cache.end() || row->second.first.id<=0) return nullptr;
            const mounted_param child_row(key);
            unsigned long id=0;
            const auto& child=master->sub_releases[child_row.release_ndx];
            if (!child || !discogger_search::parse_positive_discogs_id(child->id.get_ptr(),id) ||
                static_cast<int>(id)!=row->second.first.id) return nullptr;
            return native.append(parent_handle,key,m_idtracer_p->release_id==id,TRACER_IMG_NDX);
        });
    if (!current()) return false;
    const bool complete=result.status==discogger_tree::insert_status::complete;
    cache->SetCacheFlag(static_cast<t_size>(parent_key),NodeFlag::tree_created,complete);
    if (!complete) return false;
    cache->SetCacheFlag(static_cast<t_size>(parent_key),NodeFlag::added,true);
    count=result.confirmed;
    return true;
}

// Concrete SDK 2026-10-01 (pinned tree 2ba8caeb73f72633ad7f60ee5f72ed8074a0eb17):
// array_t::move_from -> alloc_standard -> __array_lite_helper_t::move_from.
// This path shrinks to zero, frees old storage, then takes the two scalar
// buffer/size members. Even the non-realloc-safe zero-size branch allocates
// zero bytes (raw_malloc(0) returns null) and copies zero elements.
// Keep old and new shared_ptr objects pinned across the transfer. Do not
// generalize this guarantee to other array types/allocators or SDK versions.
static void commit_prepared_version_children(MasterRelease& master,
        pfc::array_t<Release_ptr>& prepared) noexcept {
    static_assert(std::is_same_v<decltype(master.sub_releases),
        pfc::array_t<Release_ptr,pfc::alloc_standard>>);
    static_assert(std::is_nothrow_destructible_v<Release_ptr>);
    master.sub_releases.move_from(prepared);
    master.loaded_releases=true;
}

bool CFindReleaseTree::publish_staged_version_rows(const MasterRelease_ptr& master,
        const MasterRelease_ptr& staged, size_t master_index, HTREEITEM owner,
        const pfc::string8& filter, abort_callback& abort) {
    PFC_ASSERT(core_api::is_main_thread());
    if (m_version_native_edit || !m_dlg || !g_discogs ||
        g_discogs->find_release_dialog != m_dlg || !m_idtracer_p ||
        !master || !staged || master == staged || master->loaded_releases ||
        !staged->loaded_releases || staged->id != master->id || !owner)
        return false;
    unsigned long parent_id=0;
    if (!discogger_search::parse_positive_discogs_id(master->id.get_ptr(),parent_id)) return false;
    const pfc::string8 initial_master_id=master->id;
    const mounted_param parent_row(master_index,~size_t(0),true,false);
    if (!parent_row.is_master()) return false;
    const int parent_key=static_cast<int>(parent_row.lparam());
    auto* const dialog=m_dlg;
    const HWND owner_window=dialog->m_hWnd, tree=m_hwndTreeView, filter_window=m_edit_filter;
    const auto artist=m_find_release_artist;
    const auto cache=m_rt_cache.get_bulk();
    const auto rows=m_rt_cache.get_vec();
    if (!artist || !cache || !rows || !::IsWindow(owner_window) ||
        !::IsWindow(tree) || !::IsWindow(filter_window) ||
        master_index>=artist->master_releases.get_count() ||
        artist->master_releases[master_index]!=master) return false;
    const int generation=m_rt_cache.get_Version();
    const auto search_ticket=dialog->current_search_request();
    const auto filter_ticket=dialog->current_filter_request();
    const auto query_mode=dialog->GetSearchMode();
    const auto filter_flags=dialog->config().find_release_filter_flag;
    auto* const tracer=m_idtracer_p;
    // No control messages in this fence. Recheck after each native operation.
    const auto current=[&] {
        return g_discogs && g_discogs->find_release_dialog==dialog &&
            ::IsWindow(owner_window) && m_dlg==dialog && m_hwndTreeView==tree &&
            m_edit_filter==filter_window && ::IsWindow(tree) && ::IsWindow(filter_window) &&
            m_find_release_artist==artist && m_rt_cache.get_bulk()==cache &&
            m_rt_cache.get_vec()==rows && m_rt_cache.get_Version()==generation &&
            dialog->is_current_search_request(search_ticket) &&
            dialog->is_current_filter_request(filter_ticket) && dialog->GetSearchMode()==query_mode &&
            dialog->config().find_release_filter_flag==filter_flags && m_idtracer_p==tracer &&
            master_index<artist->master_releases.get_count() &&
            artist->master_releases[master_index]==master && !master->loaded_releases &&
            !abort.is_aborting();
    };
    if (!current()) return false;
    using Snapshot=std::vector<std::pair<Release_ptr,pfc::string8>>;
    Snapshot old_children,new_children;
    std::set<const Release*> old_objects,new_objects;
    old_children.reserve(master->sub_releases.get_count());
    for (const auto& child:master->sub_releases) {
        if (!child) return false;
        old_objects.insert(child.get());
        old_children.emplace_back(child,child->id);
    }
    pfc::array_t<Release_ptr> prepared=staged->sub_releases;
    const size_t count=prepared.get_count();
    using Mapped=cache_t::mapped_type;
    discogger_tree::child_cache_replacement<Mapped,mounted_param> plan(cache->cache,master_index,count,generation);
    if (count && !mounted_param(master_index,count-1,true,true).is_release()) return false;
    new_children.reserve(count);
    std::vector<std::pair<size_t,size_t>> matched;
    matched.reserve(count);
    pfc::array_t<pfc::string> words;
    const bool filtered=tokenize_filter(filter,words);
    const bool versions_filter=filter_flags & FilterFlag::Versions;
    const auto trace_id=tracer->release_id,trace_master=tracer->master_id;
    const auto trace_coordinate=tracer->release_i.lparam(),trace_pos=tracer->release_pos;
    const bool trace_target=(tracer->release_i.is_release() && tracer->release_i.master_ndx==master_index) ||
        (!tracer->release_i.is_nmrelease() && trace_master==parent_id);
    mounted_param next_trace;
    const auto mask=[](NodeFlag f){return static_cast<uint32_t>(INDEXTOSTATEIMAGEMASK(static_cast<uint32_t>(f)));};
    for (size_t j=0;j<count;++j) {
        if (!current()) return false;
        const mounted_param coord(master_index,j,true,true);
        if (!coord.is_release()) return false;
        const auto child=prepared[j];
        unsigned long id=0;
        if (!child || old_objects.count(child.get()) || !new_objects.insert(child.get()).second ||
            !discogger_search::parse_positive_discogs_id(child->id.get_ptr(),id)) return false;
        // Worker children are private. Complete allocating rebinds and
        // formatting before touching the native tree or the live graph.
        child->master_release=master;
        child->master_id=master->id;
        row_col_data row;
        pfc::string8 text;
        if (search_query::is_undefined_artist(artist->id,true)) {
            fake_hook_undefined_release(child,text);
            row.id=static_cast<int>(id);
            row.col_data_list.emplace_back(0,text);
        } else text=run_hook_columns(row,static_cast<int>(coord.lparam()),staged);
        if (!current() || row.id!=static_cast<int>(id)) return false;
        const bool match=!versions_filter || !filtered || check_match(text,filter,words);
        const uint32_t flags=match?(mask(NodeFlag::spawn)|mask(NodeFlag::filterok)):0;
        if (!plan.append(static_cast<int>(id),Mapped{std::move(row),{generation,flags}})) return false;
        new_children.emplace_back(child,child->id);
        if (match) matched.emplace_back(master_index,j);
        if (trace_target && trace_id==id) next_trace=coord;
    }
    if (!plan.ready()) return false;
    const auto original_filter=m_rt_cache.m_vec_filter;
    std::vector<std::pair<size_t,size_t>> prepared_filter;
    prepared_filter.reserve(original_filter.size()+matched.size());
    bool appended=false;
    for (const auto& p:original_filter) {
        if (p.first==master_index && p.second!=~size_t(0)) {
            if (!appended) {prepared_filter.insert(prepared_filter.end(),matched.begin(),matched.end());appended=true;}
            continue;
        }
        prepared_filter.push_back(p);
        if (p.first==master_index && p.second==~size_t(0) && !appended) {
            prepared_filter.insert(prepared_filter.end(),matched.begin(),matched.end());appended=true;
        }
    }
    discogger_tree::win32_version_tree native(tree);
    flagreg* parent_flags=nullptr;
    // Pure ownership/graph validation after the final native topology check.
    const auto validate=[&] {
        if (!current() || !staged->loaded_releases || staged->id!=master->id ||
            master->id!=initial_master_id ||
            master->sub_releases.get_count()!=old_children.size() ||
            staged->sub_releases.get_count()!=new_children.size() ||
            m_rt_cache.m_vec_filter!=original_filter ||
            tracer->release_id!=trace_id || tracer->master_id!=trace_master ||
            tracer->release_i.lparam()!=trace_coordinate || tracer->release_pos!=trace_pos)
            return false;
        for (size_t j=0;j<old_children.size();++j)
            if (master->sub_releases[j]!=old_children[j].first ||
                master->sub_releases[j]->id!=old_children[j].second) return false;
        for (size_t j=0;j<new_children.size();++j)
            if (staged->sub_releases[j]!=new_children[j].first ||
                prepared[j]!=new_children[j].first || prepared[j]->id!=new_children[j].second ||
                prepared[j]->master_release!=master || prepared[j]->master_id!=master->id) return false;
        const auto parent=cache->cache.find(parent_key);
        if (parent==cache->cache.end() || parent->second.first.id!=static_cast<int>(parent_id) ||
            parent->second.first.col_data_list.empty()) return false;
        vec_iterator_t row;
        find_vec_by_lparam(*rows,parent_key,row);
        if (row==rows->end() || row->first!=parent || row->second!=owner) return false;
        parent_flags=&parent->second.second;
        return true;
    };
    if (!current() || !pfc::string8(get_edit_filter_string()).equals(filter) || !current()) return false;
    struct native_scope {bool& flag; ~native_scope(){flag=false;}} scope{m_version_native_edit};
    m_version_native_edit=true;
    const auto result=discogger_tree::publish_version_cache<mounted_param>(plan,cache->cache,*rows,native,
        owner,master_index,generation,current,validate,[&](HTREEITEM h,int key){
            if (m_hit==h) m_hit=nullptr;
            m_pending_version_hits.cancel(h);
            if (m_tvi_selected==h) m_tvi_selected=nullptr;
            if (m_post_selection_param==static_cast<size_t>(key)) m_post_selection_param=pfc_infinite;
        },[&]() noexcept {
            commit_prepared_version_children(*master,prepared);
            m_rt_cache.m_vec_filter.swap(prepared_filter);
            if (trace_target) {tracer->release_i=next_trace;tracer->release_pos=pfc_infinite;}
            const mounted_param post(static_cast<LPARAM>(m_post_selection_param));
            if (post.is_release() && post.master_ndx==master_index) m_post_selection_param=pfc_infinite;
            const uint32_t flags=parent_flags->ver==generation?parent_flags->flag:0;
            parent_flags->ver=generation;
            parent_flags->flag=(flags|mask(NodeFlag::added))&~mask(NodeFlag::tree_created);
        });
    if (result.status!=discogger_tree::publication_status::published) {
        if (result.status==discogger_tree::publication_status::native_incomplete && current()) {
            cache->SetCacheFlag(static_cast<t_size>(parent_key),NodeFlag::tree_created,false);
            log_msg("Discogger: incomplete native edition detachment; retained prior graph/cache.");
        }
        return false;
    }
    return true;
}

// from dlg callback (expand_master_release_process_callback)
// or from local on_release_selected
void CFindReleaseTree::on_expand_master_release_done(const MasterRelease_ptr& master_release, int list_index, threaded_process_status& p_status, abort_callback& p_abort, const MasterRelease_ptr& staged_master, bool allow_autofill) {
    // An async release load may complete after the user changes artist, tree
    // filter, or selection. Do not dereference a stale list position or mutate
    // the tree until the original row is still in the current snapshot.
    PFC_ASSERT(core_api::is_main_thread());
    const auto original_rows = m_rt_cache.get_vec();
    if (!master_release || !m_find_release_artist || list_index < 0 ||
        !original_rows || static_cast<size_t>(list_index) >= original_rows->size())
        return;
    // A filter rebuild can reuse the same numeric row for a different master.
    // Check both its kind and the exact source object before any tree mutation.
    mounted_param selected_row(original_rows->at(static_cast<size_t>(list_index)).first->first);
    if (!selected_row.is_master() ||
        selected_row.master_ndx >= m_find_release_artist->master_releases.get_count() ||
        m_find_release_artist->master_releases[selected_row.master_ndx] != master_release)
        return;

    const auto parent_at_entry = original_rows->at(static_cast<size_t>(list_index)).second;
    const auto edit_at_entry = m_edit_release;
    const bool may_autofill = staged_master && allow_autofill && m_dlg &&
        ::IsWindow(edit_at_entry) && ::IsWindow(m_hwndTreeView) &&
        parent_at_entry && TreeView_GetSelection(m_hwndTreeView) == parent_at_entry;
    const auto edit_ticket = may_autofill ? m_dlg->current_release_edit_request() : 0;
    pfc::string8 initial_edit;
    if (may_autofill) initial_edit = uGetWindowText(edit_at_entry);
    // Synchronous programmatic selection notifications during a worker's
    // publication must not bypass the explicit final autofill admission.
    if (m_async_master_publication) return;
    struct publication_scope {
        bool& active;
        ~publication_scope() { active = false; }
    } scope{m_async_master_publication};
    m_async_master_publication = static_cast<bool>(staged_master);

    const int master_i=static_cast<int>(selected_row.master_ndx);
    const pfc::string8 filter=get_edit_filter_string();
    const int parent_key=static_cast<int>(selected_row.lparam());
    const auto accepted_artist=m_find_release_artist;
    const auto accepted_cache=m_rt_cache.get_bulk();
    const int accepted_generation=m_rt_cache.get_Version();
    auto* const accepted_dialog=m_dlg;
    const HWND accepted_tree=m_hwndTreeView;
    const auto search_ticket=accepted_dialog?accepted_dialog->current_search_request():0;
    const auto filter_ticket=accepted_dialog?accepted_dialog->current_filter_request():0;
    const auto still_current=[&] {
        return accepted_dialog && g_discogs && g_discogs->find_release_dialog==accepted_dialog &&
            m_dlg==accepted_dialog && m_hwndTreeView==accepted_tree && ::IsWindow(accepted_tree) &&
            m_find_release_artist==accepted_artist && m_rt_cache.get_bulk()==accepted_cache &&
            m_rt_cache.get_Version()==accepted_generation &&
            accepted_dialog->is_current_search_request(search_ticket) &&
            accepted_dialog->is_current_filter_request(filter_ticket) &&
            selected_row.master_ndx<accepted_artist->master_releases.get_count() &&
            accepted_artist->master_releases[selected_row.master_ndx]==master_release;
    };
    if (!still_current()) return;
    if (staged_master) {
        if (!publish_staged_version_rows(master_release,staged_master,selected_row.master_ndx,
                parent_at_entry,filter,p_abort)) return;
        // Native presentation is a separate, retryable operation after the
        // graph/cache commit. A failed insert must not authorize autofill.
        size_t visible_children=0;
        if (!still_current() || !materialize_version_rows(selected_row.master_ndx,parent_at_entry,visible_children) ||
            !still_current()) return;
        TVITEM parent{};
        parent.hItem=parent_at_entry;
        parent.mask=TVIF_PARAM;
        if (!TreeView_GetItem(accepted_tree,&parent) || !still_current() || parent.lParam!=parent_key) return;
        parent.mask=TVIF_CHILDREN;
        parent.cChildren=static_cast<int>(visible_children);
        if (!TreeView_SetItem(accepted_tree,&parent) || !still_current()) return;
        // A successful graph update need not still have a presentation intent
        // (e.g. the user collapsed that master). Other masters keep theirs.
        if (m_pending_version_hits.take(parent_at_entry,accepted_generation)) {
            const auto previous=m_hit;
            m_hit=parent_at_entry; // synchronous Wine display compatibility
            ExpandHit(parent_key);
            if (still_current() && !m_hit && previous!=parent_at_entry) m_hit=previous;
        }
        if (!still_current()) return;
    } else {

	int state_expanded = 1;
	bool bnodeset = set_node_expanded(atoi(master_release->id), state_expanded, false);

	if (bnodeset) {

		m_rt_cache.expand_releases(filter.c_str(), master_i, list_index, m_idtracer_p);

		//signal branch node to TVM_EXPAND
		ExpandHit(static_cast<int>(mounted_param(master_i, ~0, true, false).lparam()));

		mounted_param mparam(master_i, ~0, true, false);
		t_size lparam = mparam.lparam();

		std::shared_ptr<filter_cache>& cache_ptr = m_rt_cache.get_bulk();

		int ival = 1; // * NODE EXPANDED
		cache_ptr->SetCacheFlag(lparam, NodeFlag::expanded, ival);

		//todo: fix patch empty/duplicated entries
		if (g_os_is_wine) {
			::InvalidateRect(m_hwndTreeView, {0}, true);
		}

	}

    }

	const std::shared_ptr<vec_t> vec_items = m_rt_cache.get_vec();
    // expand_releases() may rebuild the visible row cache. Verify again
    // before the former unchecked at(list_index) dereference.
    if (!still_current() || !vec_items) return;
    vec_iterator_t accepted_row;
    find_vec_by_lparam(*vec_items,parent_key,accepted_row);
    if (accepted_row==vec_items->end()) return;
    const auto accepted_handle=accepted_row->second;
    mounted_param myparam(accepted_row->first->first);
    // Child insertion/re-filtering must not make the old row index auto-fill
    // a different release ID after the asynchronous expansion.
    if (!myparam.is_master() || myparam.master_ndx != static_cast<size_t>(master_i))
        return;

	pfc::string8 release_url;

	//autofill release_id textbox ...
	// The accepted graph may still be useful after a newer manual edit,
    // but that edit and selection belong to the user, not this worker.
    if (!allow_autofill || (staged_master && (!may_autofill || !m_dlg ||
        m_edit_release != edit_at_entry || !::IsWindow(edit_at_entry) ||
        !::IsWindow(m_hwndTreeView) ||
        m_dlg->current_release_edit_request() != edit_ticket ||
        !pfc::string8(uGetWindowText(edit_at_entry)).equals(initial_edit) ||
        TreeView_GetSelection(m_hwndTreeView) != parent_at_entry ||
        accepted_handle != parent_at_entry || !still_current()))) return;
    if (!still_current()) return;
    size_t autofill_id = get_autofill_release_id(myparam, atoi(master_release->id));

	if (autofill_id != ~0)
		uSetWindowText(m_edit_release, std::to_string(autofill_id).c_str());

}

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
bool CFindReleaseTree::runner_qa_coordinate_identity() {
    PFC_ASSERT(core_api::is_main_thread());
    const size_t none = ~size_t(0);
    const auto invalid = [](const mounted_param& row) {
        return !row.is_master() && !row.is_release() && !row.is_nmrelease() &&
            row.lparam() == ~t_size(0);
    };
    const mounted_param master(0, none, true, false);
    if (!mounted_param(static_cast<LPARAM>(master.lparam())).is_master()) return false;
    const mounted_param standalone(none, 0, false, true);
    if (!mounted_param(static_cast<LPARAM>(standalone.lparam())).is_nmrelease()) return false;
    const mounted_param child(0, 0, true, true);
    if (!mounted_param(static_cast<LPARAM>(child.lparam())).is_release()) return false;
    if (!invalid(mounted_param(9999, none, true, false))) return false;
    if (!invalid(mounted_param(none, 9999, false, true))) return false;
    if (!invalid(mounted_param(0, 65536, true, true))) return false;
    if (!invalid(mounted_param(32768, none, true, false))) return false;
    if (!invalid(mounted_param(LPARAM(-2)))) return false;
    const mounted_param edge(32767, 65535, true, true);
    const mounted_param restored(static_cast<LPARAM>(edge.lparam()));
    if (!restored.is_release() || restored.master_ndx != 32767 || restored.release_ndx != 65535) return false;
    if (!invalid(mounted_param(static_cast<LPARAM>(0x270f270f)))) return false;
    return true;
}

bool CFindReleaseTree::runner_qa_tracker_identity() {
    PFC_ASSERT(core_api::is_main_thread());
    id_tracer tracer;
    CFindReleaseTree probe(m_dlg,&tracer);
    auto artist=std::make_shared<Artist>("410601");
    auto a=std::make_shared<MasterRelease>("410602");
    auto b=std::make_shared<MasterRelease>("410603");
    auto ar=std::make_shared<Release>("410604");
    auto br=std::make_shared<Release>("410605");
    auto standalone=std::make_shared<Release>("410606");
    a->title="A"; b->title="B"; ar->title="Edition A"; br->title="Edition B";
    a->sub_releases.append_single(ar);
    b->sub_releases.append_single(br);
    artist->master_releases.append_single(a);
    artist->master_releases.append_single(b);
    artist->releases.append_single(standalone);
    artist->search_order_master.append_single(false);
    artist->search_order_master.append_single(true);
    artist->search_order_master.append_single(true);
    tracer.release_tag=true;
    tracer.master_tag=true;
    tracer.master_id=410603;
    tracer.release_id=410605;
    const auto scan=[&](const char* master="",const char* release=""){
        probe.init_tracker_i(artist,master,release,false,true);
    };
    const auto none=static_cast<size_t>(pfc_infinite);
    const auto denied=[&]{return !tracer.release_i.valid_coordinates()&&tracer.release_pos==none;};
    scan();
    if (tracer.master_i!=1 || tracer.master_pos!=3 || !tracer.release_i.is_release() ||
        tracer.release_i.master_ndx!=1 || tracer.release_pos!=4) return false;
    tracer.release_id=410604; scan();
    if (tracer.master_i!=1 || !denied()) return false;
    tracer.release_id=410606; scan();
    if (tracer.master_i!=1 || !denied()) return false;
    tracer.release_id=410605; scan("B","");
    if (!tracer.release_i.is_release()) return false;
    scan("","wrong");
    if (tracer.master_i!=1 || !denied()) return false;
    tracer.master_id=none; tracer.master_tag=false; scan();
    if (tracer.master_i!=1 || !tracer.release_i.is_release() || tracer.master_tag) return false;
    tracer.release_id=410606; scan();
    if (tracer.master_i!=none || !tracer.release_i.is_nmrelease()) return false;
    tracer.release_id=410605; br->id="410605junk"; scan();
    if (tracer.master_i!=none || !denied()) return false;
    br->id="000410605"; scan();
    if (!tracer.release_i.is_release()) return false;
    artist->search_order_master.append_single(true); scan();
    if (tracer.master_i!=none || !denied()) return false;
    probe.init_tracker_i(nullptr,"","",false,true);
    return tracer.master_i==none && tracer.master_pos==none && denied();
}

bool CFindReleaseTree::runner_qa_autofill_identity() {
    PFC_ASSERT(core_api::is_main_thread());
    id_tracer tracer;
    CFindReleaseTree probe(m_dlg, &tracer);
    Artist_ptr artist = std::make_shared<Artist>("410601");
    auto master = std::make_shared<MasterRelease>("410602");
    master->main_release_id = "410603";
    auto standalone = std::make_shared<Release>("410604");
    auto child = std::make_shared<Release>("410605");
    master->sub_releases.append_single(child);
    artist->master_releases.append_single(master);
    artist->releases.append_single(standalone);
    probe.m_find_release_artist = artist;
    const mounted_param m(0, ~size_t(0), true, false);
    const mounted_param r(~size_t(0), 0, false, true);
    const mounted_param c(0, 0, true, true);
    const size_t denied = ~size_t(0);
    // Same coordinates after a rebuild are not the same provider identity.
    if (probe.get_autofill_release_id(r, 410604) != 410604) return false;
    if (probe.get_autofill_release_id(r, 410600) != denied) return false;
    if (probe.get_autofill_release_id(c, 410605) != 410605) return false;
    if (probe.get_autofill_release_id(c, 410600) != denied) return false;
    if (probe.get_autofill_release_id(m, 410602) != 410603) return false;
    tracer.master_id = 410600; tracer.release_id = 410699;
    if (probe.get_autofill_release_id(m, 410600) != denied) return false;
    tracer.master_id = pfc_infinite; tracer.release_id = pfc_infinite;
    probe.m_idtracer_p = nullptr;
    if (probe.get_autofill_release_id(m, 410602) != 410603) return false;
    probe.m_idtracer_p = &tracer;
    master->main_release_id = "2147483648";
    if (probe.get_autofill_release_id(m, 410602) != denied) return false;
    master->main_release_id = "410603";
    master->id = "410602junk";
    if (probe.get_param_id_master(m) != -1) return false;
    master->id = "410602";
    tracer.master_id = 410602; tracer.release_id = 410699;
    if (probe.get_autofill_release_id(m, 410602) != 410699) return false;
    tracer.master_id = pfc_infinite; tracer.release_id = 410605;
    master->sub_releases[0].reset();
    master->sub_releases.append_single(child);
    if (probe.get_autofill_release_id(m, 410602) != 410605) return false;
    child->id = "410605junk";
    if (probe.get_autofill_release_id(m, 410602) != 410603) return false;
    return true;
}

bool CFindReleaseTree::runner_qa_preview_child_filter() {
    PFC_ASSERT(core_api::is_main_thread());
    // Real cache iterator retained by a visible row across lazy insertion.
    filter_cache growing;
    row_col_data root;
    root.id = 410500;
    root.col_data_list.emplace_back(0, "Retained master");
    const auto held = growing.cache.emplace(9999, std::make_pair(root, flagreg{0, 0})).first;
    vec_t visible;
    visible.emplace_back(held, nullptr);
    for (int i = 0; i < 2048; ++i)
        growing.cache.emplace(i, std::make_pair(row_col_data{}, flagreg{0, 0}));
    if (visible.front().first != growing.cache.find(9999) ||
        visible.front().first->second.first.id != 410500) return false;
    bool flag = true;
    auto missing = growing.cache.end();
    int set = 1;
    if (growing.GetCacheFlag(missing, NodeFlag::expanded, &flag) || flag ||
        growing.SetCacheFlag(missing, NodeFlag::expanded, &set)) return false;
    flag = true;
    if (growing.GetCacheFlag(static_cast<t_size>(9998), NodeFlag::expanded, flag) || flag)
        return false;
    auto present = visible.front().first;
    if (!growing.SetCacheFlag(present, NodeFlag::expanded, &set) ||
        !growing.GetCacheFlag(present, NodeFlag::expanded, &flag) || !flag)
        return false;
    // Native row lookup: identical numbers in distinct provider namespaces.
    const int standalone_key = static_cast<int>(mounted_param(~size_t(0), 0, false, true).lparam());
    const int master_key = static_cast<int>(mounted_param(0, ~size_t(0), true, false).lparam());
    const int child_key = static_cast<int>(mounted_param(0, 0, true, true).lparam());
    cache_t collision_cache;
    row_col_data collision;
    collision.id = 410501;
    collision_cache.emplace(standalone_key, std::make_pair(collision, flagreg{0, 0}));
    collision_cache.emplace(child_key, std::make_pair(collision, flagreg{0, 0}));
    collision_cache.emplace(master_key, std::make_pair(collision, flagreg{0, 0}));
    vec_t collisions;
    collisions.emplace_back(collision_cache.find(standalone_key), nullptr);
    collisions.emplace_back(collision_cache.find(child_key), nullptr);
    vec_iterator_t found;
    find_vec_by_master_id(collisions, 410501, found);
    if (found != collisions.end()) return false;
    collisions.emplace_back(collision_cache.find(master_key), nullptr);
    find_vec_by_master_id(collisions, 410501, found);
    if (found == collisions.end() || found->first->first != master_key) return false;

    // Isolated real cache pipeline; use the actual undefined-master artist
    // sentinel (not the general combined-search preview ID zero).
    id_tracer tracer;
    Artist_ptr artist = std::make_shared<Artist>(search_query::k_ukm_id);
    CFindReleaseTree probe(m_dlg, &tracer);
    auto master = std::make_shared<MasterRelease>("410501");
    master->title = "Unrelated master title";
    auto child = std::make_shared<Release>("410502");
    child->title = "SyntheticEditionNeedle version";
    master->sub_releases.append_single(child);
    artist->master_releases.append_single(master);
    artist->search_order_master.append_single(true);
    probe.m_find_release_artist = artist;
    auto& cache = probe.m_rt_cache;
    const auto verify = [&](size_t expected_rows) {
        auto rows = cache.get_vec();
        if (!rows || rows->size() != expected_rows) return false;
        if (expected_rows && rows->front().first->first != master_key) return false;
        pfc::string8 text;
        row_col_data row;
        return cache.get_cached_find_release_node(child_key, text, row) &&
            row.id == 410502 && text.get_length() && text.equals(row.col_data_list.front().second);
    };
    cache.update_releases("SyntheticEditionNeedle", updRelSrc::ArtistSearchAT, false, &tracer, false);
    if (!verify(1)) return false;
    cache.update_releases("version", updRelSrc::Filter, false, &tracer, false);
    if (!verify(1)) return false;
    cache.update_releases("Unrelated master", updRelSrc::Filter, false, &tracer, false);
    if (!verify(1)) return false;
    cache.update_releases("no-match-410599", updRelSrc::Filter, false, &tracer, false);
    return verify(0);
}

bool CFindReleaseTree::runner_qa_pending_expansion() {
    PFC_ASSERT(core_api::is_main_thread());
    const auto rows=m_rt_cache.get_vec();
    if (!rows || !m_find_release_artist || !m_dlg) return false;
    std::vector<std::pair<HTREEITEM,int>> masters;
    for (const auto& visible:*rows) {
        const mounted_param row(visible.first->first);
        if (!row.is_master() || !visible.second ||
            row.master_ndx>=m_find_release_artist->master_releases.get_count()) continue;
        const auto& master=m_find_release_artist->master_releases[row.master_ndx];
        if (master && !master->loaded_releases)
            masters.emplace_back(visible.second,visible.first->first);
    }
    if (masters.size()<2) return false;
    size_t requests=0;
    struct qa_scope {
        size_t*& sink;
        size_t* saved_sink;
        size_t& mode;
        size_t saved_mode;
        discogger_tree::pending_expansions<HTREEITEM>& pending;
        discogger_tree::pending_expansions<HTREEITEM> saved_pending;
        ~qa_scope() { sink=saved_sink; mode=saved_mode; pending=std::move(saved_pending); }
    } scope{m_qa_version_request_count,m_qa_version_request_count,
        m_dlg->m_query_mode,m_dlg->m_query_mode,m_pending_version_hits,m_pending_version_hits};
    m_pending_version_hits.clear();
    m_qa_version_request_count=&requests;
    m_dlg->m_query_mode=SearchMode::DEFAULT_SEARCH;
    const auto generation=m_rt_cache.get_Version();
    const auto notify=[&](size_t i,UINT action) {
        NMTREEVIEW notification{};
        notification.hdr.hwndFrom=m_hwndTreeView;
        notification.itemNew.hItem=masters[i].first;
        notification.itemNew.lParam=masters[i].second;
        notification.itemNew.mask=TVIF_CHILDREN;
        notification.action=action;
        BOOL handled=FALSE;
        return OnReleaseTreeExpanding(0,&notification.hdr,handled);
    };
    // Two actual HWND master notifications, in either completion order.
    // Only the final service dispatch is intercepted; no network request.
    if (notify(0,TVE_EXPAND)!=TRUE || notify(1,TVE_EXPAND)!=TRUE || requests!=2 ||
        !m_pending_version_hits.contains(masters[0].first,generation) ||
        !m_pending_version_hits.contains(masters[1].first,generation)) return false;
    // Model collapse cancellation without destroying another master's intent.
    if (notify(0,TVE_COLLAPSE)!=FALSE ||
        m_pending_version_hits.contains(masters[0].first,generation) ||
        !m_pending_version_hits.contains(masters[1].first,generation)) return false;
    if (notify(0,TVE_EXPAND)!=TRUE || requests!=3 ||
        !m_pending_version_hits.take(masters[1].first,generation) ||
        !m_pending_version_hits.contains(masters[0].first,generation) ||
        !m_pending_version_hits.take(masters[0].first,generation)) return false;
    return !m_pending_version_hits.take(masters[0].first,generation);
}

bool CFindReleaseTree::runner_qa_staged_master_publication() {
    PFC_ASSERT(core_api::is_main_thread());
    // Exercise the real pinned SDK array transfer (not a synthetic container).
    // Both old and new shared_ptr objects are pinned while the buffer moves.
    {
        MasterRelease probe("410000");
        const auto first=std::make_shared<Release>("410001");
        const auto second=std::make_shared<Release>("410002");
        probe.sub_releases.append_single(first);
        pfc::array_t<Release_ptr> prepared;
        prepared.append_single(second);
        prepared.append_single(first);
        const auto* expected=prepared.get_ptr();
        commit_prepared_version_children(probe,prepared);
        if (!probe.loaded_releases || prepared.get_count()!=0 ||
            probe.sub_releases.get_ptr()!=expected || probe.sub_releases.get_count()!=2 ||
            probe.sub_releases[0]!=second || probe.sub_releases[1]!=first) return false;
        pfc::array_t<Release_ptr> empty;
        commit_prepared_version_children(probe,empty);
        if (probe.sub_releases.get_count() || empty.get_count() ||
            first.use_count()!=1 || second.use_count()!=1) return false;
        pfc::array_t<Release_ptr> single;
        single.append_single(first);
        expected=single.get_ptr();
        commit_prepared_version_children(probe,single);
        if (single.get_count() || probe.sub_releases.get_count()!=1 ||
            probe.sub_releases.get_ptr()!=expected || probe.sub_releases[0]!=first) return false;
    }
    const auto rows = m_rt_cache.get_vec();
    if (!rows || !m_find_release_artist) return false;
    for (size_t index = 0; index < rows->size(); ++index) {
        mounted_param row(rows->at(index).first->first);
        if (!row.is_master() ||
            row.master_ndx >= m_find_release_artist->master_releases.get_count())
            continue;
        const MasterRelease_ptr master = m_find_release_artist->master_releases[row.master_ndx];
        if (!master || master->loaded_releases || master->sub_releases.get_count())
            continue;
        MasterRelease_ptr staged = std::make_shared<MasterRelease>(master->id.get_ptr());
        Release_ptr version = std::make_shared<Release>("410099");
        version->title = "Synthetic staged version";
        version->loaded_preview = true;
        staged->sub_releases.append_single(version);
        staged->loaded_releases = true;
        fake_threaded_process_status status;
        abort_callback_dummy abort;
        // Negative: a stage for another master must not mutate the visible one.
        MasterRelease_ptr foreign = std::make_shared<MasterRelease>("999999");
        foreign->sub_releases.append_single(version);
        foreign->loaded_releases = true;
        const int child_key = static_cast<int>(mounted_param(row.master_ndx, 0, true, true).lparam());
        row_col_data formatted;
        const auto rejected = [&](const MasterRelease_ptr& source) {
            return run_hook_columns(formatted, child_key, source).equals("[Release unavailable]") &&
                formatted.id == -1;
        };
        if (!rejected(foreign)) return false;
        staged->loaded_releases = false;
        if (!rejected(staged)) return false;
        staged->loaded_releases = true;
        version->id = "12x";
        if (!rejected(staged)) return false;
        version->id = "410099";
        if (master->loaded_releases || master->sub_releases.get_count()) return false;
        on_expand_master_release_done(master, static_cast<int>(index), status, abort, foreign);
        if (master->loaded_releases || master->sub_releases.get_count()) return false;
        // Negative: a stale/out-of-range row must not publish anything.
        on_expand_master_release_done(master, static_cast<int>(rows->size()), status, abort, staged);
        if (master->loaded_releases || master->sub_releases.get_count()) return false;
        // Real original cache and HWND rows: three partial previews, then
        // replace with two private versions in a different order.
        const auto owner=rows->at(index).second;
        auto cache=m_rt_cache.get_bulk();
        if (!owner || !cache) return false;
        const int parent_key=static_cast<int>(row.lparam());
        if (!m_dlg || cache->cache.find(parent_key)==cache->cache.end()) return false;
        // Exercise the real native notification with the exact current HWND
        // and row. Intercept only the final service dispatch (no network).
        const auto probe_expansion = [&](bool has_previews) {
            size_t requests=0;
            struct qa_scope {
                size_t*& sink;
                size_t* saved_sink;
                size_t& mode;
                size_t saved_mode;
                HTREEITEM& hit;
                HTREEITEM saved_hit;
                flagreg& flags;
                flagreg saved_flags;
                discogger_tree::pending_expansions<HTREEITEM>& pending;
                discogger_tree::pending_expansions<HTREEITEM> saved_pending;
                ~qa_scope() {
                    sink=saved_sink; mode=saved_mode; hit=saved_hit; flags=saved_flags;
                    pending=std::move(saved_pending);
                }
            } scope{m_qa_version_request_count,m_qa_version_request_count,
                m_dlg->m_query_mode,m_dlg->m_query_mode,m_hit,m_hit,
                cache->cache.at(parent_key).second,cache->cache.at(parent_key).second,
                m_pending_version_hits,m_pending_version_hits};
            m_qa_version_request_count=&requests;
            m_dlg->m_query_mode=SearchMode::DEFAULT_SEARCH;
            NMTREEVIEW notification{};
            notification.hdr.hwndFrom=m_hwndTreeView;
            notification.itemNew.hItem=owner;
            notification.itemNew.lParam=parent_key;
            notification.itemNew.mask=TVIF_CHILDREN;
            notification.action=TVE_EXPAND;
            BOOL handled=FALSE;
            const auto prior_count=TreeView_GetCount(m_hwndTreeView);
            const auto prior_flags=scope.saved_flags;
            for (int attempt=0;attempt<2;++attempt) {
                if (OnReleaseTreeExpanding(0,&notification.hdr,handled)!=TRUE ||
                    requests!=static_cast<size_t>(attempt+1) ||
                    cache->cache.at(parent_key).second.flag!=prior_flags.flag ||
                    cache->cache.at(parent_key).second.ver!=prior_flags.ver ||
                    TreeView_GetCount(m_hwndTreeView)!=prior_count ||
                    master->loaded_releases) return false;
            }
            // Stale HWND/key combinations never start work.
            notification.itemNew.lParam=child_key;
            if (OnReleaseTreeExpanding(0,&notification.hdr,handled)!=TRUE || requests!=2)
                return false;
            notification.itemNew.lParam=parent_key;
            {
                discogger_tree::scoped_version_restore restoring(m_version_restoring);
                const auto result=OnReleaseTreeExpanding(0,&notification.hdr,handled);
                if (result!=(has_previews?FALSE:TRUE) || requests!=2) return false;
            }
            if (has_previews) {
                // AT query results must still show only their matching rows.
                m_dlg->m_query_mode=SearchMode::AT;
                if (OnReleaseTreeExpanding(0,&notification.hdr,handled)!=FALSE || requests!=2 ||
                    TreeView_GetCount(m_hwndTreeView)!=prior_count) return false;
            }
            return true;
        };
        if (!probe_expansion(false)) return false;
        for (const char* id:{"410098","410099","410100"}) {
            auto preview=std::make_shared<Release>(id);
            preview->title="Synthetic old preview";
            preview->loaded_preview=true;
            preview->master_release=master;
            preview->master_id=master->id;
            master->sub_releases.append_single(preview);
        }
        m_rt_cache.expand_releases(get_edit_filter_string(),row.master_ndx,index,m_idtracer_p);
        for (size_t j=0;j<3;++j) {
            const auto key=mounted_param(row.master_ndx,j,true,true).lparam();
            if (cache->cache.find(static_cast<int>(key))==cache->cache.end()) return false;
            cache->SetCacheFlag(key,NodeFlag::filterok,true);
        }
        cache->SetCacheFlag(static_cast<t_size>(parent_key),NodeFlag::added,true);
        size_t visible_children=0;
        if (!materialize_version_rows(row.master_ndx,owner,visible_children) || visible_children!=3)
            return false;
        if (!probe_expansion(true)) return false;
        const auto old_native_count=TreeView_GetCount(m_hwndTreeView);
        const int second_key=static_cast<int>(mounted_param(row.master_ndx,1,true,true).lparam());
        const int tail_key=static_cast<int>(mounted_param(row.master_ndx,2,true,true).lparam());
        const auto old_first=master->sub_releases[0];
        auto duplicate=std::make_shared<MasterRelease>(master->id.get_ptr());
        for (int n=0;n<2;++n) {
            auto child=std::make_shared<Release>("410099");
            child->title="Synthetic duplicate";
            child->loaded_preview=true;
            duplicate->sub_releases.append_single(child);
        }
        duplicate->loaded_releases=true;
        on_expand_master_release_done(master,static_cast<int>(index),status,abort,duplicate,false);
        if (master->loaded_releases || master->sub_releases.get_count()!=3 ||
            master->sub_releases[0]!=old_first ||
            TreeView_GetCount(m_hwndTreeView)!=old_native_count) return false;
        auto second_version=std::make_shared<Release>("410098");
        second_version->title="Synthetic staged second version";
        second_version->loaded_preview=true;
        staged->sub_releases.append_single(second_version);
        // Positive: the exact live master row receives the staged versions.
        if (!::IsWindow(m_edit_release)) return false;
        const pfc::string8 saved_edit = uGetWindowText(m_edit_release);
        uSetWindowText(m_edit_release, "410090");
        const auto intent_generation=m_rt_cache.get_Version();
        m_pending_version_hits.remember(owner,intent_generation);
        on_expand_master_release_done(master, static_cast<int>(index), status, abort, staged, false);
        if (m_pending_version_hits.contains(owner,intent_generation)) return false;
        if (!pfc::string8(uGetWindowText(m_edit_release)).equals("410090")) return false;
        uSetWindowText(m_edit_release, saved_edit.get_ptr());
        if (!master->loaded_releases || master->sub_releases.get_count() != 2 ||
            master->sub_releases[0] != version || master->sub_releases[1]!=second_version ||
            master->sub_releases[1]==old_first || cache->cache.count(tail_key) ||
            version->master_release != master ||
            version->master_id != master->id) return false;
        pfc::string8 displayed;
        if (!m_rt_cache.get_cached_find_release_node(child_key, displayed, formatted) ||
            formatted.id != 410099 || !displayed.get_length()) return false;
        // Real TreeView: a verified existing child must not be inserted again.
        auto cached=cache->cache.find(child_key);
        auto cached_second=cache->cache.find(second_key);
        if (cached==cache->cache.end() || cached_second==cache->cache.end() ||
            cached_second->second.first.id!=410098) return false;
        cache->SetCacheFlag(static_cast<t_size>(child_key),NodeFlag::filterok,true);
        cache->SetCacheFlag(static_cast<t_size>(second_key),NodeFlag::filterok,true);
        if (!materialize_version_rows(row.master_ndx,owner,visible_children) || visible_children!=2)
            return false;
        const auto handle=TreeView_GetChild(m_hwndTreeView,owner);
        const auto count=TreeView_GetCount(m_hwndTreeView);
        if (!handle || count+1!=old_native_count) return false;
        const auto sibling=TreeView_GetNextSibling(m_hwndTreeView,handle);
        if (!sibling || TreeView_GetNextSibling(m_hwndTreeView,sibling)) return false;
        discogger_tree::win32_version_tree native(m_hwndTreeView);
        int actual_key=-1;
        if (!native.key(handle,actual_key) || actual_key!=child_key ||
            !native.key(sibling,actual_key) || actual_key!=second_key) return false;
        if (!materialize_version_rows(row.master_ndx,owner,visible_children) || visible_children!=2 ||
            TreeView_GetChild(m_hwndTreeView,owner)!=handle || TreeView_GetCount(m_hwndTreeView)!=count)
            return false;
        // Exercise the original native display callback, not a copied implementation.
        // Windows supplies the buffer capacity in UTF-16 code units.
        {
            NMTVDISPINFO display{};
            display.hdr.hwndFrom=m_hwndTreeView;
            display.item.hItem=handle;
            display.item.lParam=child_key;
            display.item.mask=TVIF_TEXT;
            BOOL handled=FALSE;
            wchar_t text[4]={L'!',L'!',L'!',L'!'};
            display.item.pszText=text;
            display.item.cchTextMax=2;
            {
                discogger_tree::scoped_tree_access updating(g_discogs->tree_locked_mutex);
                OnReleaseTreeGetInfo(0,&display.hdr,handled);
                if (text[0] || text[1]!=L'!') return false;
            }
            text[0]=L'!';
            OnReleaseTreeGetInfo(0,&display.hdr,handled);
            if (!text[0] || text[0]==L'!' || text[1] || text[2]!=L'!' || text[3]!=L'!') return false;
            display.item.cchTextMax=1;
            text[0]=L'!';text[1]=L'!';
            OnReleaseTreeGetInfo(0,&display.hdr,handled);
            if (text[0] || text[1]!=L'!') return false;
            display.item.cchTextMax=0;
            text[0]=L'!';
            OnReleaseTreeGetInfo(0,&display.hdr,handled);
            if (text[0]!=L'!') return false;
            display.item.cchTextMax=2;
            display.item.pszText=nullptr;
            OnReleaseTreeGetInfo(0,&display.hdr,handled);
            display.item.pszText=LPSTR_TEXTCALLBACKW;
            OnReleaseTreeGetInfo(0,&display.hdr,handled);
            display.item.pszText=text;
            display.item.lParam=tail_key;
            OnReleaseTreeGetInfo(0,&display.hdr,handled);
            if (text[0] || text[1]!=L'!') return false;
        }
        // A stale positional cache identity must be rejected before insertion.
        cached->second.first.id=410098;
        const bool rejected_identity=!materialize_version_rows(row.master_ndx,owner,visible_children);
        cached->second.first.id=410099;
        if (!rejected_identity || TreeView_GetCount(m_hwndTreeView)!=count ||
            TreeView_GetChild(m_hwndTreeView,owner)!=handle) return false;
        // Negative: an older concurrent completion cannot replace the result.
        MasterRelease_ptr older = std::make_shared<MasterRelease>(master->id.get_ptr());
        older->sub_releases.append_single(std::make_shared<Release>("410100"));
        older->loaded_releases = true;
        on_expand_master_release_done(master, static_cast<int>(index), status, abort, older);
        if (master->sub_releases.get_count()!=2 || master->sub_releases[0]!=version ||
            master->sub_releases[1]!=second_version) return false;
        // Synthetic QA only: start a second partial state from the real two
        // current rows, then verify an authoritative empty completion.
        master->loaded_releases=false;
        auto empty_stage=std::make_shared<MasterRelease>(master->id.get_ptr());
        empty_stage->loaded_releases=true;
        on_expand_master_release_done(master,static_cast<int>(index),status,abort,empty_stage,false);
        return master->loaded_releases && !master->sub_releases.get_count() &&
            !cache->cache.count(child_key) && !cache->cache.count(second_key) &&
            !TreeView_GetChild(m_hwndTreeView,owner) && TreeView_GetCount(m_hwndTreeView)+2==count;
    }
    return false;
}
#endif

bool CFindReleaseTree::set_node_expanded(t_size master_id, int& state, bool build) {

	vec_iterator_t master_row;
	std::shared_ptr<vec_t>& vec_items = m_rt_cache.get_vec_ref();

	find_vec_by_master_id(*vec_items, master_id, master_row);

	if (master_row != vec_items->end()) {

		std::shared_ptr<filter_cache>& cache_ptr = m_rt_cache.get_bulk();

		int ival_expanded = state;
		cache_ptr->SetCacheFlag(master_row->first, NodeFlag::expanded, &ival_expanded);

		if (ival_expanded) {
			int ival_added = 1;
			cache_ptr->SetCacheFlag(master_row->first, NodeFlag::added, &ival_added);
		}
		return true;
	}
	else {
		state = -1;
	}
	return false;
}

// TVN_GETDISPINFO
// expanding...

LRESULT CFindReleaseTree::OnReleaseTreeExpanding(int, LPNMHDR hdr, BOOL&) {
    if (m_version_native_edit || !hdr || hdr->hwndFrom != m_hwndTreeView) return TRUE;
	const std::shared_ptr<vec_t> vec_items = m_rt_cache.get_vec();
	std::shared_ptr<filter_cache> cache_ptr = m_rt_cache.get_bulk();
    if (!vec_items || !cache_ptr) return TRUE;

	NMTREEVIEW* pNMTreeView = (NMTREEVIEW*)hdr;
	TVITEMW* pItemExpanding = &(pNMTreeView)->itemNew;
	HTREEITEM* hItemExpanding = &(pNMTreeView->itemNew.hItem);
    // Reject delayed or evicted notifications before reading cache flags.
    TVITEM live{};
    live.mask = TVIF_PARAM;
    live.hItem = *hItemExpanding;
    if (!live.hItem || !TreeView_GetItem(m_hwndTreeView, &live) ||
        live.lParam != pItemExpanding->lParam) return TRUE;

	// early leaving

	if ((pNMTreeView->action & TVE_EXPAND) != TVE_EXPAND)
	{
		vec_iterator_t master_it;
		find_vec_by_lparam(*vec_items, pItemExpanding->lParam, master_it);
		if (master_it != vec_items->end() && master_it->second == live.hItem) {
			cache_iterator_t cache_it = master_it->first;
			int ival = 0;  // * NOT EXPANDED
			cache_ptr->SetCacheFlag(cache_it, NodeFlag::expanded, &ival);
            if (m_hit == live.hItem) m_hit = nullptr;
            m_pending_version_hits.cancel(live.hItem);
		}
		return FALSE;
	}

    // A cached child row is not a completed version request. Test the model
    // and exact current native identity before inspecting display flags.
    const mounted_param master_coord(pItemExpanding->lParam);
    if (master_coord.is_master()) {
        vec_iterator_t master_it;
        find_vec_by_lparam(*vec_items, pItemExpanding->lParam, master_it);
        if (!m_dlg || !m_find_release_artist ||
            master_it == vec_items->end() || master_it->second != pItemExpanding->hItem ||
            master_coord.master_ndx >= m_find_release_artist->master_releases.get_count())
            return TRUE;
        const auto parent = cache_ptr->cache.find(pItemExpanding->lParam);
        if (parent == cache_ptr->cache.end() || master_it->first != parent ||
            parent->second.first.col_data_list.empty()) return TRUE;
        auto master_release = m_find_release_artist->master_releases[master_coord.master_ndx];
        const int master_id = get_param_id_master(master_coord);
        if (!master_release || master_id <= 0 || parent->second.first.id != master_id)
            return TRUE;
        const auto action = discogger_tree::decide_version_expand(
            master_release->loaded_releases, master_release->sub_releases.get_count()!=0,
            (m_dlg->GetSearchMode() & SearchMode::AT)!=0,
            m_version_restoring || m_async_master_publication);
        if (action == discogger_tree::version_expand_action::defer) return TRUE;
        if (action == discogger_tree::version_expand_action::request_versions) {
            // Veto this synchronous expansion until the staged callback has
            // published. Never mark added/expanded before a successful load.
            // Another explicit click can retry after failure; the existing
            // immutable request lease deduplicates clicks while in flight.
            m_pending_version_hits.remember(live.hItem,m_rt_cache.get_Version());
            const int selection_index = static_cast<int>(std::distance(vec_items->begin(), master_it));
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
            if (m_qa_version_request_count) {
                ++*m_qa_version_request_count;
                return TRUE;
            }
#endif
            m_dlg->call_expand_master_service(master_release, selection_index);
            return TRUE;
        }
        if (!m_version_restoring && !m_async_master_publication)
            m_pending_version_hits.cancel(live.hItem);
    }

	bool fix_wine = g_os_is_wine;

	if (pItemExpanding->mask & TVIF_CHILDREN || fix_wine || master_coord.is_master())
	{
		mounted_param myparam(pItemExpanding->lParam);
		auto cache_parent = cache_ptr->cache.find(pItemExpanding->lParam);
        if (cache_parent == cache_ptr->cache.end() ||
            cache_parent->second.first.col_data_list.empty()) return TRUE;

        bool cached_added = false;
		const bool children_done = cache_ptr->GetCacheFlag(cache_parent, NodeFlag::added, &cached_added);

		bool tree_children_done = false;
		bool tree_children_done_ver = cache_ptr->GetCacheFlag(cache_parent, NodeFlag::tree_created, &tree_children_done);

		if (children_done) {

			if (!tree_children_done_ver || myparam.is_master()) {
				if (myparam.is_master()) {
                    size_t visible_children=0;
                    if (!materialize_version_rows(myparam.master_ndx,pItemExpanding->hItem,visible_children))
                        return TRUE;
                    cache_ptr->SetCacheFlag(static_cast<t_size>(pItemExpanding->lParam),NodeFlag::expanded,true);
                    pItemExpanding->cChildren=static_cast<int>(visible_children);
				}
				else {

					// END EXPANDING NON MASTER
					size_t ctracks = m_rt_cache.get_level_one_vec_track_count(pItemExpanding->lParam).second;

					//todo: complete level 2 with release tracks
					pItemExpanding->cChildren = ctracks; // ? ctracks /*I_CHILDRENCALLBACK*/ : 0;
					//..
				}
			}
			else {

				//children were already available, just mark as expanded

				int ival = 1;
				cache_ptr->SetCacheFlag(cache_parent, NodeFlag::expanded, &ival);

				if (myparam.is_nmrelease()) {
					size_t ctracks = m_rt_cache.get_level_one_vec_track_count(pItemExpanding->lParam).second;
					pItemExpanding->cChildren = ctracks;
				}

				return FALSE;
			}
		}
		else {

			if (myparam.is_master()) {

				//children not done -> spawn
				//store hItem to expand after spawn

				//fix for compatibility with virtual listview

				vec_iterator_t master_it;
				find_vec_by_lparam(*vec_items, pItemExpanding->lParam, master_it);

				if (master_it == vec_items->end() || master_it->second != pItemExpanding->hItem)
					return TRUE;
                m_hit = pItemExpanding->hItem;

				int selection_index = std::distance(vec_items->begin(), master_it);

				if (master_it != vec_items->end()) {
					int ival_expanded = 1;
					cache_ptr->SetCacheFlag(master_it->first, NodeFlag::expanded, &ival_expanded);

					if (ival_expanded) {
						int ival_added = 1;
						cache_ptr->SetCacheFlag(master_it->first, NodeFlag::added, &ival_added);
					}
				}
				on_release_selected(pItemExpanding->lParam);
			}
		}
	}
	return FALSE;
}

//

// TVN_GETDISPINFO

//

LRESULT CFindReleaseTree::OnReleaseTreeGetInfo(WORD /*wNotifyCode*/, LPNMHDR hdr, BOOL& /*bHandled*/) {

	if (hdr == nullptr || hdr->hwndFrom != m_hwndTreeView || !g_discogs) return FALSE;
    if (discogger_tree::scoped_tree_access::active()) {
        auto& pending = reinterpret_cast<NMTVDISPINFO*>(hdr)->item;
        if ((pending.mask & TVIF_TEXT) && pending.pszText &&
            pending.pszText != LPSTR_TEXTCALLBACKW && pending.cchTextMax > 0)
            pending.pszText[0] = 0;
        if (pending.mask & TVIF_CHILDREN) pending.cChildren = I_CHILDRENCALLBACK;
        if (pending.mask & TVIF_IMAGE) pending.iImage = I_IMAGECALLBACK;
        if (pending.mask & TVIF_SELECTEDIMAGE) pending.iSelectedImage = I_IMAGECALLBACK;
        return FALSE;
    }
    discogger_tree::scoped_tree_access guard(g_discogs->tree_locked_mutex);
    if (!m_dispinfo_enabled || !m_rt_cache.vec_Size()) return FALSE;

	std::shared_ptr<filter_cache>& cache_ptr = m_rt_cache.get_bulk();

	NMTVDISPINFO* pDispInfo = reinterpret_cast<NMTVDISPINFO*>(hdr);
	TVITEMW* pItem = &(pDispInfo)->item;
	HTREEITEM* hItem = &(pItem->hItem);

	int lparam = pItem->lParam;
	mounted_param myparam(lparam);

    const bool text_buffer = (pItem->mask & TVIF_TEXT) && pItem->pszText &&
        pItem->pszText != LPSTR_TEXTCALLBACKW && pItem->cchTextMax > 0;
    if (!cache_ptr) return FALSE;
	// Async refresh can evict rows before pending TEXT/IMAGE/CHILDREN callbacks.
	const auto cit = cache_ptr->cache.find(lparam);
	if (cit == cache_ptr->cache.end() || cit->second.first.col_data_list.empty()) {
		if (text_buffer)
			pItem->pszText[0] = 0;
		if (pItem->mask & TVIF_IMAGE) {
			pItem->iImage = 0;
			pItem->iSelectedImage = 0;
		}
		if (pItem->mask & TVIF_CHILDREN) pItem->cChildren = 0;
		return FALSE;
	}

	std::pair<size_t, size_t>pdiscs_tracks;
	size_t ctracks = 0;
	if (myparam.is_nmrelease()) {
		pdiscs_tracks = m_rt_cache.get_level_one_vec_track_count(lparam);
		ctracks = pdiscs_tracks.second;
	}
	else if (myparam.is_release()) {
		pdiscs_tracks = m_rt_cache.get_level_two_cache_track_count(lparam);
		ctracks = pdiscs_tracks.second;
	}

	// asking for virtual children ?

	if (pItem->mask & TVIF_CHILDREN)
	{
		if (myparam.is_master()) {

			bool fix_wine = g_os_is_wine;

			//generate them for wine, otherwise leave then virtual

			if (fix_wine) {
				if (pDispInfo->item.hItem == m_hit) {

					int count = 0;
					int master_i = mounted_param(lparam).master_ndx;
					auto fit = std::find_if(cache_ptr->cache.begin(), cache_ptr->cache.end(), [=](const auto& au) {
						mounted_param thisparam = mounted_param(au.first);
						return thisparam.master_ndx == myparam.master_ndx; });

					while (fit != cache_ptr->cache.end()) {
						count++;
						fit = std::find_if(++fit, cache_ptr->cache.end(), [=](const auto& au) {
							mounted_param thisparam = mounted_param(au.first);
							return thisparam.master_ndx == myparam.master_ndx; });
					}

					pItem->cChildren = count;
				}
				else {
					pItem->cChildren = WINE_CHILDREN;
				}
			}
			else {

				pItem->cChildren = I_CHILDRENCALLBACK;
			}
		}
		else {
			// (tracks)
			pItem->cChildren = 0;
		}
	}

	if (pItem->mask & TVIF_TEXT)
	{
        if (text_buffer) {
		// The cache row and its first display column were validated above.
    TCHAR outBuffer[MAX_PATH + 1] = {};
		auto row_data = cit->second.first.col_data_list.begin();

		//node literal...
    pfc::string8 nodetext(row_data->second);
    // Keep formatted search text and cache keys independent of presentation.
    // Mark concrete editions separately from expandable master rows.
    if (m_find_release_artist && cit->second.first.id > 0 &&
        static_cast<size_t>(cit->second.first.id) <= static_cast<size_t>(INT_MAX)) {
        nodetext << (myparam.is_master() ? "  [m" : "  [r")
                 << std::to_string(cit->second.first.id).c_str() << "]";
    }

		//total tracks...
		if (ctracks) {
			if (pdiscs_tracks.first > 1) {
				nodetext << " [x" << std::to_string(pdiscs_tracks.first).c_str() << ":";
				nodetext << std::to_string(ctracks).c_str() << "]";
			}
			else {
				nodetext << " [" << std::to_string(ctracks).c_str() << "]";
			}
		}

		//to wide and transfer
    pfc::stringcvt::convert_utf8_to_wide(outBuffer, MAX_PATH,
			nodetext.get_ptr(), nodetext.get_length());

        discogger_tree::copy_display_text(pItem->pszText,
            static_cast<size_t>(pItem->cchTextMax), outBuffer,
            sizeof(outBuffer) / sizeof(outBuffer[0]));
        }
	}

	if (pItem->mask & TVIF_IMAGE) {


		int img_ndx;

		if (on_tree_display_cell_image(myparam.master_ndx, myparam.release_ndx, cit->second.first.id, cit, img_ndx)) {

			pItem->iImage = img_ndx;
			pItem->iSelectedImage = img_ndx;
		}
		else {
			pItem->iImage = I_IMAGECALLBACK;
			pItem->iSelectedImage = I_IMAGECALLBACK;
		}
	}
	return FALSE;
}

// ..

std::pair<t_size, t_size> release_tree_cache::get_level_one_vec_track_count(LPARAM lParam) {
    vec_iterator_t find_it;
    find_vec_by_lparam(*m_vec_ptr, lParam, find_it);
    if (find_it == m_vec_ptr->end() || !discogs_interface) return {0, 0};
    pfc::string8 release_id;
    release_id << std::to_string(find_it->first->second.first.id).c_str();
    const auto release = discogs_interface->get_release(encode_mr(0, release_id), false);
    return discogger_tree::count_cached_tracks(release);
}

std::pair<t_size, t_size> release_tree_cache::get_level_two_cache_track_count(LPARAM lparam) {
    const auto cache_it = m_cache_ptr->cache.find(lparam);
    if (cache_it == m_cache_ptr->cache.end() || !discogs_interface) return {0, 0};
    pfc::string8 release_id;
    release_id << std::to_string(cache_it->second.first.id).c_str();
    const auto release = discogs_interface->get_release(encode_mr(0, release_id), false);
    return discogger_tree::count_cached_tracks(release);
}

// release tree selection changed

LRESULT CFindReleaseTree::OnReleaseTreeSelChanged(int, LPNMHDR hdr, BOOL& bHandled) {

    if (!m_dispinfo_enabled || m_async_master_publication || m_version_native_edit || !hdr || hdr->hwndFrom != m_hwndTreeView)
        return FALSE;
    const std::shared_ptr<filter_cache> cache_ptr = m_rt_cache.get_bulk();
    if (!cache_ptr) return FALSE;

	LPNMTREEVIEW pnmtv = (LPNMTREEVIEW)hdr;
    if (!pnmtv->itemNew.hItem) return FALSE;
	TVITEM pItemMaster = { 0 };
	pItemMaster.mask = TVIF_CHILDREN | TVIF_PARAM;
	pItemMaster.hItem = pnmtv->itemNew.hItem;

    if (!TreeView_GetItem(m_hwndTreeView, &pItemMaster)) return FALSE;

	mounted_param myparam = mounted_param(pItemMaster.lParam);
	cache_iterator_t it = cache_ptr->cache.find(pItemMaster.lParam);

	if (it != cache_ptr->cache.end()) {

		size_t autofill_id = get_autofill_release_id(myparam, it->second.first.id);

        if (autofill_id != ~size_t(0))
            uSetWindowText(m_edit_release, std::to_string(autofill_id).c_str());
        else if (pnmtv->action == TVC_BYMOUSE || pnmtv->action == TVC_BYKEYBOARD)
            uSetWindowText(m_edit_release, "");
	}

	bHandled = FALSE;
	return 0;
}

//note:	some_id can be a master, release or nm-release
//			includes tracer checking (!master_id and release id)
size_t CFindReleaseTree::get_autofill_release_id(mounted_param myparam, size_t some_id) {
    const size_t unavailable = ~size_t(0);
    const auto parse_id = [](const pfc::string8& raw) -> size_t {
        unsigned long parsed = 0;
        return discogger_search::parse_positive_discogs_id(raw.get_ptr(), parsed) ?
            static_cast<size_t>(parsed) : ~size_t(0);
    };

    // Coordinates alone do not prove identity after an artist/cache rebuild.
    // The caller's cached ID must still identify the actual current row.
    if (!myparam.is_master()) {
        const size_t current_id = parse_id(get_param_id(myparam));
        return current_id != unavailable && current_id == some_id ?
            current_id : unavailable;
    }
    if (!m_find_release_artist ||
        myparam.master_ndx >= m_find_release_artist->master_releases.get_count())
        return unavailable;
    const MasterRelease_ptr master = m_find_release_artist->master_releases[myparam.master_ndx];
    if (!master) return unavailable;
    const size_t current_master = parse_id(master->id);
    if (current_master == unavailable || current_master != some_id)
        return unavailable;

    const size_t main_id = parse_id(master->main_release_id);
    const bool valid_tracer = m_idtracer_p && m_idtracer_p->has_release() &&
        m_idtracer_p->release_id > 0 &&
        m_idtracer_p->release_id <= static_cast<size_t>(INT_MAX);
    // Preserve an explicit exact master/release lookup, after row identity.
    if (valid_tracer && m_idtracer_p->has_master() &&
        m_idtracer_p->master_id == current_master)
        return m_idtracer_p->release_id;

    if (valid_tracer && !m_idtracer_p->has_master()) {
        for (size_t j = 0; j < master->sub_releases.get_count(); ++j) {
            const auto& child = master->sub_releases[j];
            if (child && parse_id(child->id) == m_idtracer_p->release_id)
                return m_idtracer_p->release_id;
        }
    }
    return main_id;
}

size_t CFindReleaseTree::test_getselected(TVITEM& out) {
    if (m_version_native_edit) return ~size_t{0};
    if (HTREEITEM selected = TreeView_GetSelection(m_hwndTreeView)) {
        TVITEM item = {};
        item.mask = TVIF_PARAM;
        item.hItem = selected;
        // A failed TVM_GETITEM must never be interpreted as node zero.
        if (!TreeView_GetItem(m_hwndTreeView, &item) || item.lParam == -1)
            return ~size_t{0};
        out = item;
        return static_cast<size_t>(item.lParam);
    }
    return ~size_t{0};
}

size_t CFindReleaseTree::test_getatcursor(CPoint screen_pos, TVITEM& out, bool require_item_body) {
    if (m_version_native_edit) return ~size_t{0};
    TVHITTESTINFO hit_info = {};
    hit_info.pt = screen_pos;
    if (!::ScreenToClient(m_hwndTreeView, &hit_info.pt))
        return ~size_t{0};

    const HTREEITEM hit = TreeView_HitTest(m_hwndTreeView, &hit_info);
    if (!hit || (require_item_body && !(hit_info.flags & TVHT_ONITEM)))
        return ~size_t{0};

    TVITEM item = {};
    item.mask = TVIF_PARAM;
    item.hItem = hit;
    // Stale rows can disappear during a redraw; never use the zero-initialized
    // LPARAM as an apparently valid release when TVM_GETITEM fails.
    if (!TreeView_GetItem(m_hwndTreeView, &item) || item.lParam == -1)
        return ~size_t{0};
    out = item;
    return static_cast<size_t>(item.lParam);
}


void CFindReleaseTree::hit_test_release_proceed() {
    TVITEM item = {};
    POINT cursor = {};
    if (!::GetCursorPos(&cursor))
        return;
    const size_t lparam = test_getatcursor(cursor, item, true);
    if (lparam == ~size_t{0})
        return;

    mounted_param release_node(static_cast<LPARAM>(lparam));
    if (!release_node.is_master()) {
        const pfc::string8 release_id = get_param_id(release_node);
        if (release_id.get_length())
            m_dlg->trigger_release(release_id);
    }
}

// default action for release tree items

void CFindReleaseTree::vkreturn_test_master_expand_release() {

	TVITEM tvitem = { 0 };
	size_t lparam = test_getselected(tvitem);

	if (lparam != ~0) {

		mounted_param myparam(lparam);

		if (!myparam.is_master()) {

			pfc::string8 release_id = get_param_id(myparam);
            // A stale tree node is not a valid release to open.
            if (release_id.get_length())
                m_dlg->trigger_release(release_id);
		}
		else {

			HTREEITEM hsel = TreeView_GetSelection(m_hwndTreeView);
			if (!hsel) return;
			TVITEM tvi = {};
			tvi.hItem = hsel;
			tvi.mask = TVIF_STATE;
			tvi.stateMask = TVIS_EXPANDED;
			if (!TreeView_GetItem(m_hwndTreeView, &tvi)) return;
			if ((tvi.state & TVIS_EXPANDED) == TVIS_EXPANDED) {
				TreeView_Expand(m_hwndTreeView, hsel, TVE_COLLAPSE);
			}
			else {
				TreeView_Expand(m_hwndTreeView, hsel, TVE_EXPAND); //TVE_TOGGLE
			}

		}
	}
	return;
}

// double click on release proceeds to match tracks

LRESULT CFindReleaseTree::OnReleaseTreeDoubleClickRelease(int, LPNMHDR hdr, BOOL& bHandled) {
	if (!hdr || hdr->hwndFrom != m_hwndTreeView || !m_dispinfo_enabled) return 0;

	hit_test_release_proceed();
	return 0;
}

// context menu

LRESULT CFindReleaseTree::OnContextMenu(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled) {
    if (m_version_native_edit) return FALSE;
	bHandled = FALSE; 

	HWND hwndCtrl = (HWND)wParam;

	if (hwndCtrl != m_hwndTreeView) return FALSE;

	CPoint screen_position;
	bool vkapps = lParam == -1;

	if (vkapps)
	{
		::GetCursorPos(&screen_position);
	}
	else {
		screen_position = CPoint(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
	}

	TVITEM tviSelection = { 0 };
	TVITEM tviCursor = { 0 };

	size_t param_selection = test_getselected(tviSelection);
	size_t param_cursor = test_getatcursor(screen_position, tviCursor);
	if (param_selection  == ~0) {
		//second bug: no prev selection (right click as first tree event)
		if (vkapps && param_cursor == ~0) {

			// forward to context menu (empty selection)

			CRect rc;
			::GetWindowRect(hwndCtrl, &rc);
			screen_position = rc.CenterPoint();
			context_menu(~0, screen_position);
			return FALSE;
		}
		else
		{
			// needs selection
			m_post_selection_param = param_cursor;
		}
	}
	size_t the_param = ~0;

	if (vkapps) {
		the_param = param_selection;
	}
	else {

		//first bug: right click on unselected node

		if (param_cursor != ~0 && param_cursor != param_selection) {
			the_param = param_cursor;
			m_post_selection_param = param_cursor;
			TreeView_SelectItem(m_hwndTreeView, tviCursor.hItem);
		}
		else {
			the_param = param_selection;
		}
	}

	context_menu(the_param, screen_position);

	bHandled = TRUE;
	return FALSE;
}

void CFindReleaseTree::context_menu(size_t param_mr, POINT screen_pos) {

    mounted_param myparam(param_mr);
    // Popup menus are modal: an artist refresh or another UI action may
    // evict the currently displayed tree nodes while this menu is open.
    // Capture a checked, shared ownership snapshot before offering any
    // release-specific command, then use only these snapshot values.
    Artist_ptr artist_snapshot = m_find_release_artist;
    MasterRelease_ptr master_snapshot;
    Release_ptr release_snapshot;
    if (artist_snapshot && (myparam.is_master() || myparam.is_release()) &&
        myparam.master_ndx < artist_snapshot->master_releases.get_count()) {
        master_snapshot = artist_snapshot->master_releases[myparam.master_ndx];
    }
    if (master_snapshot && myparam.is_release() &&
        myparam.release_ndx < master_snapshot->sub_releases.get_count()) {
        release_snapshot = master_snapshot->sub_releases[myparam.release_ndx];
    } else if (artist_snapshot && myparam.is_nmrelease() &&
               myparam.release_ndx < artist_snapshot->releases.get_count()) {
        release_snapshot = artist_snapshot->releases[myparam.release_ndx];
    }
    const bool empty_sel = !(myparam.is_master() && master_snapshot) &&
                           !release_snapshot;
    pfc::string8 context_id;
    pfc::string8 context_title;
    if (!empty_sel) {
        if (myparam.is_master()) {
            context_id = master_snapshot->id;
            context_title = master_snapshot->title;
        } else {
            context_id = release_snapshot->id;
            context_title = release_snapshot->title;
        }
    }
    const pfc::string8 artist_id = artist_snapshot ? artist_snapshot->id : pfc::string8();


	pfc::string8 sourcepage = myparam.brelease ? "Web &release page" : "Web mas&ter release page";
	pfc::string8 copytitle = "Copy t&itle";
	pfc::string8 copyrow = "&Copy";
	pfc::string8 delReleaseCache = "&Delete release cache";
	pfc::string8 filterversions = "&filter loaded versions";
	pfc::string8 clearfilter = "C&lear filter";
	pfc::string8 mainrole = "&main role";
	try {

		enum { ID_CMD_NEXT = 1, ID_VIEW_PAGE, ID_CLP_COPY_TITLE, ID_CLP_COPY_ROW, ID_DLG_CLEAR_REL_CACHE, ID_DLG_CLEAR_FILTER, ID_DLG_FILTER_TOGGLE,  ID_DLG_MAIN_ROLE_TOGGLE };
		HMENU menu = CreatePopupMenu();

		foo_conf cfg = m_dlg->config();

		bool enabled_versions = cfg.find_release_filter_flag & FilterFlag::Versions;
		bool rolemainAT = m_dlg->m_query_mode & SearchMode::AT || m_dlg->m_query_mode & SearchMode::VA;
		bool enabled_rolemain = !rolemainAT && (cfg.find_release_filter_flag & FilterFlag::RoleMain);
		bool enabled_filter = uGetDlgItemText(m_dlg->m_hWnd, IDC_EDIT_FILTER).get_length();

        const pfc::string8 release_id = !empty_sel && !myparam.is_master()
            ? context_id : pfc::string8();

		bool boffExists = false;
		if (release_id.get_length()) {
			pfc::string8 parent_path = ol::get_offline_path(artist_id, ol::GetFrom::Release, release_id, true);
			std::filesystem::path os_path = std::filesystem::u8path(parent_path.c_str());
			boffExists = fs::exists(os_path);
		}

		uAppendMenu(menu, MF_STRING, ID_CMD_NEXT, "&Next");
		uAppendMenu(menu, MF_SEPARATOR, 0, 0);

		if (!empty_sel) {

			uAppendMenu(menu, MF_STRING, ID_CLP_COPY_ROW, copyrow);
			uAppendMenu(menu, MF_STRING, ID_CLP_COPY_TITLE, copytitle);
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		}

		uAppendMenu(menu, MF_STRING | (enabled_versions ? MF_CHECKED: 0), ID_DLG_FILTER_TOGGLE, filterversions);
		uAppendMenu(menu, MF_STRING | (rolemainAT ? MF_DISABLED | MF_GRAYED : 0) |(enabled_rolemain ?  MF_CHECKED : 0), ID_DLG_MAIN_ROLE_TOGGLE, mainrole);
		uAppendMenu(menu, MF_SEPARATOR, 0, 0);

		if (boffExists && !empty_sel && release_id.get_length()) {

			uAppendMenu(menu, MF_STRING, ID_DLG_CLEAR_REL_CACHE, delReleaseCache);
			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
		}
		uAppendMenu(menu, MF_STRING | (enabled_filter ? 0 : MF_DISABLED | MF_GRAYED), ID_DLG_CLEAR_FILTER, clearfilter);

		if (!empty_sel) {

			uAppendMenu(menu, MF_SEPARATOR, 0, 0);
			uAppendMenu(menu, MF_STRING, ID_VIEW_PAGE, sourcepage);
		}

		int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD,
			screen_pos.x, screen_pos.y, 0, core_api::get_main_window(), 0);
		DestroyMenu(menu);

		switch (cmd)
		{
		case ID_CMD_NEXT: {
			CFindReleaseDialog* dlg = (CFindReleaseDialog*)m_dlg;
			BOOL bDummy;
			dlg->OnButtonNext(0, 0, NULL, bDummy);
			break;
		}
        case ID_VIEW_PAGE: {
            if (empty_sel || !context_id.get_length()) break;
            pfc::string8 url;
            url << (myparam.is_master() ? "https://www.discogs.com/master/" :
                                          "https://www.discogs.com/release/");
            url << context_id;
            display_url(url);
            break;
        }
        case ID_CLP_COPY_TITLE:
        {
            if (empty_sel) break;
            pfc::string8 buffer = context_title;
            if (buffer.get_length()) {

				ClipboardHelper::OpenScope scope;
				scope.Open(core_api::get_main_window());
				ClipboardHelper::SetString(trim(buffer).get_ptr());
				scope.Close();
			}
			break;
		}
		case ID_CLP_COPY_ROW:
		{
			pfc::string8 buffer;
			row_col_data rcd_out;
            if (empty_sel ||
                !m_rt_cache.get_cached_find_release_node(myparam.lparam(), buffer, rcd_out))
                break;
			ClipboardHelper::OpenScope scope;
			scope.Open(core_api::get_main_window());
			ClipboardHelper::SetString(trim(buffer).get_ptr());
			scope.Close();

			break;
		}
		case ID_DLG_CLEAR_FILTER:
		{
			uSetDlgItemText(m_dlg->m_hWnd, IDC_EDIT_FILTER, "");
			break;
		}
		case ID_DLG_CLEAR_REL_CACHE:
		{
			if (!empty_sel && artist_id.get_length() && release_id.get_length())
                discogs_interface->delete_artist_cache(artist_id, release_id);
			break;
		}
		case ID_DLG_FILTER_TOGGLE:
		{
			bool checked = IsDlgButtonChecked(m_dlg->m_hWnd, IDC_CHK_FIND_RELEASE_FILTER_VERS) == BST_CHECKED;

			uButton_SetCheck(m_dlg->m_hWnd, IDC_CHK_FIND_RELEASE_FILTER_VERS, !checked);
			::SendMessage(m_dlg->m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_CHK_FIND_RELEASE_FILTER_VERS, BN_CLICKED), 0);

			break;
		}
		case ID_DLG_MAIN_ROLE_TOGGLE:
		{

			bool checked = IsDlgButtonChecked(m_dlg->m_hWnd, IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN) == BST_CHECKED;

			uButton_SetCheck(m_dlg->m_hWnd, IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN, !checked);
			::SendMessage(m_dlg->m_hWnd, WM_COMMAND, MAKEWPARAM(IDC_CHK_FIND_RELEASE_FILTER_ROLEMAIN, BN_CLICKED), 0);

			break;
		}
		}
	}
	catch (...) {}

}

//public serves find-rel dlg

const Artist_ptr CFindReleaseTree::Get_Artist() { return get_artist(); }

size_t CFindReleaseTree::Get_Artist_List_Position() {
	size_t res;
	res = m_find_release_artist ? m_find_release_artist->search_role_list_pos : pfc_infinite;
	return res;
}

size_t CFindReleaseTree::Get_Size() {
	size_t res;
	res = m_rt_cache.bulk_Size();
	return res;
}

void CFindReleaseTree::OnInitExpand(int lparam) {

	HTREEITEM w = TreeView_GetFirstVisible(m_hwndTreeView);
	while (w) {
		TVITEM tvitem = { 0 };
		tvitem.mask = TVIF_PARAM;
		tvitem.hItem = w;
		if (TreeView_GetItem(m_hwndTreeView, &tvitem) && tvitem.lParam == lparam) {
            discogger_tree::scoped_version_restore restoring(m_version_restoring);
			TreeView_Expand(m_hwndTreeView, tvitem.hItem, TVM_EXPAND);
			break;
		}

		w = TreeView_GetNextSibling(m_hwndTreeView, w);
	}
}
