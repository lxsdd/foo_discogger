#include "stdafx.h"
#include "tests/native_stage_timings.h"
#include "discogger_search_fallback.h"
#include "discogger_release_id.h"
#include "discogger_search_transaction.h"
#include "discogger_collection_transaction.h"
#include "discogger_preview_restore.h"
#include "discogger_artist_search_pages.h"
#include <array>
#include <unordered_set>
#include "http_status_util.h"
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
#include "tests/runner-live-search-telemetry.h"
#endif
#include <fstream>
#include "discogger_cache_pages.h"
#include <cstdlib>

#include "pfc/other.h"
#include "discogs_interface.h"
#include "exception.h"
#include "utils.h"
#include "conf.h"

namespace ol = Offline;

// Provider master IDs must be validated before any cache lookup or creation.
// Never let atoi/atol turn malformed/overflow identities into key 0.
static unsigned long require_discogs_master_id(const pfc::string8& raw) {
    unsigned long numeric = 0;
    if (!discogger_search::parse_positive_discogs_id(raw.c_str(), numeric))
        throw foo_discogs_exception("Invalid Discogs master identity; cache unchanged.");
    return numeric;
}

static int require_discogs_cache_artist_id(const pfc::string8& raw) {
    if (!raw.get_length() || raw.equals("0")) return 0; // global master lookup
    unsigned long numeric = 0;
    if (!discogger_search::parse_positive_discogs_id(raw.c_str(), numeric))
        throw foo_discogs_exception("Invalid Discogs artist identity; cache unchanged.");
    return static_cast<int>(numeric);
}

Release_ptr DiscogsInterface::get_release(const size_t lkey, bool bypass_is_cache, bool bypass) {

	pfc::string8 release_id = std::to_string(decode_mr(lkey).second).c_str();
	assert_release_id_not_deleted(release_id);

	Release_ptr release = bypass_is_cache && bypass ? nullptr : get_release_from_cache(lkey);

	if (!release) {

		std::pair<int, unsigned long> dec = decode_mr(lkey);
		release = std::make_shared<Release>(release_id);

		if (!(bypass_is_cache && bypass)) {
			add_release_to_cache(lkey, release);
		}
	}
	return release;
}

Release_ptr DiscogsInterface::get_release(const size_t lkey, threaded_process_status& p_status, abort_callback& p_abort, bool bypass_cache, bool throw_all) {
	//todo: used by depricate codes (ej. bulk updates), 
	const pfc::string8 dummy_offline_artist_id;
	return get_release(lkey, dummy_offline_artist_id, p_status, p_abort, bypass_cache, throw_all);
}

Release_ptr DiscogsInterface::get_release(const size_t lkey, const pfc::string8 &offline_artist_id, threaded_process_status &p_status, abort_callback &p_abort, bool bypass_cache, bool throw_all) {

	pfc::string8 release_id = std::to_string(decode_mr(lkey).second).c_str();
	assert_release_id_not_deleted(release_id);

	Release_ptr release = bypass_cache ? nullptr : get_release_from_cache(lkey);

	if (!release) {
		release = std::make_shared<Release>(release_id);
		if (!bypass_cache) {
			add_release_to_cache(lkey, release);
		}
	}

	std::lock_guard<std::mutex> ul(cache_releases->modify_mutex);
	if (!release->loaded) {
		try {
			release->load(p_status, p_abort, throw_all, offline_artist_id /*, nullptr*/);
		}
		catch (http_404_exception) {
			add_deleted_release_id(release_id);
			throw;
		}
	}
	return release;
}
MasterRelease_ptr DiscogsInterface::get_master_release(const size_t lkey, bool bypass_cache) {

	MasterRelease_ptr master = bypass_cache ? nullptr : get_master_release_from_cache(lkey);

	if (!master) {

		auto decoded_mr = decode_mr(lkey);
		pfc::string8 strlkey_master = std::to_string(decoded_mr.second).c_str();

		master = std::make_shared<MasterRelease>(strlkey_master);
		if (!bypass_cache) {
			add_master_release_to_cache(lkey, master);
		}
	}
	return master;
}

MasterRelease_ptr DiscogsInterface::get_master_release(const pfc::string8& master_id, const pfc::string8& artist_id, bool bypass_cache) {

	const unsigned long numeric_master = require_discogs_master_id(master_id);
	const int numeric_artist = require_discogs_cache_artist_id(artist_id);
	size_t lkey = encode_mr(numeric_artist, numeric_master);

	MasterRelease_ptr master = bypass_cache ? nullptr : get_master_release_from_cache(lkey);

	if (!master) {
		master = std::make_shared<MasterRelease>(
			std::to_string(require_discogs_master_id(master_id)).c_str());
		if (!bypass_cache) {
			add_master_release_to_cache(lkey, master);
		}
	}
	return master;
}

MasterRelease_ptr DiscogsInterface::get_master_release(const pfc::string8& master_id, bool bypass_cache) {

	size_t lkey = encode_mr(0, require_discogs_master_id(master_id));

	MasterRelease_ptr master = bypass_cache ? nullptr : get_master_release_from_cache(lkey);

	if (!master) {
		master = std::make_shared<MasterRelease>(
			std::to_string(require_discogs_master_id(master_id)).c_str());
		if (!bypass_cache) {
			add_master_release_to_cache(lkey, master);
		}
	}
	return master;
}

MasterRelease_ptr DiscogsInterface::get_master_release(const pfc::string8 &master_id, threaded_process_status &p_status, abort_callback &p_abort, bool bypass_cache, bool throw_all) {

	size_t lkey = encode_mr(0, require_discogs_master_id(master_id));

	MasterRelease_ptr master = bypass_cache ? nullptr : get_master_release_from_cache(lkey);
	if (!master) {
		master = std::make_shared<MasterRelease>(
			std::to_string(require_discogs_master_id(master_id)).c_str());
		if (!bypass_cache) {
			add_master_release_to_cache(lkey, master);
		}
	}

	if (!master->loaded) {
		try {
			master->load(p_status, p_abort, throw_all);
		}
		catch (http_404_exception) {
			throw;
		}
	}
	return master;
}

Artist_ptr DiscogsInterface::get_artist(const pfc::string8 &artist_id, bool bypass_cache) {

	Artist_ptr artist = bypass_cache ? nullptr : get_artist_from_cache(artist_id);

	if (!artist) {
		artist = std::make_shared<Artist>(artist_id);
		if (!bypass_cache) {
			add_artist_to_cache(artist);
		}
	}
	return artist;
}

Artist_ptr DiscogsInterface::get_artist(const pfc::string8 &artist_id, bool _load_releases, threaded_process_status &p_status, abort_callback &p_abort, bool bypass_cache, bool throw_all, bool throw_404, bool mem_only) {

	Artist_ptr artist = bypass_cache ? nullptr : get_artist_from_cache(artist_id);

	if (!artist) {
		artist = std::make_shared<Artist>(artist_id);
		if (!bypass_cache) {
			add_artist_to_cache(artist);
		}
	}

	if (!artist->loaded) {
		try {
			if (mem_only) {
				artist->load_mem_only(p_status, p_abort, throw_all);
			}
			else {
				artist->load(p_status, p_abort, throw_all);
			}
		}
		catch (http_404_exception) {
			if (throw_404)
				throw;
			else {
				artist->profile = "404";
				return artist;
			}
		}
	}

	if (_load_releases) {
		artist->load_releases(p_status, p_abort, false, nullptr);
	}
	return artist;
}

void DiscogsInterface::search_artist(const pfc::string8 &query, pfc::array_t<Artist_ptr> &exact_matches, pfc::array_t<Artist_ptr> &other_matches, threaded_process_status &p_status, abort_callback &p_abort) {
    // A bounded artist-name preview can search later Discogs pages when
    // page one contains only irrelevant names. No tag or artist ID is approved.
    // Validate every complete page before exposing any candidate.
    // Never issue broad provider requests for blank artist names.
    if (discogger_search::trim_copy(query.c_str()).empty()) {
        p_abort.check();
        pfc::array_t<Artist_ptr> empty_exact, empty_other;
        exact_matches = std::move(empty_exact);
        other_matches = std::move(empty_other);
        return;
    }
    pfc::string8 params;
    params << "type=artist&q=" << urlEscape(query) << "&per_page=100";
    const pfc::string8 stripped_query = strip_artist_name(query);
    const auto prepared_query = discogger_search::prepare_artist_search_query(
        query.c_str(), stripped_query.c_str());
    std::vector<discogger_search::artist_search_hit> candidates;
    std::unordered_set<std::string> seen_ids;
    size_t first_pages = 0, first_per_page = 0, first_items = 0;
    bool exact_name_found = false;
    for (size_t page = 1; page <= discogger_search::max_artist_search_pages; ++page) {
        p_abort.check();
        pfc::string8 status("Searching Discogs artist names, page ");
        status << page << "/" << (first_pages ? first_pages : 1);
        p_status.set_item(status);
        pfc::string8 page_params;
        page_params << params << "&page=" << page;
        pfc::string8 json;
        fetcher->fetch_search_html("https://api.discogs.com/database/search", page_params, json, p_abort);
        JSONParser jp(json);
        const size_t returned_page = jp.get_object_int("pagination", "page");
        const size_t returned_pages = jp.get_object_int("pagination", "pages");
        const size_t per_page = jp.get_object_int("pagination", "per_page");
        const size_t items = jp.get_object_int("pagination", "items");
        if (!discogger_cache::valid_online_page(page, returned_page, returned_pages,
                per_page, items, first_pages, first_per_page, first_items))
            throw foo_discogs_exception("Artist search pagination changed; refine and retry.");
        const json_t* rows = json_object_get(jp.root, "results");
        if (!json_is_array(rows) || !discogger_cache::valid_online_payload_count(
                page, returned_pages, per_page, items, json_array_size(rows)))
            throw foo_discogs_exception("Artist search returned an incomplete page; refine and retry.");
        if (page == 1) {
            first_pages = returned_pages;
            first_per_page = per_page;
            first_items = items;
        }
        for (size_t index = 0; index < json_array_size(rows); ++index) {
            p_abort.check();
            json_t* row = json_array_get(rows, index);
            if (!json_is_object(row))
                throw foo_discogs_exception("Artist search returned a malformed row; retaining prior results.");
            const pfc::string8 id = JSONAttributeString(row, "id");
            const pfc::string8 title = JSONAttributeString(row, "title");
            const pfc::string8 stripped_title = strip_artist_name(title);
            if (discogger_search::stage_ranked_artist_search_hit(
                    candidates, seen_ids, prepared_query,
                    id.c_str(), title.c_str(), stripped_title.c_str()))
                exact_name_found = true;
        }
        if (!discogger_search::continue_artist_search(page, returned_pages, exact_name_found)) {
            if (page < returned_pages && !exact_name_found)
                p_status.set_item("Artist search limited to five pages; refine the artist name.");
            break;
        }
    }
    p_abort.check();

    // Rank the entire bounded scan before applying the existing MAX_ARTISTS
    // display cap. An exact name on a later page beats page-one noise.
    pfc::array_t<Artist_ptr> staged_exact, staged_other;
    if (!discogger_search::visit_ranked_artist_search_hits(candidates, MAX_ARTISTS,
            [&](const discogger_search::artist_search_hit& hit) {
                p_abort.check();
                // Search-only projections never mutate canonical artist caches.
                Artist_ptr artist = std::make_shared<Artist>(hit.id.c_str());
                artist->name = hit.title.c_str();
                if (hit.rank == 0) staged_exact.append_single(std::move(artist));
                else staged_other.append_single(std::move(artist));
            }))
        throw foo_discogs_exception("Invalid staged artist rank; retaining prior results.");
    p_abort.check();
    exact_matches = std::move(staged_exact);
    other_matches = std::move(staged_other);
}

void DiscogsInterface::process_amt_parsed_fake_artist(Artist_ptr fakeArtist, parse_amt_info& pai, bool load_master_preview, bool load_release_preview,
	std::pair<size_t, size_t>& va_res_cap, std::pair<size_t, size_t>& va_done_cap,
    discogger_search::preview_load_budget& preview_budget,
    threaded_process_status& p_status, abort_callback& p_abort) {

	size_t ctraffic = 0;

	const std::string query_artist = pai.qdm_search_query.at("artist=").first;

	va_res_cap.first = fakeArtist->master_releases.get_count();
	va_res_cap.second = fakeArtist->releases.get_count();

	Artist_ptr ukArtist;
	Artist_ptr ukmArtist;

	ukArtist = std::make_shared<Artist>(search_query::k_uk_id);
	ukmArtist = std::make_shared<Artist>(search_query::k_ukm_id);

	ukArtist->name = search_query::k_uk_artist_name;
	ukmArtist->name = search_query::k_ukm_artist_name;
	ukArtist->loaded = true;
	ukArtist->loaded_preview = true;
	ukArtist->loaded_releases = false;
	ukmArtist->loaded = true;
	ukmArtist->loaded_preview = true;
	ukmArtist->loaded_releases = false;

    const auto load_required_artist_profile = [&](const Artist_ptr& artist) {
        if (artist->loaded) return;
        try {
            // Keep the original typed HTTP error, not a string-wrapped
            // provider exception that obscures authorization/rate limits.
            artist->load_mem_only(p_status, p_abort, true);
            p_abort.check();
            if (!artist->loaded)
                throw foo_discogs_exception("Artist profile did not finish loading.");
        } catch (const exception_aborted&) {
            throw;
        } catch (const http_exception& ex) {
            p_abort.check();
            // Retain the numeric status for optional discovery containment,
            // but never forward raw provider text or signed request details.
            throw http_exception(ex.get_status(),
                discogger_net::discogs_search_http_error_message(ex.get_status()));
        } catch (const foo_discogs_exception&) {
            p_abort.check();
            throw foo_discogs_exception(
                "Discogs artist profile unavailable; search incomplete. Retry the search.");
        }
    };

	for (MasterRelease_ptr mr : fakeArtist->master_releases) {
        if (!mr || !discogger_search::valid_release_id(mr->id.c_str())) continue;

        p_abort.check();
        if (load_master_preview) {
            --va_res_cap.first;
            ++va_done_cap.first; // processed row, independently of loader success
            try {
                preview_budget.try_load(true, mr->id.c_str(), [&] {
                    pfc::string8 msg(PFC_string_formatter() << "loading master preview " << mr->id << "...");
                    p_status.set_item(msg);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
                    discogger_live_search_qa::preview_attempts.fetch_add(1);
#endif
                    mr->load_preview(p_status, p_abort, false);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
                    discogger_live_search_qa::preview_successes.fetch_add(1);
#endif
                });
            } catch (const foo_discogs_exception& ex) {
                const pfc::string8 message(ex.what());
                if (message.find_first("500") == ~0 && message.find_first("404") == ~0)
                    throw;
                log_msg(PFC_string_formatter() << "E500/E404 Master: " << mr->title);
            }
        }

		if (mr->artists.get_count()) {

			for (ReleaseArtist_ptr a : mr->artists) {
                if (!a || !discogger_search::valid_release_id(a->id.c_str())) continue;
                const std::string canonical_artist_id =
                    discogger_search::canonical_release_id(a->id.c_str());

				bool b_add_new_artist = true;
				bool bexact_name = pfc::stringLite::g_equalsCaseInsensitive(a->name, query_artist.c_str());

				Artist_ptr tmpArtist;

				if (bexact_name) {
					if (pai.exact_matches.get_count()) {
						Artist_ptr last_exact = pai.exact_matches[pai.exact_matches.get_count() - 1];
						b_add_new_artist = !discogger_search::same_positive_discogs_id(last_exact->id.c_str(), a->id.c_str());
						if (!b_add_new_artist) {
							tmpArtist = last_exact;
						}
					}
				}
				else {
					if (pai.other_matches.get_count()) {
						Artist_ptr last_other = pai.other_matches[pai.other_matches.get_count() - 1];
						b_add_new_artist = !discogger_search::same_positive_discogs_id(last_other->id.c_str(), a->id.c_str());
						if (!b_add_new_artist) {
							tmpArtist = last_other;
						}
					}
				}

				if (b_add_new_artist) {

					auto find_art = pai.map_artists.find(canonical_artist_id);
					b_add_new_artist = find_art == pai.map_artists.end();

					if (b_add_new_artist) {
						tmpArtist = std::make_shared<Artist>(canonical_artist_id.c_str());
						pai.map_artists.emplace(canonical_artist_id, tmpArtist);
					}
					else {
						tmpArtist = find_art->second;
					}
				}

				bool mr_found = false;

				for (MasterRelease_ptr wm : tmpArtist->master_releases) {
					if ((mr_found = wm->id.equals(mr->id))) {
						break;
					}
				}
				if (!mr_found) {
					tmpArtist->master_releases.add_item(mr);
					tmpArtist->search_order_master.add_item(true);
				}

                // Discovery has already identified this candidate. An
                // enrichment failure must not silently erase it and publish
                // a successful but incomplete original search.
                load_required_artist_profile(tmpArtist);

				a->full_artist = tmpArtist;

				unsigned long ca = 0, ci = 0;
                if (discogger_search::parse_preview_cache_ids(
                        tmpArtist->id.c_str(), mr->id.c_str(), false, ca, ci))
                    add_master_release_to_cache(encode_mr(static_cast<int>(ca), ci), mr);

				if (b_add_new_artist) {
					if (bexact_name) {
						pai.exact_matches.add_item(std::move(tmpArtist));
					}
					else {
						pai.other_matches.add_item(std::move(tmpArtist));
					}
				}
			} //walk master releases artists
		}
		else {

			Artist_ptr no_checkArtist;
			no_checkArtist = ukmArtist;
			bool b_add_new_artist = true;
			bool bexact_name = false;
			std::map<std::string, Artist_ptr>::iterator it;
			it = pai.map_artists.find(no_checkArtist->id.c_str());
			b_add_new_artist = it == pai.map_artists.end();

			if (b_add_new_artist) {
				pai.map_artists.emplace(no_checkArtist->id, no_checkArtist);
			}
			else {
				no_checkArtist = it->second;
			}
			no_checkArtist->master_releases.add_item(mr);
			no_checkArtist->search_order_master.add_item(true);

				unsigned long ca = 0, ci = 0;
            if (discogger_search::parse_preview_cache_ids(
                    no_checkArtist->id.c_str(), mr->id.c_str(), true, ca, ci))
                add_master_release_to_cache(encode_mr(static_cast<int>(ca), ci), mr);
			if (b_add_new_artist) {
				if (bexact_name) {
					pai.exact_matches.add_item(std::move(no_checkArtist));
				}
				else {
					pai.other_matches.add_item(std::move(no_checkArtist));
				}
			}
		}
	}

	//non master releases

	ctraffic = 0;

	for (Release_ptr r : fakeArtist->releases) {
        if (!r || !discogger_search::valid_release_id(r->id.c_str())) continue;

        p_abort.check();
		bool has_master = false;
        if (!discogger_search::parse_master_link(r->master_id.c_str(), has_master) ||
            has_master) {

			--va_res_cap.second;
			continue;
		}

        bool standalone_preview_loaded = false;
        if (load_release_preview) {
            --va_res_cap.second;
            ++va_done_cap.second; // processed row, not request budget
            try {
                if (!r->artists.get_count()) {
                    standalone_preview_loaded = preview_budget.try_load(false, r->id.c_str(), [&] {
                        pfc::string8 msg(PFC_string_formatter() << "loading non-master release " << r->id << "...");
                        p_status.set_item(msg);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
                        discogger_live_search_qa::preview_attempts.fetch_add(1);
#endif
                        discogger_preview::refresh_search_preview_title(r->title, [&] {
                            r->load_preview(p_status, p_abort, false);
                        });
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
                        discogger_live_search_qa::preview_successes.fetch_add(1);
#endif
                    });
                } else {
                    preview_budget.skip(false); // already has parsed credits
                }
            } catch (const foo_discogs_exception& ex) {
                const pfc::string8 message(ex.what());
                if (message.find_first("500") == ~0 && message.find_first("404") == ~0)
                    throw;
                log_msg(PFC_string_formatter() << "E500/E404 r: " << r->title);
                continue; // retain existing failure handling; F006 is separate
            }
        }

		if (r->artists.get_count()) {

			//cached releases have artists...

			for (ReleaseArtist_ptr a : r->artists) {
                if (!a || !discogger_search::valid_release_id(a->id.c_str())) continue;
                const std::string canonical_artist_id =
                    discogger_search::canonical_release_id(a->id.c_str());

				bool b_add_new_artist = true;
				bool bexact_name = pfc::stringLite::g_equalsCaseInsensitive(a->name, query_artist.c_str());

				Artist_ptr tmpArtist;

				std::map<std::string, Artist_ptr>::iterator it;
				it = pai.map_artists.find(canonical_artist_id);

				b_add_new_artist = it == pai.map_artists.end();

				if (b_add_new_artist) {
					tmpArtist = std::make_shared<Artist>(canonical_artist_id.c_str());
					pai.map_artists.emplace(canonical_artist_id, tmpArtist);
				}
				else {
					tmpArtist = it->second;
				}

				bool r_found = false;
				for (Release_ptr wr: tmpArtist->releases) {
					if (r_found = wr->id.equals(r->id)) {
						break;
					}
				}
				if (!r_found) {
				
					tmpArtist->releases.add_item(r);
					tmpArtist->search_order_master.add_item(false);
				}

                // Discovery has already identified this candidate. An
                // enrichment failure must not silently erase it and publish
                // a successful but incomplete original search.
                load_required_artist_profile(tmpArtist);

				a->full_artist = tmpArtist;

				// end load artist

				unsigned long ca = 0, ci = 0;
                if (discogger_search::parse_preview_cache_ids(
                        tmpArtist->id.c_str(), r->id.c_str(), false, ca, ci))
                    add_release_to_cache(encode_mr(static_cast<int>(ca), ci), r);

				if (b_add_new_artist) {
					if (bexact_name) {
						pai.exact_matches.add_item(std::move(tmpArtist));
					}
					else {
						pai.other_matches.add_item(std::move(tmpArtist));
					}
				}
			}
		}
		else {

			//this is not a cached release
			Artist_ptr no_checkArtist;

			no_checkArtist = ukArtist;
			bool b_add_new_artist = true;
			bool bexact_name = false;

			std::map<std::string, Artist_ptr>::iterator it;
			it = pai.map_artists.find(no_checkArtist->id.c_str());

			b_add_new_artist = it == pai.map_artists.end();

			if (b_add_new_artist) {
				pai.map_artists.emplace(no_checkArtist->id, no_checkArtist);
			}
			else {
				no_checkArtist = it->second;
			}

			no_checkArtist->releases.add_item(r);
			no_checkArtist->search_order_master.add_item(false);

			// Cache only a standalone preview actually loaded in this pass.
			if (standalone_preview_loaded) {
				unsigned long ca = 0, ci = 0;
                if (discogger_search::parse_preview_cache_ids(
                        no_checkArtist->id.c_str(), r->id.c_str(), true, ca, ci))
                    add_release_to_cache(encode_mr(static_cast<int>(ca), ci), r);
			}

			if (b_add_new_artist) {
				if (bexact_name) {
					pai.exact_matches.add_item(std::move(no_checkArtist));
				}
				else {
					pai.other_matches.add_item(std::move(no_checkArtist));
				}
			}
		}
	}

	return;
}

void DiscogsInterface::parse_amt_page(Artist_ptr fakeArtist, JSONParser_ptr jp, parse_amt_info& pai,
	threaded_process_status& p_status, abort_callback& p_abort) {

	parseArtistReleases(jp->root, fakeArtist.get(), SearchMode::AT, pai.mva_masters, pai.qry_mrp_found);

	return;
}

rppair_t DiscogsInterface::search_amt_artist(const pfc::string8& query, const QueryDefMap qdm_search_query, pfc::array_t<Artist_ptr>& exact_matches, pfc::array_t<Artist_ptr>& other_matches, threaded_process_status& p_status, abort_callback& p_abort,
    discogger_search::optional_search_limit* limit_out, const std::string& verified_lead, bool verified_single) {
    discogger_search::optional_search_limit staged_limit;

	if (!search_query::IsMinimal(qdm_search_query)) {
		//..
        if (limit_out) *limit_out = staged_limit;
		return rppair_t({ 0,0 }, { 0,0 });
		//..
	}

	std::pair<size_t, size_t> va_res_cap(0, 0);
	std::pair<size_t, size_t> va_done_cap(0, 0);

	pfc::string8 json;

    // Keep caller-visible results intact through original/fallback pagination,
    // preview, provider errors and user cancellation. Empty successful searches
    // still publish empty buckets at the final completion barrier.
    discogger_search::staged_search_result_pair<pfc::array_t<Artist_ptr>> staged_matches;

	pfc::string8 params;

	params = PFC_string_formatter() << query;

	size_t max_to_abort;
	size_t out_max_to_abort;
	max_to_abort = out_max_to_abort = HIWORD(CONF.query_max);

	pfc::string8 url;
	pfc::array_t<JSONParser_ptr> pages;
	url << "https://api.discogs.com/database/search";
	try {

		pages = discogs_interface->get_all_pages(url, params, out_max_to_abort, p_abort, "Fetching query results...", p_status);
		if (out_max_to_abort > max_to_abort) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
            discogger_live_search_qa::query_limit.fetch_add(1);
#endif
            if (limit_out) *limit_out = staged_limit;
			return rppair_t({ out_max_to_abort,out_max_to_abort }, { 0,0 });
		}

	}
    catch (const exception_aborted&) {
        // User cancellation is not a search failure. Preserve the SDK's
        // cancellation signal so no fallback, cache update or UI error is
        // triggered for a deliberately stopped network request.
        throw;
    }
    catch (const http_429_exception&) {
        // The fetcher already exhausted bounded, abort-aware Retry-After
        // handling. Do not turn a real 429 into "unknown error", or expose
        // a signed OAuth request in the modeless native search dialog.
        p_abort.check();
        throw foo_discogs_exception(discogger_net::discogs_search_http_error_message(429));
    }
    catch (const http_exception& e) {
        p_abort.check();
        throw foo_discogs_exception(
            discogger_net::discogs_search_http_error_message(e.get_status()));
    }
	catch (foo_discogs_exception& e) {

		pfc::string8 error("Error loading search releases. ");
		error << e.what();
		throw foo_discogs_exception(error);
	}
	catch (...) {
		foo_discogs_exception ex;
		ex << "Unknown error loading releases.";
		throw ex;
	}

	const size_t cpages = pages.get_count();
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::response_pages.fetch_add(static_cast<unsigned>(cpages));
    for (size_t p = 0; p < cpages; ++p) {
        const json_t* results = json_object_get(pages[p]->root, "results");
        if (json_is_array(results))
            discogger_live_search_qa::response_items.fetch_add(
                static_cast<unsigned>(json_array_size(results)));
    }
#endif

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::worker_phase.store(1);
#endif
	bool bCacheSaved = true;
	bool bmark_pending = false;

	Artist_ptr fake_artist;
	fake_artist = std::make_shared<Artist>("0"); //VA
	fake_artist->name = "Search MT";
	fake_artist->loaded = true;
	fake_artist->loaded_preview = true;
	fake_artist->loaded_releases = true;

	std::pair<size_t, size_t> qry_m_r_found = { 0,0 };

	std::map<std::string, Artist_ptr> map_found_artists;
	std::set<std::string> set_bad_artists;
	std::map<std::string, MasterRelease_ptr> mva_masters;

	parse_amt_info pai = {
		qdm_search_query,
		map_found_artists,
		set_bad_artists,
		mva_masters,
		staged_matches.exact,
		staged_matches.other,
		qry_m_r_found
	};

	for (size_t i = 0; i < cpages; i++) {
		//need preview working to avoid unloaded duplicated masters erasing valid data 
		parse_amt_page(fake_artist, pages[i], pai, p_status, p_abort);
	}
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::worker_phase.store(2);
#endif

    // A nonempty structured response is not necessarily a usable release:
    // e.g. a broad artist query can return only unrelated release titles.
    // Preserve all structured matches; otherwise offer at most three bounded,
    // review-only discovery queries if no sufficiently specific hit exists.
    // A named mix requires matching version evidence on a concrete release.
    const auto& original_artist = qdm_search_query.at("artist=").first;
    const auto& release_title = qdm_search_query.at("title=").first;
    const auto& original_track = qdm_search_query.at("track=").first;
    const auto discovery_credit = discogger_search::fallback_discovery_credit(
        original_artist, qdm_search_query.at("credit=").first);
    const bool original_has_candidates =
        fake_artist->master_releases.get_count() || fake_artist->releases.get_count();
    bool original_title_plausible = false;
    if (original_has_candidates) {
        for (const auto& master : fake_artist->master_releases) {
            if (master && discogger_search::sufficient_original_release_group_title(
                    original_artist, release_title, master->title.c_str(), master->sub_releases,
                    [](const Release_ptr& child) -> std::string_view {
                        return child ? std::string_view(child->title.c_str())
                                     : std::string_view{};
                    })) {
                original_title_plausible = true;
                break;
            }
        }
        if (!original_title_plausible) {
            for (const auto& release : fake_artist->releases) {
                if (release && discogger_search::sufficient_original_release_title(
                        original_artist, release_title, release->title.c_str())) {
                    original_title_plausible = true;
                    break;
                }
            }
        }
    }
    // Preserve original exact/other provenance across optional discovery.
    Artist_ptr fallback_artist = std::make_shared<Artist>("0");
    fallback_artist->name = "Review-only discovery";
    fallback_artist->loaded = true;
    fallback_artist->loaded_preview = true;
    fallback_artist->loaded_releases = true;
    QueryDefMap fallback_presentation_query = qdm_search_query;
    fallback_presentation_query["artist="].first.clear();
    pfc::array_t<Artist_ptr> fallback_exact, fallback_other;
    parse_amt_info fallback_pai = {
        fallback_presentation_query, {}, {}, {},
        fallback_exact, fallback_other, {0, 0}
    };
    bool used_broad_fallback = false;
    discogger_search::optional_fallback_outcome fallback_outcome;
    if (!original_has_candidates || !original_title_plausible) {
        // Keep the exact original query untouched; the plan only suggests
        // additional Discogs candidates and never writes tags.
        const auto plans = discogger_search::build_fallback_plan(
            discovery_credit, release_title, original_track, verified_lead, verified_single);
        discogger_search::fallback_query_budget budget(plans.size());
        for (const auto& candidate : plans) {
            p_abort.check();
            // Do not round-trip untrusted release titles/artist names through
            // TextToMap: e.g. "Love & title=Mix" contains a literal field
            // delimiter, not another user-selected Discogs filter.
            const std::string fallback_query =
                discogger_search::encode_fallback_query(candidate);
            if (fallback_query.empty()) continue;
            if (!budget.begin()) break;

            pfc::string8 status(original_has_candidates
                ? "No sufficiently specific release-title match: " : "No exact result: ");
            status << candidate.label.c_str();
            p_status.set_item(status);
            pfc::string8 fallback_url("https://api.discogs.com/database/search");
            pfc::string8 fallback_params(fallback_query.c_str());
            // Title-only matches fan out into unrelated artist lookups.
            // Reject oversized optional sets before parsing or enrichment.
            const size_t candidate_limit = candidate.artist_filter.empty() && candidate.title.empty()
                ? (std::min)(size_t(25), max_to_abort) : max_to_abort;
            size_t fallback_max = candidate_limit;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
            discogger_live_search_qa::fallback_attempts.fetch_add(1);
            discogger_live_search_qa::worker_phase.store(3);
#endif
            pfc::array_t<JSONParser_ptr> fallback_pages;
            try {
                fallback_pages = get_all_pages(fallback_url, fallback_params, fallback_max,
                    p_abort, "Fetching bounded Discogs fallback candidates...", p_status);
            }
            catch (const exception_aborted&) {
                throw; // User cancellation must never become a successful search.
            }
            catch (const http_exception& e) {
                fallback_outcome.record_failure();
                staged_limit.http_status = e.get_status();
                // A failed optional discovery is never worth another query
                // when authorization is denied or Discogs is rate-limiting.
                // Keep original results; preserve cancellation and stop the
                // remaining optional requests rather than multiplying 429s.
                p_abort.check();
                if (discogger_net::stop_optional_discovery_on_http_status(e.get_status())) {
                    p_status.set_item(discogger_net::retryable_discogs_server_status(e.get_status())
                        ? "Discogs unavailable; stopping optional queries and preserving results."
                        : "Discogs rate limit or authorization blocked optional search; preserving results.");
                    budget.stop();
                    break;
                }
                p_status.set_item("Optional Discogs discovery unavailable; preserving search results.");
                budget.observe(false);
                continue;
            }
            catch (const foo_discogs_exception&) {
                fallback_outcome.record_failure();
                // These are optional discovery suggestions. An unavailable or
                // malformed fallback page must not discard the original
                // already-parsed Discogs results. Keep all error text and
                // signed request details out of public logs.
                p_status.set_item("Optional Discogs discovery unavailable; preserving search results.");
                budget.observe(false);
                continue;
            }
            if (fallback_max > candidate_limit) {
                staged_limit.reported_total = fallback_max;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
                discogger_live_search_qa::query_limit.fetch_add(1);
#endif
                p_status.set_item("Fallback result limit exceeded; refine the search.");
                budget.stop();
                break;
            }
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
            discogger_live_search_qa::response_pages.fetch_add(
                static_cast<unsigned>(fallback_pages.get_count()));
            for (size_t p = 0; p < fallback_pages.get_count(); ++p) {
                const json_t* results = json_object_get(fallback_pages[p]->root, "results");
                if (json_is_array(results))
                    discogger_live_search_qa::response_items.fetch_add(
                        static_cast<unsigned>(json_array_size(results)));
            }
#endif
            const size_t prior_masters = fallback_artist->master_releases.get_count();
            const size_t prior_releases = fallback_artist->releases.get_count();
            try {
                for (size_t i = 0; i < fallback_pages.get_count(); ++i) {
                    p_abort.check();
                    parse_amt_page(fallback_artist, fallback_pages[i], fallback_pai,
                        p_status, p_abort);
                }
            } catch (const exception_aborted&) {
                throw;
            } catch (const foo_discogs_exception&) {
                fallback_outcome.record_failure();
                // Drop all optional rows after an incomplete provider page.
                fallback_artist->master_releases.force_reset();
                fallback_artist->releases.force_reset();
                fallback_artist->search_order_master.force_reset();
                fallback_pai.mva_masters.clear();
                used_broad_fallback = false;
                budget.stop();
                p_status.set_item("Optional Discogs result parse failed; preserving original results.");
                break;
            }
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
            discogger_live_search_qa::worker_phase.store(4);
#endif
            // A duplicate ID from fallback must not demote an otherwise
            // unchanged original candidate into the review-only bucket.
            const bool have_new_candidates =
                fallback_artist->master_releases.get_count() > prior_masters ||
                fallback_artist->releases.get_count() > prior_releases;
            budget.observe(have_new_candidates);
            if (have_new_candidates) {
                used_broad_fallback = true;
                p_status.set_item("Broader Discogs results: review release/version before tagging.");
                // Never stop merely because a fallback returned something:
                // guest/title may return an unrelated release while the next
                // bounded phase contains the requested ID. The parser merges
                // distinct IDs; presentation stays review-only.
            }
        }
    }

	va_res_cap.first = fake_artist->master_releases.get_count();
    va_res_cap.first += fallback_artist->master_releases.get_count();
	va_res_cap.second = fake_artist->releases.get_count();
    va_res_cap.second += fallback_artist->releases.get_count();
    staged_limit.sole_original_release = !used_broad_fallback && !va_res_cap.first &&
        va_res_cap.second == 1 && fake_artist->releases.get_count() == 1;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    // These are parsed preview candidates, never independently fetched probes.
    discogger_live_search_qa::parsed_masters.store(static_cast<unsigned>(va_res_cap.first));
    discogger_live_search_qa::parsed_releases.store(static_cast<unsigned>(va_res_cap.second));
#endif

    // Original matches retain the original artist filter and exact roles.
    for (auto mr : pai.mva_masters) mr.second->loaded_preview = false;
    for (auto mr : fallback_pai.mva_masters) mr.second->loaded_preview = false;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::worker_phase.store(5);
#endif
    discogger_search::preview_load_budget preview_budget(
        LOWORD(CONF.query_max), LOWORD(CONF.query_max));
    process_amt_parsed_fake_artist(fake_artist, pai, true, true,
        va_res_cap, va_done_cap, preview_budget, p_status, p_abort);

    if (used_broad_fallback) {
        discogger_search::review_only_identity_filter provenance;
        for (const auto& master : fake_artist->master_releases)
            discogger_search::remember_original_master(provenance, master);
        for (const auto& release : fake_artist->releases)
            if (release) provenance.remember_original(false, release->id.c_str());

        // Preserve concrete editions of already-known masters from the
        // completed optional search pages, before profile/preview enrichment.
        // Present them as individual review-only release rows; the original
        // master and its exact/other role remain unchanged.
        Artist_ptr review = std::make_shared<Artist>("0");
        review->name = discogger_search::review_only_group_name.data();
        review->loaded = true;
        review->loaded_preview = true;
        review->loaded_releases = true;
        const auto append_edition = [&](const Release_ptr& release) {
            review->releases.append_single(release);
            review->search_order_master.append_single(false);
        };
        for (const auto& master : fallback_artist->master_releases) {
            p_abort.check();
            discogger_search::collect_review_only_editions(provenance, master, append_edition);
        }
        std::pair<size_t, size_t> fallback_res_cap(0, 0);
        std::pair<size_t, size_t> fallback_done_cap(0, 0);
        bool fallback_ready = true;
        try {
            process_amt_parsed_fake_artist(fallback_artist, fallback_pai, true, true,
                fallback_res_cap, fallback_done_cap, preview_budget, p_status, p_abort);
        } catch (const exception_aborted&) {
            throw;
        } catch (const http_exception& ex) {
            // HTTP errors derive from foo_discogs_exception: classify first.
            fallback_outcome.record_failure();
            staged_limit.http_status = ex.get_status();
            p_abort.check();
            fallback_ready = false;
        } catch (const foo_discogs_exception&) {
            fallback_outcome.record_failure();
            p_abort.check();
            fallback_ready = false;
        }
        if (fallback_ready) {
            const auto collect = [&](const pfc::array_t<Artist_ptr>& rows) {
                for (const auto& source : rows) {
                    if (!source) continue;
                    for (const auto& master : source->master_releases) {
                        if (master && provenance.allow_suggestion(true, master->id.c_str())) {
                            review->master_releases.append_single(master);
                            review->search_order_master.append_single(true);
                        }
                    }
                    for (const auto& release : source->releases) {
                        if (release && provenance.allow_suggestion(false, release->id.c_str())) {
                            review->releases.append_single(release);
                            review->search_order_master.append_single(false);
                        }
                    }
                }
            };
            collect(fallback_exact);
            collect(fallback_other);
            if (review->master_releases.get_count() || review->releases.get_count()) {
                va_res_cap.first += fallback_res_cap.first;
                va_res_cap.second += fallback_res_cap.second;
                va_done_cap.first += fallback_done_cap.first;
                va_done_cap.second += fallback_done_cap.second;
            }
        } else {
            p_status.set_item("Optional Discogs preview unavailable; preserving discovered editions and original results.");
        }
        // Completed search-page editions do not depend on optional artist
        // profile enrichment. An aborted search still publishes nothing.
        if (review->master_releases.get_count() || review->releases.get_count())
            staged_matches.other.append_single(review);
    }
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::worker_phase.store(6);
#endif

	size_t cmatches = pai.other_matches.get_count();

	pfc::array_t<t_size> order; order.set_size(cmatches);
	for (size_t i = 0; i < cmatches; i++) { order[i] = i; }
	pfc::bit_array_bittable select; select.resize(cmatches);

	auto& om = pai.other_matches;
	pfc::string8 undef_pref = search_query::k_ukm_artist_name.subString(0, search_query::k_ukm_artist_name.find_first(' ')+1);
	for (size_t i = 0; i < cmatches; i++) {
		if (om[i]->name.has_prefix(undef_pref)) {
			select.set(i, true);
		}
	}
	pfc::create_drop_permutation(order.get_ptr(), cmatches, select, cmatches);

	pfc::list_t<Artist_ptr> lp;
	lp.add_items_fromptr(om.get_ptr(), cmatches);
	lp.reorder(order.get_ptr());

	pfc::list_to_array(om, lp);

    // Publish both buckets only after *all* original and optional phases,
    // preview loading, sorting and the final cancellation check succeeded.
    // A late 429, malformed page, failed preview or abort leaves prior output.
    p_abort.check();
    // Count only final publishable candidates, not pages that were discarded
    // on parse/preview failure. Retain the previous result pair on failure.
    std::size_t completed_candidates = 0;
    const auto count_candidates = [&](const pfc::array_t<Artist_ptr>& rows) {
        for (const auto& artist : rows) {
            if (!artist) continue;
            completed_candidates += artist->master_releases.get_count();
            completed_candidates += artist->releases.get_count();
        }
    };
    count_candidates(staged_matches.exact);
    count_candidates(staged_matches.other);
    if (fallback_outcome.requires_error(completed_candidates))
        p_status.set_item("No complete results. Try a shorter artist name or a release ID.");
    staged_limit.discovery_failed = fallback_outcome.failed;
    // Keep cancellation adjacent to the single publication boundary.
    p_abort.check();
    staged_matches.publish(exact_matches, other_matches);
    if (limit_out) *limit_out = staged_limit;

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::worker_phase.store(7);
#endif
	return rppair_t({ va_res_cap }, { va_done_cap });

}

pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages(pfc::string8 &url, pfc::string8 params, abort_callback &p_abort) {
    pfc::array_t<JSONParser_ptr> results;
    if (params.get_length()) params << "&";
    params << "per_page=100";
    size_t page = 1, last = 0, first_items = 0, first_per_page = 0;

    for (;;) {
        p_abort.check();
        pfc::string8 page_params;
        page_params << params << "&page=" << page;
        pfc::string8 json;
        fetcher->fetch_search_html(url, page_params, json, p_abort);
        JSONParser_ptr jp = pfc::rcnew_t<JSONParser>(json);

        // Inspect the response BEFORE moving jp into the result array.
        const size_t returned_page = jp->get_object_int("pagination", "page");
        const size_t returned_pages = jp->get_object_int("pagination", "pages");
        const size_t per_page = jp->get_object_int("pagination", "per_page");
        const size_t items = jp->get_object_int("pagination", "items");
        if (!discogger_cache::valid_online_page(page, returned_page, returned_pages,
                per_page, items, last, first_per_page, first_items))
            throw foo_discogs_exception("Discogs returned invalid or changing pagination; refresh and retry.");
        // Search, artist releases, collection and master-version endpoints
        // return one of these known paginated arrays. A truncated/missing
        // array with a plausible count must never be shown as a complete
        // search result or overwrite the last good cache.
        const json_t* page_entries = json_object_get(jp->root, "results");
        if (!page_entries) page_entries = json_object_get(jp->root, "releases");
        if (!page_entries) page_entries = json_object_get(jp->root, "versions");
        if (!json_is_array(page_entries) ||
            !discogger_cache::valid_online_payload_count(
                page, returned_pages, per_page, items, json_array_size(page_entries)))
            throw foo_discogs_exception(
                "Discogs returned a missing or incomplete result page; refresh and retry.");

        if (page == 1) {
            last = returned_pages;
            first_items = items;
            first_per_page = per_page;
        }
        p_abort.check();
        results.append_single(std::move(jp));
        if (page >= last) break;
        ++page;
    }
    p_abort.check();
    return results;
}

pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages(pfc::string8& url, pfc::string8 params, abort_callback& p_abort, const char* msg, threaded_process_status& p_status) {
	size_t max_to_abort = SIZE_MAX;
	return get_all_pages(url, params, max_to_abort, p_abort, msg, p_status);
}

pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages(pfc::string8 &url, pfc::string8 params, size_t& max_to_abort, abort_callback &p_abort, const char *msg, threaded_process_status &p_status, bool smaller_artist_pages) {
    const auto original_params = params;
    pfc::array_t<JSONParser_ptr> results;
    if (params.get_length()) params << "&";
    params << (smaller_artist_pages ? "per_page=50" : "per_page=100");
    size_t page = 1, last = 0, first_items = 0, first_per_page = 0;

    for (;;) {
        p_abort.check();
        pfc::string8 status(msg);
        if (page > 1) status << " page " << page << "/" << last;
        p_status.set_item(status);
        pfc::string8 page_params;
        page_params << params << "&page=" << page;
        pfc::string8 json;
        fetcher->fetch_search_html(url, page_params, json, p_abort);
        JSONParser_ptr jp = pfc::rcnew_t<JSONParser>(json);

        // Validate first: std::move(jp) transfers ownership of the parser.
        const size_t returned_page = jp->get_object_int("pagination", "page");
        const size_t returned_pages = jp->get_object_int("pagination", "pages");
        const size_t per_page = jp->get_object_int("pagination", "per_page");
        const size_t items = jp->get_object_int("pagination", "items");
        const bool artist = url.has_prefix("https://api.discogs.com/artists/") &&
            std::string_view(url.c_str()).find("/releases") != std::string_view::npos;
        const bool stable_page = discogger_cache::valid_online_page(page, returned_page, returned_pages,
            per_page, items, last, first_per_page, first_items);
        // Catalogs may change between pages. Restart once from page one
        // without exposing a partial list or extending the retry budget.
        if (!stable_page && !(artist && !smaller_artist_pages && page > 1))
            throw foo_discogs_exception("Discogs returned invalid or changing pagination; refresh and retry.");
        // Search, artist releases, collection and master-version endpoints
        // return one of these known paginated arrays. A truncated/missing
        // array with a plausible count must never be shown as a complete
        // search result or overwrite the last good cache.
        const json_t* page_entries = json_object_get(jp->root, "results");
        const json_t* release_entries = json_object_get(jp->root, "releases");
        if (!page_entries) page_entries = release_entries;
        if (!page_entries) page_entries = json_object_get(jp->root, "versions");
        // Discogs can omit withdrawn records while retaining their positions
        // in pagination.items. Fetch every page at the original page size.
        // The artist loader rechecks the envelope and marks these rows partial.
        const bool sparse_artist = artist && stable_page && release_entries &&
            page_entries == release_entries &&
            discogger_cache::artist_page_gap(page, returned_pages, per_page, items,
                                             json_array_size(page_entries)) != 0;
        if (!stable_page || !json_is_array(page_entries) || (!sparse_artist &&
            !discogger_cache::valid_online_payload_count(
                page, returned_pages, per_page, items, json_array_size(page_entries)))) {
            if (artist && !smaller_artist_pages) {
                p_abort.check();
                results.set_size(0);
                return get_all_pages(url, original_params, max_to_abort, p_abort,
                    "Retrying artist releases in smaller pages...", p_status, true);
            }
            throw foo_discogs_exception(artist ?
                "Incomplete artist discography. Use Search Discogs with artist and title, or paste a release ID and click Next." :
                "Discogs returned a missing or incomplete result page; refresh and retry.");
        }


        if (page == 1) {
            // Preserve the existing explicit query-volume refusal, with no
            // partially populated result and no additional network requests.
            if (items > max_to_abort) {
                max_to_abort = items;
                return results;
            }
            last = returned_pages;
            first_items = items;
            first_per_page = per_page;
        }
        p_abort.check();
        results.append_single(std::move(jp));
        if (page >= last) break;
        ++page;
    }
    p_abort.check();
    return results;
}

namespace fs =std::filesystem;

pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages_offline_cache(ol::GetFrom getFrom, pfc::string8& id, pfc::string8 &secid, pfc::string8 params, abort_callback& p_abort, const char* msg, threaded_process_status& p_status) {
    (void)params; // The caller owns the correct API URL for an online retry.
    p_abort.check();
    if (getFrom != ol::GetFrom::ArtistReleases && getFrom != ol::GetFrom::Versions)
        throw foo_discogs_exception("Unsupported offline cache page type.");

    const pfc::string8 path_container = get_offline_path(id, getFrom, secid, true);
    const fs::path directory = fs::u8path(path_container.c_str());
    std::map<std::size_t, fs::path> ordered_pages;
    pfc::array_t<JSONParser_ptr> staged;

    try {
        if (!fs::is_directory(directory))
            throw foo_discogs_exception("Offline cache page directory is missing.");

        for (const auto& entry : fs::directory_iterator(directory)) {
            p_abort.check();
            if (entry.is_symlink())
                throw foo_discogs_exception("Offline cache contains a symlink.");
            if (!entry.is_directory()) continue; // Loading/task markers are files.
            const auto utf8 = entry.path().filename().u8string();
            const std::string name(utf8.begin(), utf8.end());
            std::size_t index = 0;
            if (!discogger_cache::parse_cache_page_folder(name, index) ||
                !ordered_pages.emplace(index, entry.path()).second)
                throw foo_discogs_exception("Offline cache page index is invalid or duplicated.");
        }

        std::vector<std::size_t> indexes;
        for (const auto& page : ordered_pages) indexes.push_back(page.first);
        if (!discogger_cache::complete_cache_page_sequence(indexes))
            throw foo_discogs_exception("Offline cache has missing or duplicate pages.");

        std::size_t expected_items = 0, expected_per_page = 0;
        for (const auto& page : ordered_pages) {
            p_abort.check();
            pfc::string8 status(msg);
            status << " page " << (page.first + 1) << "/" << ordered_pages.size();
            p_status.set_item(status);

            const fs::path file = page.second / "root.json";
            if (fs::is_symlink(file) || !fs::is_regular_file(file) || fs::file_size(file) == 0)
                throw foo_discogs_exception("Offline cache page JSON is missing or empty.");
            const auto utf8 = file.u8string();
            const std::string file_name(utf8.begin(), utf8.end());

            const auto cleanup = [](json_t* ptr) { if (ptr) json_decref(ptr); };
            std::unique_ptr<json_t, decltype(cleanup)> raw(
                offline_cache.Read_JSON(file_name.c_str()), cleanup);
            if (!json_is_object(raw.get()))
                throw foo_discogs_exception("Offline cache page JSON root is not an object.");

            const json_t* pagination = json_object_get(raw.get(), "pagination");
            auto read_count = [pagination](const char* key, std::size_t& output) {
                const json_t* value = json_object_get(pagination, key);
                if (!json_is_integer(value) || json_integer_value(value) < 0) return false;
                output = static_cast<std::size_t>(json_integer_value(value));
                return true;
            };
            std::size_t api_page = 0, api_pages = 0, api_per_page = 0, api_items = 0;
            const bool metadata_valid = json_is_object(pagination) &&
                read_count("page", api_page) && read_count("pages", api_pages) &&
                read_count("per_page", api_per_page) && read_count("items", api_items) &&
                discogger_cache::valid_cache_pagination(page.first, ordered_pages.size(),
                    api_page, api_pages, api_per_page, api_items);
            const char* payload_name = getFrom == ol::GetFrom::ArtistReleases ? "releases" : "versions";
            const json_t* payload = json_object_get(raw.get(), payload_name);
            const bool payload_valid = metadata_valid && json_is_array(payload) &&
                discogger_cache::valid_cache_payload_count(page.first, ordered_pages.size(),
                    api_per_page, api_items, json_array_size(payload));
            const bool consistent = page.first == 0 ||
                (expected_items == api_items && expected_per_page == api_per_page);
            if (!payload_valid || !consistent)
                throw foo_discogs_exception("Offline cache pagination or page payload is inconsistent.");

            if (page.first == 0) {
                expected_items = api_items;
                expected_per_page = api_per_page;
            }
            // JSONParser retains its own Jansson reference; raw is always released.
            JSONParser_ptr parsed = pfc::rcnew_t<JSONParser>(raw.get());
            staged.append_single(std::move(parsed));
        }
    }
    catch (const exception_aborted&) { throw; }
    catch (const fs::filesystem_error&) {
        throw foo_discogs_exception("Offline cache filesystem access failed.");
    }
    return staged; // No partial page array escapes on failure.
}

void DiscogsInterface::get_entity_offline_cache(ol::GetFrom getfrom, pfc::string8& artist_id, pfc::string8& release_id, pfc::string8& html, abort_callback& p_abort, const char* msg, threaded_process_status& p_status) {

	PFC_ASSERT(getfrom == ol::GetFrom::Artist || getfrom == ol::GetFrom::Release);
	PFC_ASSERT(!(getfrom == ol::GetFrom::Artist && release_id.get_length()));
	PFC_ASSERT(!(getfrom == ol::GetFrom::Release && !release_id.get_length()));


	pfc::string8 json_path;

	if (getfrom == ol::GetFrom::Artist) {
		json_path = ol::get_offline_path(artist_id, ol::GetFrom::Artist, "", true);
	}
	else {
		json_path = ol::get_offline_path(artist_id, ol::GetFrom::Release, release_id, true);
	}

	json_path << "\\root.json";

    // Fail closed on missing, invalid or empty offline data: never leave the
    // caller's previous release JSON in the output argument.
    html = "";
    const auto json_cleanup = [](json_t* ptr) { if (ptr) json_decref(ptr); };
    std::unique_ptr<json_t, decltype(json_cleanup)> js_obj(
        offline_cache.Read_JSON(json_path.get_ptr()), json_cleanup);
    if (!json_is_object(js_obj.get()) || json_object_size(js_obj.get()) == 0)
        return;

    const auto text_cleanup = [](char* ptr) { if (ptr) std::free(ptr); };
    std::unique_ptr<char, decltype(text_cleanup)> serialized(
        json_dumps(js_obj.get(), 0), text_cleanup);
    if (serialized) {
        html = serialized.get();
        if (fetcher) {
            const auto store = fetcher->search_store();
            if (auto* session = discogger_search::response_store::session::current(*store))
                ++session->disk_reads;
        }
    }
}

pfc::string8 DiscogsInterface::get_username(threaded_process_status &p_status, abort_callback &p_abort) {
	if (!username.get_length()) {
		username = load_username(p_status, p_abort);
	}
	return username;
}

pfc::string8 DiscogsInterface::load_username(threaded_process_status &p_status, abort_callback &p_abort) {
	try {
		pfc::string8 status("loading identity...");
		p_status.set_item(status);

		pfc::string8 json;
		pfc::string8 url;
		url << "https://api.discogs.com/oauth/identity";

		fetcher->fetch_html(url, "", json, p_abort);
		JSONParser jp(json);

		Identity i;
		parseIdentity(jp.root, &i);
		return i.username;
	}
	catch (network_exception &) {
		throw;
	}
}

pfc::array_t<pfc::string8> DiscogsInterface::get_collection(threaded_process_status &p_status, abort_callback &p_abort) {

	if (collection.get_count()) {
		return collection;
	}

	pfc::string8 username = get_username(p_status, p_abort);

	try {
		pfc::string8 json;
		pfc::string8 url;
		url << "https://api.discogs.com/users/" << username << "/collection/folders";

		fetcher->fetch_html(url, "per_page=100", json, p_abort);
		JSONParser jp(json);

		pfc::array_t<pfc::string8> urls = jp.get_object_array_string("folders", "resource_url");

		// Discogs may legitimately return no folders. Never index an empty
		// folder response or turn an incomplete release page into cache state.
		p_abort.check();
		if (urls.get_count() == 0) return collection;

		if (!discogger_collection::valid_folder_resource_url(urls[0].get_ptr()))
			throw std::invalid_argument("Untrusted Discogs collection folder URL");
		url = urls[0];
		url << "/releases";
		pfc::array_t<JSONParser_ptr> pages = get_all_pages(url, "", p_abort, "Loading collection...", p_status);

		// Parsing or cancellation must not publish a partial collection.
		// The pure staging helper also refuses a missing page set.
		auto staged = discogger_collection::stage_collection_pages<pfc::array_t<pfc::string8>>(
			pages.get_count(),
			[&](pfc::array_t<pfc::string8>& output, size_t page) {
				parseCollection(pages[page]->root, output);
			},
			[&]() { p_abort.check(); });
		collection = std::move(staged);
	}
	catch (network_exception &) {
		throw;
	}
	return collection;
}

bool DiscogsInterface::get_thumbnail_from_cache(Release_ptr release, bool isArtist, size_t img_ndx, MemoryBlock& small_art,
	threaded_process_status& p_status, abort_callback& p_abort) {

	// Never expose a previous preview after a failed cache read.
	small_art.set_size(0);
	if (!release) return false;

	pfc::string8 id;
	size_t local_ndx = img_ndx;
	if (!isArtist) {
		if (img_ndx >= release->images.get_count() ||
			!release->images[img_ndx] ||
			!release->images[img_ndx]->url150.get_length()) {
			log_msg(PFC_string_formatter() << "Unavailable album thumbnail, index: " << img_ndx);
			return false;
		}
		id = release->id;
	} else {
		Artist_ptr artist;
		if (!img_artists_ndx_to_artist(release, img_ndx, artist, local_ndx) ||
			!artist || local_ndx >= artist->images.get_count() ||
			!artist->images[local_ndx] ||
			!artist->images[local_ndx]->url150.get_length()) {
			log_msg(PFC_string_formatter() << "Unavailable artist thumbnail, index: " << img_ndx);
			return false;
		}
		id = artist->id;
	}

	const auto cache_paths = ol::get_thumbnail_cache_path_filenames(
		id, isArtist ? art_src::art : art_src::alb, LVSIL_NORMAL, true, local_ndx);
	if (!cache_paths.get_count()) return false;

	p_abort.check();
	p_status.set_item("Reading artwork thumbnail from cache...");
	const pfc::string8& cache_path = cache_paths[0];
	try {
		const auto file_path = std::filesystem::u8path(cache_path.get_ptr());
		if (!std::filesystem::is_regular_file(file_path)) return false;
		const auto bytes = std::filesystem::file_size(file_path);
		if (!discogger_thumbnail::valid_cache_size(bytes)) {
			log_msg("Ignoring empty or oversized cached artwork thumbnail.");
			return false;
		}
		std::ifstream input(file_path, std::ios::binary);
		if (!input) return false;
		const auto size = static_cast<size_t>(bytes);
		small_art.set_size(size);
		input.read(reinterpret_cast<char*>(small_art.get_ptr()),
			static_cast<std::streamsize>(size));
		const bool complete = discogger_thumbnail::complete_read(input.gcount(), size);
		if (!complete || input.peek() != std::char_traits<char>::eof()) {
			small_art.set_size(0);
			log_msg("Ignoring incomplete or changed cached artwork thumbnail.");
			return false;
		}
		return true;
	} catch (const std::filesystem::filesystem_error&) {
		small_art.set_size(0);
		return false;
	}
}

std::size_t DiscogsInterface::evict_artist_memory_cache(const pfc::string8& artist_id,
        const pfc::string8& release_id, const Artist_ptr& artist) {
    std::unordered_set<unsigned long> releases, masters;
    const auto remember = [](auto& ids, const pfc::string8& raw) {
        unsigned long id = 0;
        // Never evict another identity through truncation of the 26-bit item field.
        if (discogger_search::parse_positive_discogs_id(raw.c_str(), id) &&
                decode_mr(encode_mr(0, id)).second == id)
            ids.insert(id);
    };
    if (release_id.get_length()) {
        remember(releases, release_id);
        if (releases.empty()) return 0;
    } else if (artist) {
        for (const auto& master : artist->master_releases) {
            if (!master) continue;
            remember(masters, master->id);
            remember(releases, master->main_release_id);
            if (master->main_release) remember(releases, master->main_release->id);
            for (const auto& version : master->sub_releases)
                if (version) remember(releases, version->id);
        }
        for (const auto& release : artist->releases)
            if (release) remember(releases, release->id);
    }
    // The negative cache uses canonical decimal release IDs, not packed
    // role keys. Prepare those keys before invalidating any cache entries.
    std::vector<pfc::string8> deleted_keys;
    deleted_keys.reserve(releases.size());
    for (const auto id : releases)
        deleted_keys.emplace_back(std::to_string(id).c_str());
    const auto removed_releases = cache_releases->remove_discogs_ids(releases);
    const auto removed_masters = cache_master_releases->remove_discogs_ids(masters);
    size_t removed_deleted = 0;
    for (const auto& key : deleted_keys)
        if (cache_deleted_releases->remove(key)) ++removed_deleted;
    if (artist && artist_id.get_length()) cache_artists->remove(artist_id);
    return removed_releases + removed_masters + removed_deleted;
}

bool DiscogsInterface::delete_artist_cache(const pfc::string8& artist_id, const pfc::string8& release_id) {

    const bool bonlyRelease = release_id.get_length() != 0;
    if ((artist_id.get_length() && !discogger_search::valid_release_id(artist_id.c_str())) ||
            (bonlyRelease && !discogger_search::valid_release_id(release_id.c_str())))
        return false;
    Artist_ptr artist = get_artist_from_cache(artist_id);
    const auto removed = evict_artist_memory_cache(artist_id, release_id, artist);
    if (!artist && bonlyRelease) return removed != 0;
    bool delres = true;

	if (artist.get()) {

		// disk cache

		pfc::string8 parent_path = ol::get_offline_path(artist_id, ol::GetFrom::Artist, "", true);
		std::filesystem::path os_path = std::filesystem::u8path(parent_path.c_str());

		os_path = os_path.parent_path();

		if (fs::exists(os_path)) {

			if (bonlyRelease) {

				//del json
				os_path.append("release");
				os_path.append(release_id.c_str());
				if (fs::exists(os_path)) {
					std::error_code ec;
					std::filesystem::remove_all(os_path, ec);
					delres &= !(!!ec.value());
				}
				//del thumbs
				parent_path = ol::get_offline_path("", ol::GetFrom::Thumbs, release_id, true);
				os_path = std::filesystem::u8path(parent_path.c_str());
				if (!fs::exists(os_path)) {
					return false;
				}
				std::error_code ec;
				std::filesystem::remove_all(os_path, ec);
				return !(!!ec.value());
			}

			std::error_code ec;
			std::filesystem::remove_all(os_path, ec);
			delres &= !(!!ec.value());

			//remove artist thumbs

			parent_path = ol::get_offline_path(artist_id, ol::GetFrom::Thumbs, "", true);
			os_path = std::filesystem::u8path(parent_path.c_str());

			std::filesystem::remove_all(os_path, ec);
			delres &= !(!!ec.value());

			//remove all artwork from its releases
			for (size_t walk = 0; walk < artist->releases.get_count(); walk++) {

				if (!artist->releases[walk]) continue;
				parent_path = ol::get_offline_path("", ol::GetFrom::Thumbs, artist->releases[walk]->id, true);
				os_path = std::filesystem::u8path(parent_path.c_str());
				if (!fs::exists(os_path)) {
					//..
				}
				std::filesystem::remove_all(os_path, ec);
				delres &= !(!!ec.value());
			}
			return !ec.value();
		}
	}
	if (!bonlyRelease && artist.get()) {
		artist->loaded_releases_offline = true;
	}
	return false;
}

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
#include <atomic>
#include <thread>
void DiscogsInterface::runner_cache_profile(std::size_t (&hits)[4]) {
    set_cache_size(32);
    for (unsigned pass = 0; pass < 30; ++pass) {
        reset_release_cache();
        for (unsigned phase = 0; phase < 4; ++phase) {
            if (phase == 3) reset_release_cache();
            const auto start = discogger_timing::clock_type::now();
            hits[phase] = 0;
            for (unsigned i = 0; i < 32; ++i) {
                // Half old and half new in phase two, old keys first.
                const auto key = encode_mr(0, 830001 + i + (phase >= 2 ? 16 : 0));
                if (get_release_from_cache_comp(key)) ++hits[phase];
                else if (!get_release(key, true, false)) throw std::runtime_error("Cache fill failed");
            }
            if (phase == 0) discogger_timing::cold.record(start);
            if (phase == 1) discogger_timing::warm.record(start);
        }
        if (hits[0] || hits[1] != 32 || hits[2] != 16 || hits[3])
            throw std::runtime_error("Memory cache phase mismatch");
    }
    reset_release_cache();
}

std::size_t DiscogsInterface::runner_test_cache_lookup() {
    std::size_t checks = 0;
    const auto check = [&](bool ok) {
        if (!ok) throw std::runtime_error("Original memory cache lookup regression failed");
        ++checks;
    };
    set_cache_size(32);
    const size_t key = encode_mr(0, 820001);
    const auto release = get_release(key, true, false);
    check(release && release->id.equals("820001") && get_release(key, true, false) == release);
    const auto master = get_master_release(key, false);
    check(master && master->id.equals("820001") && get_master_release(key, false) == master);
    const auto artist = get_artist(pfc::string8("820001"), false);
    check(artist && artist->id.equals("820001") && get_artist(pfc::string8("820001"), false) == artist);
    const auto bypass = get_release(key, true, true);
    check(bypass && bypass != release && get_release(key, true, false) == release);
    reset_release_cache();
    check(get_release(key, true, false) != release && release->id.equals("820001"));
    reset_release_cache();
    const size_t a = encode_mr(4, 820002), b = encode_mr(7, 820002);
    const auto ra = get_release(a, true, false), rb = get_release(b, true, false);
    check(get_release_from_cache_comp(encode_mr(0, 820002)) == rb);
    (void)get_release(a, true, false);
    check(get_release_from_cache_comp(encode_mr(0, 820002)) == ra);
    check(!get_release_from_cache_comp(encode_mr(9, 820002)));
    const auto global = get_release(encode_mr(0, 820002), true, false);
    check(get_release_from_cache_comp(encode_mr(0, 820002)) == global && get_release_from_cache_comp(a) == ra);
    const auto ma = get_master_release(a, false);
    check(get_master_release_from_cache_comp(a) == ma &&
          get_master_release_from_cache_comp(encode_mr(0, 820002)) == ma &&
          !get_master_release_from_cache_comp(encode_mr(9, 820002)));
    std::atomic<bool> ready{false}, done{false}, failed{false};
    std::atomic<std::size_t> resets{0};
    std::thread invalidator([&] {
        ready = true;
        try {
            while (!done) {
                reset_release_cache(); reset_master_release_cache(); reset_artist_cache();
                set_cache_size((++resets % 2) ? 0 : 32);
                std::this_thread::yield();
            }
        } catch (...) { failed = true; }
    });
    while (!ready) std::this_thread::yield();
    for (unsigned i = 0; i < 1000; ++i) {
        try {
            const std::string id = std::to_string(821000 + i % 16);
            const size_t k = encode_mr(0, 821000 + i % 16);
            const auto r = get_release(k, true, false);
            const auto m = get_master_release(k, false);
            const auto ar = get_artist(pfc::string8(id.c_str()), false);
            if (!r || !m || !ar || !r->id.equals(id.c_str()) || !m->id.equals(id.c_str()) ||
                !ar->id.equals(id.c_str()) || r->loaded || m->loaded || ar->loaded) failed = true;
        } catch (...) { failed = true; }
    }
    done = true;
    invalidator.join();
    check(!failed && resets > 0 && release->id.equals("820001") && master->id.equals("820001") && artist->id.equals("820001"));
    return checks;
}

std::size_t DiscogsInterface::runner_test_cache_eviction() {
    std::size_t checks = 0;
    const auto check = [&](bool ok) {
        if (!ok) throw std::runtime_error("Original memory cache eviction regression failed");
        ++checks;
    };
    reset_artist_cache(); reset_release_cache(); reset_master_release_cache();
    set_cache_size(32);
    const auto ar = std::make_shared<Artist>("830001");
    const auto mr = std::make_shared<MasterRelease>("830002");
    mr->main_release_id = "830003";
    const auto child = std::make_shared<Release>("830004");
    const auto standalone = std::make_shared<Release>("830005");
    mr->sub_releases.append_single(child);
    mr->sub_releases.append_single(child);
    mr->sub_releases.append_single(Release_ptr{});
    ar->master_releases.append_single(mr);
    ar->master_releases.append_single(MasterRelease_ptr{});
    ar->releases.append_single(standalone);
    ar->releases.append_single(Release_ptr{});
    const auto seed = [&] {
        cache_artists->put(ar->id, ar);
        for (const int role : {0, 4, 7}) {
            cache_master_releases->put(encode_mr(role, 830002), mr);
            for (const unsigned long id : {830003UL, 830004UL, 830005UL, 830006UL})
                cache_releases->put(encode_mr(role, id), std::make_shared<Release>(std::to_string(id).c_str()));
        }
        cache_releases->put(encode_mr(0, 830002), std::make_shared<Release>("830002"));
        cache_master_releases->put(encode_mr(0, 830004), std::make_shared<MasterRelease>("830004"));
    };
    seed();
    check(evict_artist_memory_cache(ar->id, "830004", ar) == 3);
    check(!get_release_from_cache_comp(encode_mr(0, 830004)));
    check(get_release_from_cache_comp(encode_mr(0, 830003)) != nullptr);
    check(get_master_release_from_cache_comp(encode_mr(0, 830004)) != nullptr);
    check(!get_artist_from_cache(ar->id));
    seed();
    check(evict_artist_memory_cache(ar->id, "830004x", ar) == 0);
    check(get_artist_from_cache(ar->id) == ar && get_release_from_cache_comp(encode_mr(0, 830004)) != nullptr);
    check(evict_artist_memory_cache(ar->id, "67938868", ar) == 0);
    check(get_release_from_cache_comp(encode_mr(0, 830004)) != nullptr);
    check(evict_artist_memory_cache(ar->id, "", ar) == 12);
    check(!get_master_release_from_cache_comp(encode_mr(0, 830002)));
    check(!get_release_from_cache_comp(encode_mr(0, 830003)) &&
          !get_release_from_cache_comp(encode_mr(0, 830004)) &&
          !get_release_from_cache_comp(encode_mr(0, 830005)));
    check(get_release_from_cache_comp(encode_mr(0, 830006)) != nullptr &&
          get_release_from_cache_comp(encode_mr(0, 830002)) != nullptr &&
          get_master_release_from_cache_comp(encode_mr(0, 830004)) != nullptr);
    check(evict_artist_memory_cache(ar->id, "", ar) == 0);
    check(evict_artist_memory_cache("", "830006", Artist_ptr{}) == 3);
    check(!get_release_from_cache_comp(encode_mr(0, 830006)) && child->id.equals("830004"));
    // Explicit invalidation also permits a fresh lookup of an earlier 404.
    // Keep unrelated releases and equal-valued master IDs independent.
    seed();
    const auto old_cached = get_release_from_cache_comp(encode_mr(0, 830004));
    add_deleted_release_id("830004");
    add_deleted_release_id("830006");
    add_deleted_release_id("830002");
    bool cached_404 = false;
    try { (void)get_release(encode_mr(0, 830004), true, false); }
    catch (const http_404_exception&) { cached_404 = true; }
    check(cached_404);
    check(evict_artist_memory_cache(ar->id, "830004x", ar) == 0 &&
          cache_deleted_releases->exists("830004"));
    check(evict_artist_memory_cache(ar->id, "67938868", ar) == 0 &&
          cache_deleted_releases->exists("830004"));
    check(evict_artist_memory_cache(ar->id, "000830004", ar) == 4 &&
          !cache_deleted_releases->exists("830004"));
    check(cache_deleted_releases->exists("830006") &&
          cache_deleted_releases->exists("830002") &&
          get_master_release_from_cache_comp(encode_mr(0, 830004)) != nullptr);
    const auto reloaded = get_release(encode_mr(0, 830004), true, false);
    check(reloaded && reloaded != old_cached && reloaded->id.equals("830004"));
    add_deleted_release_id("830007");
    check(delete_artist_cache("", "830007") && !cache_deleted_releases->exists("830007"));
    check(!delete_artist_cache("", "830007"));
    seed();
    for (const char* id : {"830003", "830004", "830005"}) add_deleted_release_id(id);
    check(evict_artist_memory_cache(ar->id, "", ar) == 15);
    check(!cache_deleted_releases->exists("830003") &&
          !cache_deleted_releases->exists("830004") &&
          !cache_deleted_releases->exists("830005"));
    check(cache_deleted_releases->exists("830006") &&
          cache_deleted_releases->exists("830002") && child->id.equals("830004"));
    check(evict_artist_memory_cache(ar->id, "", ar) == 0);
    return checks;
}
#endif
