#include "stdafx.h"
#include "discogs_interface.h"
#include "foo_discogs.h"
#include "multiformat.h"

#include "tag_writer.h"
#include "tag_deletion_preflight.h"
#include "discogger_duration_match.h"
#include "discogger_result_alignment.h"
#include "discogger_number_match.h"
#include "discogger_match_policy.h"
#include "discogger_search_fallback.h"
#include "discogger_release_id.h"
#include <set>
#include <limits>
#include <new>
#include <cstring>
#include "discogger_review_display.h"
#include <cstdint>
#include <vector>
#include <utility>


namespace {
// Guard release/track dereferences during both preview generation and commit.
// Old UI mappings may outlive the release tree they originally referred to.
bool valid_enabled_track_mapping(const Release_ptr& release,
    const track_mapping& mapping, size_t file_count) {
    if (!release || mapping.file_index >= file_count ||
        mapping.discogs_disc < 0 ||
        static_cast<size_t>(mapping.discogs_disc) >= release->discs.get_count()) return false;
    const auto& disc = release->discs[mapping.discogs_disc];
    return disc && discogger_result_alignment::valid_track_location(
        mapping.discogs_disc, mapping.discogs_track,
        release->discs.get_count(), disc->tracks.get_count()) &&
        static_cast<bool>(disc->tracks[mapping.discogs_track]);
}
} // namespace

TagWriter::TagWriter(file_info_manager_ptr finfo_manager, Release_ptr release) : m_finfo_manager(finfo_manager), release(release), tag_results_mask_mode(PreView::Undef) {

	pfc::string8 buffer;
	buffer << "[%" << "track" << "%]";
	static_api_ptr_t<titleformat_compiler>()->compile_force(m_track_script, buffer.c_str());
}

Release_ptr TagWriter::GetRelease() {
	return release;
}

const t_size TagWriter::GetArtCount(art_src artsrc) {
	if (!release) {
		return 0;
	}
	if (artsrc == art_src::alb) return release->images.get_count();
	else return get_artists_art_count();
}

const pfc::array_t<ReleaseArtist_ptr> TagWriter::GetArtists() {
	if (!release) {
		return pfc::array_t<ReleaseArtist_ptr>{};
	}
	else {
		return release->artists;
	}
}

const t_size TagWriter::get_artists_art_count() {
	if (!release) {
		return 0;
	}
	size_t res = release->images.get_count();
	for (ReleaseArtist_ptr wra : release->artists) {
		res += wra->full_artist->images.get_count();
	}
	return res;
}

bool TagWriter::Staging_Results() {
	for (const tag_result_ptr wr : tag_results) {
		if (wr->result_approved) {
			return true;
		}
	}
	for (const tag_result_ptr wr : tag_results) {
        if (discogger_write_safety::has_any_user_approval(wr->r_usr_approved)) {
            return true;
        }
    }

	return false;
}

void TagWriter::ResetMask() {
	tag_results_mask = {};
	tag_results_mask_force_wu = false;
	tag_results_mask_mode = PreView::Undef;
}


bool TagWriter::matching_release_tree_ready() const {
    if (!release || !m_finfo_manager || !m_finfo_manager->items.get_count()) return false;
    const size_t discs = release->discs.get_count();
    if (!discs || !discogger_result_alignment::representable_track_coordinate(discs - 1)) return false;
    size_t total = 0;
    for (size_t d = 0; d < discs; ++d) {
        const auto& disc = release->discs[d];
        if (!disc) return false;
        const size_t tracks = disc->tracks.get_count();
        if (!tracks || !discogger_result_alignment::representable_track_coordinate(tracks - 1) ||
            tracks > (std::numeric_limits<size_t>::max)() - total) return false;
        total += tracks;
        for (size_t t = 0; t < tracks; ++t) if (!disc->tracks[t]) return false;
    }
    return total != 0;
}

matching_file_snapshot TagWriter::capture_matching_files(const metadb_handle_list& items) const {
    matching_file_snapshot snapshot;
    const size_t count = items.get_count();
    snapshot.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const auto& item = items[i];
        auto info = std::make_unique<file_info_impl>();
        if (!item || !item->get_info(*info)) info.reset();
        snapshot.emplace_back(std::move(info));
    }
    return snapshot;
}

void TagWriter::match_tracks() {
    // Publish one fully checked candidate. A late disc-hint conflict must
    // disable every approval, including those supplied by duration matching.
    using discogger_match_policy::review_reason;
    // Invalidate prior approvals even if capture/allocation/routing throws.
    m_match_status = MATCH_FAIL;
    m_match_review_reason = review_reason::insufficient;
    m_match_review.clear();
    m_match_review_release_id.clear();
    m_track_mappings.force_reset();
    if (!matching_release_tree_ready()) return;
    track_mappings_list_type candidate;
    auto reason = review_reason::none;
    // Keep the exact handles used by the same metadata snapshot for review.
    const metadb_handle_list matching_items = m_finfo_manager->items;
    const auto snapshot = capture_matching_files(matching_items);
    int status = route_discogs_track_order(candidate, reason, snapshot);
    const auto action = discogger_match_policy::for_status(status, MATCH_SUCCESS, MATCH_ASSUME);
    if (action == discogger_match_policy::action::assume) {
        // Only an explicitly configured assumption may use list order.
        if (!release) status = MATCH_FAIL;
        else {
            size_t ordinal = 0;
            for (size_t d = 0; d < release->discs.get_count(); ++d) {
                for (size_t t = 0; t < release->discs[d]->tracks.get_count(); ++t) {
                    if (ordinal >= candidate.get_count()) { status = MATCH_FAIL; break; }
                    if (!discogger_result_alignment::representable_track_coordinate(d) ||
                        !discogger_result_alignment::representable_track_coordinate(t)) {
                        status = MATCH_FAIL;
                        break;
                    }
                    auto& tm = candidate[ordinal++];
                    tm.enabled = true;
                    tm.basis = discogger_match_policy::match_basis::assumed_order;
                    tm.discogs_disc = static_cast<int>(d);
                    tm.discogs_track = static_cast<int>(t);
                }
            }
        }
    }
    if ((action == discogger_match_policy::action::preserve ||
         action == discogger_match_policy::action::assume) && status != MATCH_FAIL &&
        CONF.match_tracks_using_number && !numbered_release_hints_match(candidate, snapshot)) {
        reason = review_reason::numbering;
        status = MATCH_FAIL;
    }
    // Number, duration and explicitly assumed order cannot erase a known
    // different mix of the same track. Manual mapping remains available.
    if ((status == MATCH_SUCCESS || status == MATCH_ASSUME) &&
        conflicting_track_version_hints(candidate, snapshot)) {
        reason = review_reason::version;
        status = MATCH_FAIL;
    }
    if ((status == MATCH_SUCCESS || status == MATCH_ASSUME) &&
        !compatible_local_release_hints(candidate, reason, snapshot)) {
        status = MATCH_FAIL;
    }
    // A definite other-track title is contradictory evidence, regardless of
    // which automatic route produced the otherwise admissible candidate.
    // Keep established number, mix and edition veto priority.
    if ((status == MATCH_SUCCESS || status == MATCH_ASSUME) &&
        conflicting_track_title_hints(candidate, snapshot)) {
        reason = review_reason::title;
        status = MATCH_FAIL;
    }
    if (discogger_match_policy::for_status(status, MATCH_SUCCESS, MATCH_ASSUME) ==
        discogger_match_policy::action::disable) {
        for (size_t i = 0; i < candidate.get_count(); ++i) {
            candidate[i].enabled = false;
            candidate[i].basis = discogger_match_policy::match_basis::none;
        }
    } else if (status == MATCH_SUCCESS || status == MATCH_ASSUME) {
        // Record only the finally admitted pairing, after every veto.
        // Lack of optional review storage must not grant or revoke matching.
        try {
            std::vector<match_review_record> records(snapshot.size());
            for (const auto& mapping : candidate) {
                if (!mapping.enabled || !valid_enabled_track_mapping(release, mapping, records.size())) continue;
                auto& record = records[mapping.file_index];
                record.file = matching_items[mapping.file_index];
                record.target = release->discs[mapping.discogs_disc]->tracks[mapping.discogs_track];
                record.disc = mapping.discogs_disc;
                record.track = mapping.discogs_track;
                record.basis = mapping.basis;
            }
            m_match_review_release_id = release->id.c_str();
            m_match_review.swap(records);
        } catch (const std::bad_alloc&) {
            m_match_review.clear();
            m_match_review_release_id.clear();
        }
    }
    m_track_mappings = std::move(candidate);
    m_match_status = status;
    m_match_review_reason = reason;
}

bool TagWriter::numbered_release_hints_match(const track_mappings_list_type& mappings, const matching_file_snapshot& snapshot) {
    // Missing positions do not erase independent disc/edition counter hints.
    const size_t release_tracks = release ? release->get_total_track_count() : 0;
    const size_t release_discs = release ? release->discs.get_count() : 0;
    for (size_t i = 0; i < mappings.get_count(); ++i) {
        const auto& mapping = mappings[i];
        if (!mapping.enabled || !valid_enabled_track_mapping(
                release, mapping, snapshot.size())) return false;
        const auto& captured = snapshot[mapping.file_index];
        if (!captured) return false;
        const auto& info = *captured;
        const auto& target_disc = release->discs[mapping.discogs_disc];
        const char* disc_value = info.meta_get("DISCNUMBER", 0);
        int disc = 0;
        if (disc_value) {
            int total = 0;
            if (info.meta_get_count_by_name("DISCNUMBER") != 1 ||
                !discogger_number_matching::parse_number(disc_value, disc, &total) ||
                target_disc->disc_number != disc ||
                (total && !discogger_number_matching::disc_total_matches(total, release_discs)))
                return false;
        }
        const char* track_value = info.meta_get("TRACKNUMBER", 0);
        if (track_value) {
            int track = 0, total = 0;
            if (info.meta_get_count_by_name("TRACKNUMBER") != 1 ||
                !discogger_number_matching::parse_number(track_value, track, &total) ||
                (total && !discogger_number_matching::track_total_matches(
                    total, release_tracks, target_disc->tracks.get_count()))) return false;
            // Duration-resolved ambiguous numbering must still identify this
            // exact target, including absolute and per-disc numbering rules.
            size_t absolute = static_cast<size_t>(mapping.discogs_track) + 1;
            for (size_t d = 0; d < static_cast<size_t>(mapping.discogs_disc); ++d) {
                if (!release->discs[d]) return false;
                const size_t count = release->discs[d]->tracks.get_count();
                if (count > (std::numeric_limits<size_t>::max)() - absolute) return false;
                absolute += count;
            }
            const auto& target = target_disc->tracks[mapping.discogs_track];
            if (!discogger_number_matching::matches_position(disc, track, target_disc->disc_number,
                    target->track_number, target->disc_track_number, absolute)) return false;
        }
        const auto total_matches = [&](const char* name, bool discs) {
            const char* value = info.meta_get(name, 0);
            if (!value) return true;
            int total = 0;
            if (info.meta_get_count_by_name(name) != 1 ||
                !discogger_number_matching::parse_total(value, total)) return false;
            return discs ? discogger_number_matching::disc_total_matches(total, release_discs) :
                discogger_number_matching::track_total_matches(
                    total, release_tracks, target_disc->tracks.get_count());
        };
        if (!total_matches("TOTALTRACKS", false) || !total_matches("TOTALDISCS", true)) return false;
    }
    return true;
}

bool TagWriter::compatible_local_release_hints(const track_mappings_list_type& mappings,
                                               discogger_match_policy::review_reason& reason, const matching_file_snapshot& snapshot) {
    using discogger_match_policy::review_reason;
    reason = review_reason::release_id;
    if (!release || !m_finfo_manager) return false;
    const size_t files = snapshot.size();
    // Only the loaded concrete release supplies edition fields. Search
    // summary formats/catalog strings are not authoritative label metadata.
    discogger_search::edition_catalogs catalogs;
    if (release->loaded) {
        for (size_t i = 0; i < release->labels.get_count(); ++i) {
            const auto& label = release->labels[i];
            if (label) catalogs.observe(label->catalog.c_str());
        }
    }
    bool edition_conflict = false;
    for (size_t i = 0; i < mappings.get_count(); ++i) {
        const auto& mapping = mappings[i];
        if (!mapping.enabled || !valid_enabled_track_mapping(release, mapping, files))
            return false;
        const auto& captured = snapshot[mapping.file_index];
        if (!captured) return false;
        const auto& info = *captured;
        const size_t count = info.meta_get_count_by_name("DISCOGS_RELEASE_ID");
        if (!discogger_search::compatible_local_release_id(release->id.c_str(), count,
                count ? info.meta_get("DISCOGS_RELEASE_ID", 0) : nullptr))
            return false;
        const size_t master_count = info.meta_get_count_by_name("DISCOGS_MASTER_RELEASE_ID");
        // The default mapping serializes a missing master as literal zero.
        // Accept this sentinel only with a verified concrete release ID.
        const auto local_master = master_count ? info.meta_get("DISCOGS_MASTER_RELEASE_ID", 0) : nullptr;
        const bool absent_master = release->loaded && count == 1 && master_count == 1 &&
            local_master && std::strcmp(local_master, "0") == 0 &&
            (!release->master_id.get_length() || release->master_id.equals("0"));
        if (!absent_master && !discogger_search::compatible_local_release_id(
                release->master_id.c_str(), master_count, local_master))
            edition_conflict = true;
        const auto scalar = [&](const char* field, const char* remote, bool year) {
            const size_t n = info.meta_get_count_by_name(field);
            return discogger_search::compatible_edition_scalar(
                release->loaded ? remote : "", n, n ? info.meta_get(field, 0) : nullptr, year);
        };
        if (!scalar("DISCOGS_COUNTRY", release->country.c_str(), false) ||
            !scalar("DISCOGS_RELEASE_YEAR", release->release_year.c_str(), true))
            edition_conflict = true;
        const size_t catalog_count = info.meta_get_count_by_name("DISCOGS_CATALOG");
        for (size_t j = 0; j < catalog_count; ++j)
            if (!catalogs.compatible(info.meta_get("DISCOGS_CATALOG", j))) edition_conflict = true;
        // Continue through every row so an explicit concrete release-ID
        // conflict retains priority over a descriptive edition mismatch.
    }
    reason = edition_conflict ? review_reason::edition : review_reason::none;
    return !edition_conflict;
}

bool TagWriter::conflicting_track_version_hints(const track_mappings_list_type& mappings, const matching_file_snapshot& snapshot) {
    if (!m_finfo_manager) return true;
    const size_t files = snapshot.size();
    for (size_t i = 0; i < mappings.get_count(); ++i) {
        const auto& mapping = mappings[i];
        if (!mapping.enabled || !valid_enabled_track_mapping(release, mapping, files))
            return true;
        const auto& captured = snapshot[mapping.file_index];
        // Unavailable metadata must not become positive evidence.
        if (!captured) return true;
        const auto& info = *captured;
        const auto& track = release->discs[mapping.discogs_disc]->tracks[mapping.discogs_track];
        const size_t titles = info.meta_get_count_by_name("TITLE");
        for (size_t j = 0; j < titles; ++j) {
            const char* value = info.meta_get("TITLE", j);
            if (value && discogger_search::explicit_track_version_conflict(value, track->title.c_str()))
                return true;
            for (const char* field : {"REMIX", "VERSION"}) {
                const size_t count = info.meta_get_count_by_name(field);
                for (size_t k=0; k<count; ++k) {
                    const char* hint = info.meta_get(field,k);
                    if (value && hint && discogger_search::separate_version_conflict(value,hint,track->title.c_str()))
                        return true;
                }
            }
        }
    }
    return false;
}

bool TagWriter::conflicting_track_title_hints(const track_mappings_list_type& mappings, const matching_file_snapshot& snapshot) {
    if (!release || !m_finfo_manager) return true;
    const size_t files = snapshot.size();
    std::vector<std::string> titles;
    std::vector<size_t> disc_offsets;
    // Explicit, single track credits only. Album-level artists, aliases,
    // combined/hidden tracks and incomplete provider credits are not evidence.
    struct track_credit {
        std::string title, artist, display_artist, id;
    };
    std::vector<track_credit> credits;
    const auto exact_text = [](const char* text) {
        return discogger_search::ascii_lower(discogger_search::trim_copy(text));
    };
    // Count helper dereferences discs before our null guard. Grow titles only
    // while walking the validated tree below; malformed trees fail closed.
    disc_offsets.reserve(release->discs.get_count());
    for (size_t d = 0; d < release->discs.get_count(); ++d) {
        const auto& disc = release->discs[d];
        if (!disc) return true;
        disc_offsets.push_back(titles.size());
        for (size_t t = 0; t < disc->tracks.get_count(); ++t) {
            const auto& track = disc->tracks[t];
            if (!track) return true;
            titles.emplace_back(track->title.c_str());
            track_credit row;
            row.title = exact_text(track->title.c_str());
            if (release->loaded && track->has_explicit_track_artists && track->artists.get_count() == 1 &&
                !track->hidden_tracks.get_count()) {
                const auto& credit = track->artists[0];
                if (credit && !credit->anv.c_str()[0] && !credit->join.c_str()[0]) {
                    row.artist = exact_text(credit->name.c_str());
                    row.display_artist = exact_text(credit->get_name().get_cvalue().c_str());
                    row.id = discogger_search::canonical_release_id(credit->id.c_str());
                    if (row.artist == "various" || row.artist == "unknown artist" ||
                        row.artist == "no artist") row.artist.clear();
                }
            }
            credits.emplace_back(std::move(row));
        }
    }
    const discogger_search::track_title_identity_index identity(titles);
    for (size_t i = 0; i < mappings.get_count(); ++i) {
        const auto& mapping = mappings[i];
        if (!mapping.enabled || !valid_enabled_track_mapping(release, mapping, files))
            return true;
        const auto& captured = snapshot[mapping.file_index];
        if (!captured) return true;
        const auto& info = *captured;
        // A multi-valued local TITLE does not identify a unique alternative.
        if (info.meta_get_count_by_name("TITLE") != 1) continue;
        const char* local = info.meta_get("TITLE", 0);
        const size_t assigned = disc_offsets[mapping.discogs_disc] + mapping.discogs_track;
        if (local && identity.conflicts(local, assigned)) return true;

        // A duplicate title can still contradict the assigned row when the
        // complete local TITLE + ARTIST pair identifies a different explicit
        // track credit. This is negative evidence only, never a tie-breaker.
        // Compare both raw and actual configured display names: disambiguation
        // suffixes may be removed by the standard writer. A historical local
        // ARTIST_ID can be an inherited or custom-mapped credit; it is not
        // standalone track provenance and cannot grant or deny authority.
        if (!local || info.meta_get_count_by_name("ARTIST") != 1) continue;
        const char* local_artist = info.meta_get("ARTIST", 0);
        if (!local_artist) continue;
        const auto& target = credits[assigned];
        if (target.title.empty() || target.artist.empty() || target.id.empty() ||
            exact_text(local) != target.title) continue;
        const auto artist = exact_text(local_artist);
        if (artist.empty() || artist == target.artist || artist == target.display_artist) continue;
        bool alternative_credit = false;
        bool complete = true;
        for (size_t j = 0; j < credits.size(); ++j) {
            if (j == assigned || credits[j].title != target.title) continue;
            const auto& other = credits[j];
            if (other.artist.empty() || other.id.empty()) { complete = false; break; }
            if (other.artist != artist && other.display_artist != artist) continue;
            // Another spelling of the same Discogs artist is not a conflict.
            if (other.id == target.id) { complete = false; break; }
            alternative_credit = true;
        }
        // Multiple matching alternatives cannot justify the assigned artist.
        // Do not choose among them; require review of the entire candidate.
        if (complete && alternative_credit) return true;
    }
    return false;
}

int TagWriter::route_discogs_track_order(track_mappings_list_type &mappings,
                                        discogger_match_policy::review_reason& reason, const matching_file_snapshot& snapshot) {
    using discogger_match_policy::review_reason;

	if (!m_finfo_manager) {
        reason = review_reason::insufficient;
        return MATCH_FAIL;
    }
    const size_t citems = snapshot.size();
	const size_t ctracks = release ? release->get_total_track_count() : 0;
	const size_t cmappings = ctracks;
	mappings.force_reset();
	mappings.resize(cmappings);
	size_t cf_ndx = 0;
	for (size_t i = 0; i < (release ? release->discs.get_count() : 0); i++) {
		for (size_t j = 0; j < (release ? release->discs[i]->tracks.get_count() : 0); j++) {
			track_mapping& tm = mappings[cf_ndx];
			tm.file_index = cf_ndx < citems ? cf_ndx : -1;
			tm.enabled = false;
			tm.discogs_disc = static_cast<int>(i); // preflight verified native coordinates
			tm.discogs_track = static_cast<int>(j);
			cf_ndx++;
		}
	}
	if (ctracks != citems) {
		return MATCH_FAIL;
	}

	track_mappings_list_type temp;
	temp.set_size(ctracks);
	for (size_t i = 0; i < ctracks; i++) {
		temp[i].file_index = i;		
	}

    // Valid partial numbering constrains known rows; every remaining row
    // must independently obtain a unique, admissible duration match.
    const int numbered = order_tracks_by_number(temp, snapshot);
    if (numbered == MATCH_FAIL) {
        reason = review_reason::numbering;
        return MATCH_FAIL;
    }
    const int duration = order_tracks_by_duration(temp, numbered == MATCH_SUCCESS || numbered == match_partial, snapshot);
    if (duration == MATCH_FAIL) {
        reason = review_reason::duration;
        return MATCH_FAIL;
    }
    if (numbered == MATCH_SUCCESS || duration == MATCH_SUCCESS) {
        mappings = std::move(temp);
        return MATCH_SUCCESS;
    }
    // A partial assignment is not positive evidence for the rest of the
    // selection. Never use assume-sorted to fill in those missing rows.
    if (numbered == match_partial) {
        reason = review_reason::numbering;
        return MATCH_FAIL;
    }
    if (order_tracks_by_assumption(temp) == MATCH_ASSUME) return MATCH_ASSUME;
    reason = review_reason::insufficient;
    return MATCH_FAIL;
}

size_t cost(size_t **m, size_t n) {
	size_t r = 0;
	for (size_t i = 0; i < n; i++) {
		r += m[i][i];
	}
	return r;
}

void copy(size_t **s, size_t **d, size_t n) {
	for (size_t i = 0; i < n; i++) {
		for (size_t j = 0; j < n; j++) {
			d[i][j] = s[i][j];
		}
	}
}

int TagWriter::order_tracks_by_duration(track_mappings_list_type &mappings, bool numbered, const matching_file_snapshot& snapshot) {
    if (!CONF.match_tracks_using_duration || !release) return MATCH_NA;
    const size_t citems = snapshot.size();
    const size_t ctracks = release->get_total_track_count();

    // Validate and snapshot every release duration before applicability or
    // scoring. Negative hidden durations must not be treated as missing data.
    bool known_duration = false;
    std::vector<int> track_lengths;
    std::vector<std::string> track_titles;
    std::vector<std::pair<size_t, size_t>> positions;
    track_lengths.reserve(ctracks);
    track_titles.reserve(ctracks);
    positions.reserve(ctracks);
    std::vector<size_t> position_offsets;
    position_offsets.reserve(release->discs.get_size());
    for (size_t d = 0; d < release->discs.get_size(); ++d) {
        const ReleaseDisc_ptr& disc = release->discs[d];
        if (!disc) return MATCH_FAIL;
        position_offsets.push_back(positions.size());
        for (size_t j = 0; j < disc->tracks.get_size(); ++j) {
            const ReleaseTrack_ptr& track = disc->tracks[j];
            int seconds = 0;
            if (!track || !track->try_duration_seconds(seconds))
                return MATCH_FAIL;
            known_duration = known_duration || track->discogs_duration_seconds != 0;
            track_lengths.push_back(seconds);
            track_titles.emplace_back(track->title.c_str());
            positions.emplace_back(d, j);
        }
    }
    // Preserve the existing absence policy: no main-track durations means
    // this matcher is inapplicable, not evidence for a duration assignment.
    if (!known_duration) return MATCH_NA;
    if (citems == 0 || citems != ctracks) return MATCH_FAIL;
    size_t max_delta = 0, total_delta = 0;
    if (!discogger_matching::duration_budget(citems, max_delta)) return MATCH_FAIL;
    std::vector<bool> claimed(ctracks, false);
    const discogger_search::track_title_identity_index title_identity(track_titles);
    // DG-R2-F002: when complete exact titles and independent numbered or
    // explicit artist evidence are available, solve the whole candidate
    // graph. A closer duration is not a veto against a different, uniquely
    // identified track within the existing per-track tolerance.
    const auto joint = [&]() {
        using namespace discogger_matching;
        if (citems > manual_review_limit) return joint_assignment_result::unavailable;
        const auto normalized = [](const char* value) {
            return discogger_search::ascii_lower(discogger_search::trim_copy(value));
        };
        struct explicit_credit { std::string raw, display, id; };
        std::vector<explicit_credit> credits(citems);
        std::vector<std::string> exact_titles, folded_titles;
        exact_titles.reserve(citems);
        folded_titles.reserve(citems);
        for (size_t j = 0; j < citems; ++j) {
            const auto& track = release->discs[positions[j].first]->tracks[positions[j].second];
            exact_titles.push_back(normalized(track->title.c_str()));
            folded_titles.push_back(discogger_search::fold_title_words(exact_titles.back()));
            if (folded_titles.back().empty()) return joint_assignment_result::unavailable;
            if (!release->loaded || !track->has_explicit_track_artists ||
                track->artists.get_count() != 1 || track->hidden_tracks.get_count()) continue;
            const auto& credit = track->artists[0];
            if (!credit || credit->anv.c_str()[0] || credit->join.c_str()[0]) continue;
            auto raw = normalized(credit->name.c_str());
            auto id = discogger_search::canonical_release_id(credit->id.c_str());
            if (raw.empty() || id.empty() || raw == "various" || raw == "unknown artist" ||
                raw == "no artist") continue;
            credits[j] = {std::move(raw), normalized(credit->get_name().get_cvalue().c_str()), std::move(id)};
        }
        std::vector<std::vector<size_t>> edges(citems);
        std::vector<discogger_match_policy::match_basis> joint_bases(citems);
        bool independent_evidence = numbered;
        track_mappings_list_type single;
        single.set_size(1);
        for (size_t i = 0; i < citems; ++i) {
            const auto& captured = snapshot[i];
            int file_length = 0;
            if (!captured || !rounded_duration(captured->get_length(), file_length) ||
                captured->meta_get_count_by_name("TITLE") != 1)
                return joint_assignment_result::unavailable;
            const char* local_title = captured->meta_get("TITLE", 0);
            if (!local_title) return joint_assignment_result::unavailable;
            const auto title = normalized(local_title);
            const auto folded = discogger_search::fold_title_words(title);
            if (folded.empty()) return joint_assignment_result::unavailable;
            const size_t exact = title_identity.unique_exact(local_title);
            bool duplicate_credit = exact == static_cast<size_t>(-1);
            std::string artist;
            if (duplicate_credit) {
                // Only exact duplicate titles with complete explicit credits
                // can use the artist constraint. Prefix/fold collisions,
                // aliases and inherited album credits cannot supply authority.
                if (captured->meta_get_count_by_name("ARTIST") != 1)
                    return joint_assignment_result::unavailable;
                const char* local_artist = captured->meta_get("ARTIST", 0);
                if (!local_artist || (artist = normalized(local_artist)).empty())
                    return joint_assignment_result::unavailable;
                std::set<std::string> duplicate_ids;
                const auto prefix = [](const std::string& a, const std::string& b) {
                    return a.size() < b.size() && b.compare(0, a.size(), a) == 0 && b[a.size()] == ' ';
                };
                for (size_t j = 0; j < citems; ++j) {
                    if (folded_titles[j] != folded && !prefix(folded_titles[j], folded) &&
                        !prefix(folded, folded_titles[j])) continue;
                    // Alternate spellings of a single Discogs identity
                    // are not distinct credits. Require separate identities.
                    if (exact_titles[j] != title || credits[j].id.empty() ||
                        !duplicate_ids.insert(credits[j].id).second)
                        return joint_assignment_result::unavailable;
                }
                if (duplicate_ids.size() < 2) return joint_assignment_result::unavailable;
                // Require a genuine distinguishing artist, not merely an
                // identical display spelling on every duplicate row.
                bool agrees = false, differs = false;
                for (size_t j = 0; j < citems; ++j) {
                    if (exact_titles[j] != title) continue;
                    const bool same = artist == credits[j].raw || artist == credits[j].display;
                    agrees = agrees || same;
                    differs = differs || !same;
                }
                if (!agrees || !differs) return joint_assignment_result::unavailable;
                independent_evidence = true;
            }
            joint_bases[i] = duplicate_credit ?
                discogger_match_policy::match_basis::joint_title_artist :
                discogger_match_policy::match_basis::joint_title_duration;
            for (size_t j = 0; j < citems; ++j) {
                if (duplicate_credit) {
                    if (exact_titles[j] != title ||
                        (credits[j].raw != artist && credits[j].display != artist)) continue;
                } else if (j != exact) continue;
                if (!track_duration_admissible(file_length, track_lengths[j]) ||
                    discogger_search::explicit_track_version_conflict(local_title, track_titles[j])) continue;
                auto& edge = single[0];
                edge.file_index = i;
                edge.enabled = true;
                edge.discogs_disc = static_cast<int>(positions[j].first);
                edge.discogs_track = static_cast<int>(positions[j].second);
                if (CONF.match_tracks_using_number && !numbered_release_hints_match(single, snapshot)) continue;
                edges[i].push_back(j);
            }
        }
        if (!independent_evidence) return joint_assignment_result::unavailable;
        std::vector<size_t> assignment;
        const auto result = unique_complete_assignment(edges, assignment);
        if (result == joint_assignment_result::unique) {
            for (size_t i = 0; i < citems; ++i) {
                mappings[i].enabled = true;
                mappings[i].discogs_disc = static_cast<int>(positions[assignment[i]].first);
                mappings[i].discogs_track = static_cast<int>(positions[assignment[i]].second);
                mappings[i].basis = joint_bases[i];
            }
        }
        return result;
    }();
    if (joint == discogger_matching::joint_assignment_result::unique) return MATCH_SUCCESS;
    if (joint == discogger_matching::joint_assignment_result::ambiguous) return MATCH_FAIL;
    // Unavailable or incompatible stronger evidence retains the existing
    // conservative route and its established final conflict diagnostics.
    std::vector<int> deltas;
    deltas.reserve(ctracks);
    for (size_t i = 0; i < citems; ++i) {
        const auto& captured = snapshot[i];
        int file_length = 0;
        if (!captured || !discogger_matching::rounded_duration(captured->get_length(), file_length))
            return MATCH_FAIL;
        deltas.clear();
        for (const int length : track_lengths) {
            int difference = 0;
            if (!discogger_matching::duration_difference(file_length, length, difference))
                return MATCH_FAIL;
            deltas.push_back(difference);
        }
        size_t selected = static_cast<size_t>(-1);
        auto basis = discogger_match_policy::match_basis::duration;
        if (numbered && mappings[i].enabled) {
            basis = discogger_match_policy::match_basis::number_duration;
            const auto& mapping = mappings[i];
            if (mapping.file_index != i ||
                !valid_enabled_track_mapping(release, mapping, citems)) return MATCH_FAIL;
            selected = position_offsets[static_cast<size_t>(mapping.discogs_disc)] +
                static_cast<size_t>(mapping.discogs_track);
            selected = discogger_matching::numbered_nearest(deltas, claimed, selected);
        } else {
            selected = discogger_matching::unique_nearest_unclaimed(deltas, claimed);
            if (selected == static_cast<size_t>(-1)) {
                // Use a single full local title only to resolve an otherwise
                // unresolved duration tie; never choose a more distant track.
                const auto& info = *captured;
                if (info.meta_get_count_by_name("TITLE") == 1) {
                    const char* title = info.meta_get("TITLE", 0);
                    if (title) {
                        const size_t exact = title_identity.unique_exact(title);
                        selected = discogger_matching::numbered_nearest(deltas, claimed, exact);
                        if (selected != static_cast<size_t>(-1))
                            basis = discogger_match_policy::match_basis::duration_title;
                    }
                }
            }
        }
        if (selected == static_cast<size_t>(-1) || selected >= positions.size()) return MATCH_FAIL;
        // An album-wide tolerance must not hide a single conflicting mix.
        // Partial missing or zero-length evidence cannot approve a track.
        if (!discogger_matching::track_duration_admissible(file_length, track_lengths[selected]))
            return MATCH_FAIL;
        if (!discogger_matching::add_duration_difference(
                static_cast<size_t>(deltas[selected]), max_delta, total_delta)) return MATCH_FAIL;
        claimed[selected] = true;
        mappings[i].enabled = true;
        mappings[i].discogs_disc = positions[selected].first;
        mappings[i].discogs_track = positions[selected].second;
        mappings[i].basis = basis;
    }
    return MATCH_SUCCESS;
}

int TagWriter::order_tracks_by_number(track_mappings_list_type &mappings, const matching_file_snapshot& snapshot) {
    if (!CONF.match_tracks_using_number) return MATCH_NA;
    if (!release || !m_finfo_manager) return MATCH_FAIL;

    const size_t citems = snapshot.size();
    size_t missing = 0, ambiguous = 0;
    // Small releases are cheaper to scan. Count usable inputs before
    // building a per-call index so sparse selections avoid setup cost.
    constexpr size_t index_threshold = 256;
    bool indexed = false;
    discogger_number_matching::position_index numbers;
    if (citems >= index_threshold) {
        size_t present = 0;
        for (const auto& entry : snapshot) {
            if (entry && entry->meta_get("TRACKNUMBER", 0) && ++present == index_threshold) {
                indexed = true;
                break;
            }
        }
        if (indexed) {
            numbers.reserve(citems);
            size_t ordinal = 0;
            for (size_t d = 0; d < release->discs.get_size(); ++d) {
                const auto& part = release->discs[d];
                if (!part) return MATCH_FAIL;
                for (size_t j = 0; j < part->tracks.get_size(); ++j) {
                    const auto& row = part->tracks[j];
                    if (!row) return MATCH_FAIL;
                    numbers.add(part->disc_number, row->track_number,
                        row->disc_track_number, ++ordinal, d, j);
                }
            }
        }
    }
    // One byte per release position. No per-match tree nodes or repeated
    // scans of previously assigned files. Only unique matches reach this gate.
    std::vector<unsigned char> used;
    used.reserve(citems);
    for (size_t i = 0; i < citems; ++i) {
        const auto& captured = snapshot[i];
        if (!captured) return MATCH_FAIL;
        const auto& finfo = *captured;

        // Missing numbering may use the explicitly configured assumption.
        // Present but malformed/multivalued numbering must never be discarded
        // as missing, nor accepted merely because it starts with a digit.
        if (finfo.meta_get_count_by_name("DISCNUMBER") > 1 ||
            finfo.meta_get_count_by_name("TRACKNUMBER") > 1) return MATCH_FAIL;
        const char* disc_number_s = finfo.meta_get("DISCNUMBER", 0);
        const char* track_number_s = finfo.meta_get("TRACKNUMBER", 0);
        int disc_number = 0, track_number = 0;
        if (disc_number_s && !discogger_number_matching::parse_number(disc_number_s, disc_number))
            return MATCH_FAIL;
        if (!track_number_s) {
            ++missing;
            continue;
        }
        if (!discogger_number_matching::parse_number(track_number_s, track_number))
            return MATCH_FAIL;

        discogger_number_matching::unique_number_match match;
        if (indexed) {
            match = numbers.find(disc_number, track_number);
        } else {
            size_t absolute_track_number = 0;
            for (size_t d = 0; d < release->discs.get_size(); ++d) {
                const ReleaseDisc_ptr& disc = release->discs[d];
                if (!disc) return MATCH_FAIL;
                for (size_t j = 0; j < disc->tracks.get_size(); ++j) {
                    const ReleaseTrack_ptr& track = disc->tracks[j];
                    if (!track) return MATCH_FAIL;
                    ++absolute_track_number;
                    match.consider(disc_number, track_number, disc->disc_number,
                        track->track_number, track->disc_track_number,
                        absolute_track_number, d, j);
                }
            }
        }

        // Never select the first numbered hit. Defer only ambiguity to
        // independently unique durations and recheck the selected position.
        // Unlike missing-all numbering, this cannot use assumed order.
        if (match.ambiguous()) {
            ++ambiguous;
            continue;
        }
        // Explicit numbering that identifies no release track is conflicting
        // evidence, not permission to fall back to positional approval.
        if (!match.unique()) return MATCH_FAIL;
        const size_t disc_index = match.disc_index();
        const size_t track_index = match.track_index();
        const size_t ordinal = match.ordinal();
        if (!ordinal) return MATCH_FAIL;
        if (ordinal > used.size()) used.resize(ordinal);
        if (used[ordinal - 1]) return MATCH_FAIL;
        used[ordinal - 1] = 1;
        mappings[i].enabled = true;
        mappings[i].discogs_disc = disc_index;
        mappings[i].discogs_track = track_index;
        mappings[i].basis = discogger_match_policy::match_basis::number;
    }
    if (missing == citems) return MATCH_NA;
    if (missing || ambiguous) return match_partial;
    return MATCH_SUCCESS;
}

int TagWriter::order_tracks_by_assumption(track_mappings_list_type &mappings) {
	if (!CONF.assume_tracks_sorted) {
		return MATCH_NA;
	}
	return MATCH_ASSUME;
}

bool check_multiple_results(pfc::array_t<string_encoded_array> where, string_encoded_array what) {
	for (size_t k = 0; k < where.get_size(); k++) {
		if (where[k].get_cvalue() != what.get_cvalue()) {
			return true;
		}
	}
	return false;
}

void TagWriter::generate_tags(tag_mapping_list_type* alt_mappings, threaded_process_status& p_status, abort_callback& p_abort) {

	atm_tag_results_ready = false;
    if (!m_finfo_manager || !release)
        throw foo_discogs_exception("Tag generation stopped: missing release or file context.");
    // A previous attempted commit revoked the physical source snapshot.
    // The generation task holds its own lease and is admitted only after
    // all asynchronous physical writer/artwork owners have released theirs.
    const bool reload = PreviewReloadRequired();
    if (reload) {
        if (discogger_write_safety::physical_write_gate().busy())
            throw foo_discogs_exception("Reload stopped: physical writing is still active.");
        p_abort.check();
        if (!m_finfo_manager->read_infos())
            throw foo_discogs_exception("Reload stopped: complete physical tags could not be read. No new approval.");
        p_abort.check();
    }
    // Check every enabled mapping before evaluating a formatting script.
    // A partial preview must never silently shift approvals to other tracks.
    for (size_t i = 0; i < m_track_mappings.get_count(); ++i) {
        const auto& mapping = m_track_mappings[i];
        if (mapping.enabled && !valid_enabled_track_mapping(
                release, mapping, m_finfo_manager->get_item_count()))
            throw foo_discogs_exception("Tag generation stopped: stale or invalid Discogs track mapping.");
    }

	auto masksize = tag_results_mask.size();

	// CAN NOT PROPERLY CALCUALTE WHICH RESULTS TO UPDATE
	// IN MASKED MODE SO FALSE FOR NOW:

	masksize = false;

	auto mask_left = 0;
	size_t mask_count_enabled = 0;

	std::vector<GUID> vmaskguids;

	if (tag_results.get_count() && masksize) {
		size_t fpos = 0;
		while ((fpos = tag_results_mask.find_first(true, fpos, masksize)) < masksize) {
			auto dbg = tag_results[fpos];
			vmaskguids.emplace_back(dbg->tag_entry->guid_tag);
			++fpos;
		}
		mask_left = vmaskguids.size();
		mask_count_enabled = 0;
	}
	else {
		tag_results.force_reset();
		//will_modify = false;
	}

	pfc::array_t<persistent_store> track_stores;
	for (size_t j = 0; j < m_track_mappings.get_count(); j++) {
		track_stores.append_single(persistent_store());
	}

	persistent_store prompt_store;

    // Own complete mapping values until preview approval and physical commit finish.
    // The active cfg_objList returns values, not stable references.
    if (alt_mappings) m_mapping_snapshot.from_list(*alt_mappings);
    else m_mapping_snapshot.from_config(TAGS);

	size_t lkey = encode_mr(0, release ? atoi(release->master_id): 0);
	MasterRelease_ptr master = discogs_interface->get_master_release(lkey);

	for (size_t wtags = 0; wtags < m_mapping_snapshot.size(); wtags++) {

		const tag_mapping_entry& entry = m_mapping_snapshot.at(wtags);

		if ((entry.enable_write) || (entry.enable_update)) {


			if (masksize) {

				++mask_count_enabled;

				if (!mask_left) {
					break;
				}

				bool bskip = false;

				GUID guid_wtag = entry.guid_tag;

				auto found_it = std::find_if(vmaskguids.begin(), vmaskguids.end(), [&](const GUID& elem) {
					return pfc::guid_equal(elem, guid_wtag);
					});

				//todo: protected to mask
				if (found_it == vmaskguids.end()) {
					continue;
				}

				--mask_left;
			}

			tag_result_ptr result = std::make_shared<tag_result>();

			bool multiple_results = false;
			bool multiple_old_results = false;

			for (size_t wtracks = 0; wtracks < m_track_mappings.get_count(); wtracks++) {
				const track_mapping& mapping = m_track_mappings[wtracks];

				bool token_added = false;
				bool meta_changed = false;

				if (!mapping.enabled) {
					continue;
				}

				size_t file_index = mapping.file_index;
				int disc_index = mapping.discogs_disc;
				int trac_index = mapping.discogs_track;

				metadb_handle_ptr item = nullptr;

				try {
                    // Failed lookups must abort generation, not silently omit
                    // a row and allow approvals to shift to the next file.
                    item = m_finfo_manager->get_item_handle(file_index);
                }
                catch (const std::exception& e) {
                    foo_discogs_exception ex;
                    ex << "Tag generation stopped: cannot load selected file [" << e.what() << "]";
                    throw ex;
                }
                if (!item)
                    throw foo_discogs_exception("Tag generation stopped: missing selected file handle.");
				file_info& info = m_finfo_manager->get_item(file_index);

				const ReleaseDisc_ptr& disc = release->discs[disc_index];
				const ReleaseTrack_ptr& track = disc->tracks[trac_index];

				titleformat_hook_impl_multiformat hook(p_status, &master, &release, &disc, &track, &info, &track_stores[wtracks], &prompt_store, g_pprompt_dlg);
				hook.set_files(m_finfo_manager);

				pfc::string8 str;
				try {
					entry.formatting_script->run_hook(item->get_location(), &info, &hook, str, nullptr);
					string_encoded_array value(str);

					if (!multiple_results) {
						for (size_t k = 0; k < result->value.get_size(); k++) {
							if (result->value[k].get_cvalue() != value.get_cvalue()) {
								multiple_results = true;
								break;
							}
						}
					}
					result->value.append_single(value);
				}
				catch (http_404_exception&) {
                    // Never append approval rows for a tag whose value failed
                    // to generate: truncated rows could target the wrong file.
                    throw foo_discogs_exception("Tag generation stopped: Discogs resource missing (HTTP 404).");
                }
				catch (foo_discogs_exception& e) {
					foo_discogs_exception ex;
					ex << "Error generating tag " << entry.tag_name << " [" << e.what() << "] for file " << item->get_path();
					throw ex;
				}
				try {

					const size_t old_count = info.meta_get_count_by_name(entry.tag_name);
					string_encoded_array old_value;

					// APPROVING 1/2 (count based)

					if (old_count == 0) {

						//note: does not approve replacing empty val with another empty val
						bool approved;
						string_encoded_array newvalue(result->value[result->value.get_count() - 1]);

						approved = !newvalue.has_blank() && entry.enable_write;
						result->r_approved.append_single(approved);
						token_added = true;

					}
					else {
						if (old_count == 1) {
							old_value.set_value(info.meta_get(entry.tag_name, 0));
						}
						else {
							for (size_t i = 0; i < old_count; i++) {
								old_value.append_item(info.meta_get(entry.tag_name, i));
							}
						}
					}

					old_value.encode();

					if (!multiple_old_results) {
						for (size_t k = 0; k < result->old_value.get_size(); k++) {
							if (result->old_value[k].get_cvalue() != old_value.get_cvalue()) {
								multiple_old_results = true;
								break;
							}
						}
					}

					result->old_value.append_single(old_value);

					meta_changed = false;
					const int last_val_ndx = result->value.get_count() - 1;
					string_encoded_array newvalue(result->value[last_val_ndx]);
					string_encoded_array oldvalue(result->old_value[last_val_ndx]);
					meta_changed = oldvalue.has_diffs(newvalue);
					result->changed |= meta_changed;

					// SUBITEMS APPROVING 2/2 (change based)

					if (!token_added) {
						result->r_approved.append_single(meta_changed && entry.enable_update);
					}
					else {
						PFC_ASSERT(old_count == 0);
					}
					result->result_approved |= result->r_approved[result->r_approved.get_count() - 1];
				}
				catch (std::exception& e) {
					foo_discogs_exception ex;
					ex << "Error reading tag " << entry.tag_name << " [" << e.what() << "] for file " << item->get_path();
					throw ex;
				}
			} //tracks

			if (!multiple_results) {
				result->value.set_size_discard(1);
			}
			if (!multiple_old_results) {
				result->old_value.set_size_discard(1);
			}

			result->tag_entry_owner = m_mapping_snapshot.share_at(wtags);
            result->tag_entry = result->tag_entry_owner.get();

			if (masksize) {
				tag_results[mask_count_enabled] = std::move(result);
			}
			else {
				tag_results.append_single(std::move(result));
			}
		} //write or update enabled
	} //walk tracks

    p_abort.check();
    if (reload) m_preview_reload_required.store(false);
	atm_tag_results_ready = true;
}


void check_mem(const tag_mapping_entry* tag_entry, const string_encoded_array* value) {
	if (STR_EQUAL(tag_entry->tag_name, TAG_ARTIST_ID) ||
		STR_EQUAL(tag_entry->tag_name, TAG_RELEASE_ID)) {

		bool berror = false;
		std::string buffer;
		if (value->has_array()) {
			for (size_t i = 0; i < value->get_citems().get_count(); i++) {
				buffer = value->get_item(i);
				if (berror = !is_number(buffer)) {
					break;
				}
			}
		}
		else {
			buffer = value->print().c_str();
			berror = !is_number(buffer);
		}
		if (berror) {
			foo_discogs_exception e("foo_discogger rejected an attempt to write invalid tag values");
			log_msg(e.what());
			throw e;
		}
	}
}

struct write_tag_nfo {

	metadb_handle_ptr item = nullptr;
	file_info* info;
	tag_mapping_entry entry;
	pfc::string8 tag_value;
	pfc::array_t<string_encoded_array> tag_values_array;
};

bool normal_tag_row_approved(const tag_result& result, size_t row, bool alternate_mode) {
    if (!result.tag_entry || row >= result.r_approved.get_count()) return false;
    if (result.result_approved && result.r_approved[row]) return true;
    if (!result.result_approved && !alternate_mode &&
        STR_EQUAL(TAG_RELEASE_ID, result.tag_entry->tag_name.get_ptr()))
        return !result.tag_entry->enable_write;
    return row < result.r_usr_modded.size() && result.r_usr_modded.get(row) &&
        row < result.r_usr_approved.size() && result.r_usr_approved.get(row);
}

const char* normal_tag_row_plan(const tag_result& result, size_t row,
    size_t enabled_tracks, bool alternate_mode) {
    if (!result.tag_entry || row >= enabled_tracks ||
        !discogger_result_alignment::valid_result_shape(enabled_tracks,
            result.r_approved.get_count(), result.value.get_count(), result.old_value.get_count()))
        return "Review unavailable";
    if (!normal_tag_row_approved(result, row, alternate_mode))
        return "Keep original";
    auto old_value = result.old_value[result.old_value.get_count() == 1 ? 0 : row];
    auto proposed = result.value[result.value.get_count() == 1 ? 0 : row];
    // This is the approval plan, not an assertion about a physical commit.
    // Array flattening and normalization are still performed by the writer.
    if (!old_value.has_diffs(proposed)) return "Approved; same display";
    if (proposed.has_array() || old_value.has_array()) return "Approved; multi-value change";
    if (proposed.has_blank()) return "Approved; remove";
    if (old_value.has_blank()) return "Approved; add";
    return "Approved; replace";
}

tag_result_ptr make_tag_value_draft(const tag_result_ptr& source) {
    if (!source || !source->tag_entry) return {};
    auto draft = std::make_shared<tag_result>();
    draft->tag_entry_owner = source->tag_entry_owner;
    draft->tag_entry = draft->tag_entry_owner ? draft->tag_entry_owner.get() : source->tag_entry;
    draft->value = source->value;
    draft->old_value = source->old_value;
    // Approval belongs exclusively to the committed result. The editor
    // stages value changes and the parent recalculates review on Apply.
    return draft;
}

bool tag_preview_values_equal(const tag_result& lhs, const tag_result& rhs) {
    if (lhs.value.get_count() != rhs.value.get_count()) return false;
    for (size_t i = 0; i < lhs.value.get_count(); ++i) {
        auto a = lhs.value[i];
        auto b = rhs.value[i];
        if (!a.get_cvalue().equals(b.get_cvalue())) return false;
    }
    return true;
}

void process_result(const metadb_handle_ptr item, file_info* info, size_t ndx_track_mappings, const tag_result_ptr& result, bool bhasmask, bool bforce_wu, bool bmasked, bool &bvalidate, write_tag_nfo &out_write_info) {


	string_encoded_array* value;

	bool approved = false;
    if (!bhasmask) {
        approved = normal_tag_row_approved(*result, ndx_track_mappings, CONF.awt_get_alt_mode());
    }
	else if (result->result_approved) {

		approved = result->r_approved[ndx_track_mappings];
		if (!approved) {

			if (result->r_usr_modded.get(ndx_track_mappings)) {
				approved = result->r_usr_approved.get(ndx_track_mappings);
			}
			/*else*/
			if (bhasmask && bforce_wu) {

				auto old_val = result->old_value.get_count() > ndx_track_mappings ? result->old_value[ndx_track_mappings] : result->old_value[0].print();
				auto new_val = result->value.get_count() > ndx_track_mappings ? result->value[ndx_track_mappings] : result->value[0].print();
				bool beq = old_val.print().equals(new_val.print());

				if (!beq) {

					approved = bmasked;
				}
			}
		}
	}
	else {

		bool release_id_mod = STR_EQUAL(TAG_RELEASE_ID, result->tag_entry->tag_name.get_ptr());
		release_id_mod &= !CONF.awt_get_alt_mode();

		if (release_id_mod) {
			if (!(result->tag_entry->enable_write)) {
				approved = true;
			}
		}
		else {
			//todo: rev maybe remove turn else into two sequencial ifs
			if (result->r_usr_modded.get(ndx_track_mappings)) {
				approved = result->r_usr_approved.get(ndx_track_mappings);
			}
			/*else*/
			if (bhasmask && bforce_wu) {

				auto old_val = result->old_value.get_count() > ndx_track_mappings ? result->old_value[ndx_track_mappings] : result->old_value[0].print();
				auto new_val = result->value.get_count() > ndx_track_mappings ? result->value[ndx_track_mappings] : result->value[0].print();
				bool beq = old_val.print().equals(new_val.print());

				if (!beq) {

					approved = bmasked;
				}
			}
		}
	}
	if (approved) {
		if (result->value.get_count() > ndx_track_mappings) {
			value = &(result->value[ndx_track_mappings]);
		}
		else {
			value = &(result->value[0]);
		}

		if (value->has_array()) {

			pfc::string8 catch_mem = value->get_cvalue();
			check_mem(result->tag_entry, value);

			value->limit_depth(1);

			//WRITE
			out_write_info.item = item;
			out_write_info.info = info;
			out_write_info.entry = *(result->tag_entry);
			out_write_info.tag_values_array = value->get_citems();

		}
		else {
			pfc::string8 value_lf;
			value->get_cvalue_lf(value_lf);

			pfc::string8 catch_mem = value_lf;
			check_mem(result->tag_entry, value);

			//WRITE
			out_write_info.item = item;
			out_write_info.info = info;
			out_write_info.entry = *(result->tag_entry);
			out_write_info.tag_value = value_lf;
		}
		bvalidate = true;
	}
}

void TagWriter::write_tags() {
    // Failed or cancelled tag generation must not reuse earlier preview rows,
    // even if the caller bypasses the preview dialog's disabled Write button.
    if (!m_finfo_manager || !ResultsReady())
        throw foo_discogs_exception("Tagging stopped: no complete, current tag preview.");
    // Generator approval rows are indexed only by enabled track mappings.
    // A stale preview, missing result, duplicate physical target, or out-of-
    // range file index must be rejected BEFORE touching any working file_info.
    const size_t file_count = m_finfo_manager->get_item_count();
    size_t enabled_count = 0;
    std::set<size_t> used_file_indices;
    for (size_t i = 0; i < m_track_mappings.get_count(); ++i) {
        const auto& mapping = m_track_mappings[i];
        if (!mapping.enabled) continue;
        if (!valid_enabled_track_mapping(release, mapping, file_count) ||
            !used_file_indices.insert(mapping.file_index).second)
            throw foo_discogs_exception("Tagging stopped: invalid, stale or duplicate track mapping.");
        ++enabled_count;
    }
    if (enabled_count == 0)
        throw foo_discogs_exception("Tagging stopped: no enabled track mappings.");
    if (tag_results_mask.size() > tag_results.get_count())
        throw foo_discogs_exception("Tagging stopped: stale preview selection mask.");
    for (size_t i = 0; i < tag_results.get_count(); ++i) {
        const auto& result = tag_results[i];
        if (!result || !result->tag_entry ||
            !discogger_result_alignment::valid_result_shape(
                enabled_count, result->r_approved.get_count(),
                result->value.get_count(), result->old_value.get_count()))
            throw foo_discogs_exception("Tagging stopped: stale or incomplete tag preview rows.");
    }

    // Fail closed if any later row, mapping or tag operation throws after
    // earlier rows have been mutated. No disk write occurs in this stage.
    discogger_write_safety::staging_rollback_guard stage_guard(
        [manager = m_finfo_manager]() {
            try { manager->discard_pending_changes(); }
            catch (...) { manager->begin_physical_read(); }
        });
	m_finfo_manager->invalidate_all();

	bit_array_bittable info_man_validate_mask(bit_array_false(), m_finfo_manager->items.get_count());
    // Snapshot once per physical write; preserve all original fields by default.
    const auto active_mappings = TAGS.get();

	bool bhasmask = tag_results_mask.size();

	//tracks
    size_t enabled_result_index = 0;
	for (size_t i = 0; i < m_track_mappings.get_count(); i++) {

		const track_mapping &mapping = m_track_mappings[i];

		if (!mapping.enabled) {
			continue;
		}
        const size_t approval_row = enabled_result_index++;

		size_t file_index = mapping.file_index;

		if (file_index >= m_finfo_manager.get()->get_item_count()) {
			// Stale mapping: fail closed rather than submitting a partial batch.
            throw foo_discogs_exception("Tagging stopped: mapping is outside the selected files.");
		}
		metadb_handle_ptr item = m_finfo_manager->get_item_handle(file_index);
		file_info &info = m_finfo_manager->get_item(file_index);


		if (!tag_results_mask.size()) {

			// walk track results
			for (size_t j = 0; j < tag_results.get_size(); j++) {

				const tag_result_ptr& result = tag_results[j];
				//todo:
				bool release_id_mod = STR_EQUAL(TAG_RELEASE_ID, result->tag_entry->tag_name.get_ptr());
				release_id_mod &= !CONF.awt_get_alt_mode();

				if (bhasmask && !tag_results_mask.get(j) && !release_id_mod /*&& (!(result->tag_entry->freeze_tag_name && result->tag_entry->enable_write))*/)
				{
					continue;
				}

				bool bvalidate = false;
				write_tag_nfo out_write_info = { 0 };
				process_result(item, &info, approval_row /*enabled result row*/, result, bhasmask, tag_results_mask_force_wu, false, bvalidate, out_write_info);

				if (out_write_info.item.get_ptr()) {
					if (out_write_info.tag_values_array.get_count()) {
						write_tag(out_write_info.item, *(out_write_info.info), out_write_info.entry, out_write_info.tag_values_array);
					}
					else {
						write_tag(out_write_info.item, *(out_write_info.info), out_write_info.entry, out_write_info.tag_value);
					}
					info_man_validate_mask.set(file_index, bvalidate);
				}

			} // walked results in track

		}

		else {

			size_t mask_size = tag_results_mask.size();
			size_t fpos = 0;

			while ((fpos = tag_results_mask.find_first(true, fpos, mask_size)) < mask_size) {

				const tag_result_ptr& result = tag_results[fpos];
				//todo:
				bool release_id_mod = STR_EQUAL(TAG_RELEASE_ID, result->tag_entry->tag_name.get_ptr());
				release_id_mod &= !CONF.awt_get_alt_mode();

				bool bvalidate = false;
				write_tag_nfo out_write_info = { 0 };
				process_result(item, &info, approval_row, result, bhasmask, tag_results_mask_force_wu, mask_size, bvalidate, out_write_info);

				if (out_write_info.item.get_ptr()) {
					if (out_write_info.tag_values_array.get_count()) {
						write_tag(out_write_info.item, *(out_write_info.info), out_write_info.entry, out_write_info.tag_values_array);
					}
					else {
						write_tag(out_write_info.item, *(out_write_info.info), out_write_info.entry, out_write_info.tag_value);
					}
					info_man_validate_mask.set(file_index, bvalidate);
				}

				fpos++;
			}

		}

		// keep on walking this track...
		// remove other tags

		if (CONF.remove_other_tags) {
			const size_t jcount = info.meta_get_count();
			bit_array_bittable delete_mask(bit_array_true(), jcount);

			//loop metas

			for (size_t j = 0; j < jcount; j++) {

				const char * tag_name = info.meta_enum_name(j);

				//do not remove current map tags
				for (const auto& tag : active_mappings) {
                    bool match = stricmp_utf8(tag_name, tag.tag_name.get_ptr()) == 0;
					if (match) {
						delete_mask.set(j, false);
						break;
					}
				}

				//do not remove from exclusion list
				if (delete_mask.get(j)) {
					for (size_t k = 0; k < CONF.remove_exclude_tags.get_size(); k++) {
						bool match = !pfc::stringCompareCaseInsensitive(tag_name, CONF.remove_exclude_tags[k]);
						if (match) {
							delete_mask.set(j, false);
							break;
						}
					}
				}
			} //end loop metas

			info.meta_remove_mask(delete_mask);
			bool bvalidate = info_man_validate_mask.get(file_index);
			bvalidate |= jcount != info.meta_get_count();
			info_man_validate_mask.set(file_index, bvalidate);

		} // end remove other tags

		if (info_man_validate_mask.get(file_index)) {
			m_finfo_manager->validate_item(file_index);
		}

	}//end tracks loop
    stage_guard.disarm();
}

// single vals

void TagWriter::write_tag(metadb_handle_ptr item, file_info &info, const tag_mapping_entry &entry, const pfc::string8 &tag_value) {

	bool blog = CONF.tag_save_flags & TAGSAVE_LOG_FLAG;
	pfc::string8 logmsg, logtrack;

	//log
	if (blog) {
		pfc::string8 tmptrack;
		item->format_title(nullptr, tmptrack, m_track_script, nullptr);
		if (tmptrack.get_length()) {
			logtrack << (PFC_string_formatter() << "#" << tmptrack);
		}
		else {
			logtrack = "";
		}
		logmsg << logtrack << "T < single-val: " << entry.tag_name << " < " << (tag_value.get_length()? tag_value.get_ptr() : "(empty)");
		log_msg(logmsg); logmsg = "";
	} //..log

	size_t cexist = info.meta_get_count_by_name(entry.tag_name);
    if (discogger_write_safety::unchanged_single_value(
            cexist, cexist ? info.meta_get(entry.tag_name, 0) : nullptr,
            tag_value.get_ptr())) return;

	if (cexist > 1 && tag_value.get_length()) {

		//log
		if (blog) {
			logmsg << logtrack << "Td < clearing " << cexist << " previous " << entry.tag_name << " entries";
			log_msg(logmsg); logmsg = "";
		} //..log

		info.meta_remove_field(entry.tag_name);
		cexist = false;
	}

	if (tag_value.get_length()) {
		//log
		if (blog) {
			logmsg << logtrack << "Tw < set " << entry.tag_name << " = " << (tag_value.get_length() ? tag_value.get_ptr() : "(empty)");
			log_msg(logmsg); logmsg = "";
		}	//..log
		try {
			auto res = info.meta_set(entry.tag_name, tag_value);
		}
		catch (...) {
			throw;
		}

	}
	else {
		//log
		if (blog) {
			logmsg << logtrack << "Td < Removing field " << entry.tag_name;
			log_msg(logmsg); logmsg = "";
		}	//..log

		info.meta_remove_field(entry.tag_name);
	}
}

// multi-val

void TagWriter::write_tag(metadb_handle_ptr item, file_info &info, const tag_mapping_entry &entry, const pfc::array_t<string_encoded_array> &tag_values) {

	bool blog = CONF.tag_save_flags & TAGSAVE_LOG_FLAG;
	pfc::string logmsg, logtrack;

	bool bauto_add_mfield = CONF.tag_save_flags & TAGSAVE_AUTO_MULTIV_FLAG;
	bool bauto_fresh_mfield = false;
	pfc::string8 forced_flat;
	if (!entry.is_multival_meta) {

		if (bauto_add_mfield) {

			if (discogger_is_multivalue_meta(entry.tag_name)) {
				bauto_fresh_mfield = true;
			}
			else {
				//log
				if (blog) {
					logmsg << "T < auto-insert multi-value tag: " << entry.tag_name;
					log_msg(logmsg); logmsg = "";
				}//..log

				CONF.multivalue_fields << ";" << entry.tag_name;
				CONF.save(CConf::cfgFilter::CONF, CONF, CFG_MULTIVALUE_FIELDS);
			}
		}
		else {

			bool bneedsep = false;
			for (size_t ws = 0; ws < tag_values.get_size(); ws++) {

				pfc::string8 str_ws = ltrim(tag_values[ws].get_pure_cvalue());

				if (str_ws.get_length()) {
					if (bneedsep) forced_flat << ";";
					forced_flat << ltrim(tag_values[ws].get_pure_cvalue());
					bneedsep = true;
				}
			}
		}
	}

	//log
	if (blog) {
		pfc::string8 tmptrack;
		item->format_title(nullptr, tmptrack, m_track_script, nullptr);
		if (tmptrack.get_length()) {
			logtrack << (PFC_string_formatter() << "#" << tmptrack);
		}
		else {
			logtrack = "";
		}
		pfc::string8 dbgflat;
		for (size_t ws = 0; ws < tag_values.get_size(); ws++) {
			if (ws) dbgflat << " * ";
			dbgflat << tag_values[ws].get_pure_cvalue();
		}
		logmsg << logtrack << "T < multi-value (array " << tag_values.get_size() << ") < " << (!entry.is_multival_meta && !bauto_fresh_mfield ? "not " : "") << "multi-val "
			<< entry.tag_name << " < " << (tag_values.get_size() ? dbgflat.get_ptr() : "(empty)");
		log_msg(logmsg); logmsg = "";
	}//..log

	size_t cexist = info.meta_get_count_by_name(entry.tag_name);

	size_t meta = 0;
	const size_t cvalues = tag_values.get_size();

	if (cexist) {
		meta = info.meta_find(entry.tag_name);
	}

	std::vector<pfc::string8> valready_there;
	bool already_there = cexist && cexist == cvalues;
	bool bforce_flat = (tag_values.get_size() > 1 && !entry.is_multival_meta) && !bauto_add_mfield && !bauto_fresh_mfield;

	if (already_there && !bforce_flat) {
		valready_there.resize(cexist);
		for (size_t i = 0; i < cexist; i++) {
			pfc::string8 tv = info.meta_get(entry.tag_name, i);
			valready_there.at(i) = tv;
			pfc::string8 this_val = pfc::lineEndingsToWin(tag_values[i].get_pure_cvalue());
			if (!tv.equals(this_val)) {
				already_there &= false;
				break;
			}
		}
	}

	bool Valid_Meta_Touched = false;
	size_t writes = 0;
	size_t i = 0;

	while (i < (bforce_flat ? 1 : cvalues)) {
		if (bforce_flat || tag_values[i].get_pure_cvalue().get_length()) {

			if (!already_there) {

				if (!Valid_Meta_Touched || tag_values.get_size() == 1) {

					if (cexist) {

						// PRE-WRITE DELETE
						 
						//log
						if (blog) {
							logmsg << logtrack << "TD < pre-write clear " << entry.tag_name;
							log_msg(logmsg); logmsg = "";
						}//..log

						info.meta_remove_field(entry.tag_name);
						cexist = false;
					}

					// SET

					const pfc::string8 setval = bforce_flat ? forced_flat : pfc::lineEndingsToWin(tag_values[i].get_pure_cvalue());

					//log
					if (blog) {
						pfc::string8 dbgflat(setval);
						logmsg << logtrack << "TW < sets " << entry.tag_name << " = " << (setval.get_length() ? setval.get_ptr() : "(empty)");
						log_msg(logmsg); logmsg = "";
					}//..log

					meta = info.meta_set(entry.tag_name, setval);
					Valid_Meta_Touched = true;
					++writes;
				}
				else {

					// ADD

					Valid_Meta_Touched = true;

					//log
					if (blog) {
						pfc::string8 dbgflat = tag_values[i].get_pure_cvalue();
						logmsg << logtrack << "TW < adds " << entry.tag_name << " + " << (dbgflat.get_length() ? dbgflat.get_ptr() : "(empty)");
						log_msg(logmsg); logmsg = "";
					}//..log

					info.meta_add_value(meta, pfc::lineEndingsToWin(tag_values[i].get_pure_cvalue()));
					++writes;
				}
			}
			else {
				//log
				if (i == 0 && blog) {
					logmsg << logtrack << "TD < skipping " << entry.tag_name << " (value already exits)";
					log_msg(logmsg); logmsg = "";
				}//..log
			}
		}
		i++;
	}
	if (cexist && !writes && !already_there) {

		//log
		if (blog) {
			logmsg << logtrack << "TD < Removing field " << entry.tag_name;
			log_msg(logmsg); logmsg = "";
		}//..log

		info.meta_remove_field(entry.tag_name);
	}
}


discogger_match_policy::match_basis TagWriter::review_basis_for_pair(size_t file_index, int disc, int track) const {
    using discogger_match_policy::match_basis;
    if ((m_match_status != MATCH_SUCCESS && m_match_status != MATCH_ASSUME) ||
        !m_finfo_manager || file_index >= m_match_review.size() ||
        !release || m_match_review_release_id != release->id.c_str()) return match_basis::none;
    track_mapping pair;
    pair.file_index = file_index;
    pair.discogs_disc = disc;
    pair.discogs_track = track;
    if (!valid_enabled_track_mapping(release, pair, m_finfo_manager->items.get_count())) return match_basis::none;
    const auto& record = m_match_review[file_index];
    if (!record.file || record.file != m_finfo_manager->items[file_index] ||
        record.disc != disc || record.track != track ||
        record.target != release->discs[disc]->tracks[track]) return match_basis::none;
    return record.basis;
}

namespace {
using discogger_ui::review_display_text;
std::string review_duration(int seconds) {
    return seconds > 0 ? std::to_string(seconds / 60) + ":" +
        (seconds % 60 < 10 ? "0" : "") + std::to_string(seconds % 60) : "(unknown)";
}
std::string review_position(size_t disc, size_t track, const ReleaseTrack_ptr& item) {
    std::string result = "Disc " + std::to_string(disc + 1) + ", row " + std::to_string(track + 1);
    if (item->discogs_track_number.get_length())
        result += " [position " + review_display_text(item->discogs_track_number.c_str()) + "]";
    return result;
}

const char* review_single_value(const file_info_impl& info, const char* name) {
    return info.meta_get_count_by_name(name) == 1 ? info.meta_get(name, 0) : nullptr;
}
std::string review_local_value(const file_info_impl& info, const char* name) {
    if (info.meta_get_count_by_name(name) > 1) return "(multiple values)";
    return review_display_text(review_single_value(info, name));
}
bool review_exact_text(const char* local, const char* remote) {
    if (!local || !remote) return false;
    const auto left = discogger_search::ascii_lower(discogger_search::trim_copy(local));
    return !left.empty() && left == discogger_search::ascii_lower(discogger_search::trim_copy(remote));
}
const char* review_explicit_artist(bool loaded, const ReleaseTrack_ptr& item) {
    // Matcher's explicit-credit boundary; never present inherited album
    // credits, combined tracks, aliases or joined credits as track evidence.
    if (!loaded || !item->has_explicit_track_artists || item->artists.get_count() != 1 ||
        item->hidden_tracks.get_count()) return nullptr;
    const auto& credit = item->artists[0];
    if (!credit || credit->anv.c_str()[0] || credit->join.c_str()[0] ||
        discogger_search::canonical_release_id(credit->id.c_str()).empty()) return nullptr;
    const auto raw = discogger_search::ascii_lower(discogger_search::trim_copy(credit->name.c_str()));
    if (raw.empty() || raw == "various" || raw == "unknown artist" || raw == "no artist") return nullptr;
    return credit->name.c_str();
}
struct review_observation {
    int length = 0, difference = 0;
    bool duration_known = false, near_duration = false;
    bool title_known = false, exact_title = false, version_conflict = false;
    bool position_known = false, position = false;
    const char* explicit_artist = nullptr;
    bool artist_agrees = false, artist_known = false;
};
review_observation observe_review_track(const file_info_impl& info, int seconds,
    bool loaded, const ReleaseDisc_ptr& cd, const ReleaseTrack_ptr& item, size_t absolute) {
    review_observation out;
    if (!item->try_duration_seconds(out.length)) out.length = 0;
    const int length = out.length;
    out.duration_known = seconds > 0 && length > 0 &&
        discogger_matching::duration_difference(seconds, length, out.difference);
    out.near_duration = discogger_matching::track_duration_admissible(seconds, length);
    const char* title = review_single_value(info, "TITLE");
    out.title_known = title && !discogger_search::trim_copy(title).empty() &&
        !discogger_search::trim_copy(item->title.c_str()).empty();
    out.exact_title = out.title_known && review_exact_text(title, item->title.c_str());
    out.version_conflict = out.title_known &&
        discogger_search::explicit_track_version_conflict(title, item->title.c_str());
    const char* track_value = review_single_value(info, "TRACKNUMBER");
    const char* disc_value = review_single_value(info, "DISCNUMBER");
    int track_number = 0, disc_number = 0;
    // Show position agreement, not uniqueness or validity of edition totals.
    out.position_known = absolute != 0 &&
        discogger_number_matching::parse_number(track_value, track_number) &&
        (info.meta_get_count_by_name("DISCNUMBER") == 0 ||
            discogger_number_matching::parse_number(disc_value, disc_number));
    if (out.position_known)
        out.position = discogger_number_matching::matches_position(disc_number, track_number,
            cd->disc_number, item->track_number, item->disc_track_number, absolute);
    out.explicit_artist = review_explicit_artist(loaded, item);
    const char* artist = review_single_value(info, "ARTIST");
    out.artist_known = artist && !discogger_search::trim_copy(artist).empty() && out.explicit_artist;
    out.artist_agrees = out.artist_known && review_exact_text(artist, out.explicit_artist);
    return out;
}
std::string review_observation_text(const review_observation& e) {
    std::string text = !e.title_known ? "title not compared" :
        e.exact_title ? "exact title" : "no exact title agreement";
    if (e.version_conflict) text += "; mix conflict";
    if (e.position_known) text += e.position ? "; position agrees" : "; position differs";
    else text += "; position not compared";
    if (e.duration_known) text += "; duration difference " + std::to_string(e.difference) + " s";
    else text += "; duration unknown";
    if (e.artist_known) text += e.artist_agrees ? "; raw explicit artist agrees" : "; raw explicit artist differs";
    else text += "; explicit artist not compared";
    return text;
}
}

pfc::string8 TagWriter::describe_match_review(size_t file_index, int disc, int track) const {
    track_mapping pair;
    pair.file_index = file_index;
    pair.discogs_disc = disc;
    pair.discogs_track = track;
    if (!m_finfo_manager ||
        !valid_enabled_track_mapping(release, pair, m_finfo_manager->items.get_count()) ||
        !m_finfo_manager->items[file_index])
        return "The displayed pair is no longer available. Review the current track lists.";
    const auto& target_disc = release->discs[disc];
    const auto& target = target_disc->tracks[track];
    std::string text = "Last automatic match basis for this pair: ";
    text += discogger_match_policy::basis_label(review_basis_for_pair(file_index, disc, track));
    // Keep a manual comparison separate from the original assignment. Only
    // show evidence still bound to the exact file, release and track object.
    using discogger_match_policy::match_basis;
    text += "\r\nOriginal assignment for this file: ";
    bool recorded = false;
    if (file_index < m_match_review.size()) {
        const auto& original = m_match_review[file_index];
        const auto basis = review_basis_for_pair(file_index, original.disc, original.track);
        if (basis != match_basis::none && original.target) {
            text += review_position(original.disc, original.track, original.target);
            text += " (";
            text += discogger_match_policy::basis_label(basis);
            text += ")";
            if (original.disc != disc || original.track != track)
                text += "\r\nThe selected track differs from the original assignment. Check the version before writing.";
            recorded = true;
        }
    }
    if (!recorded) text += "No verified pair recorded. Compare the title, version and position manually.";
    text += "\r\nHistorical evidence, not a new verification or write approval.\r\n\r\n";
    text += "Current Discogs release: " + review_display_text(release->id.c_str()) +
        "\r\n" + review_position(disc, track, target) + "\r\nDiscogs title: " +
        review_display_text(target->title.c_str()) +
        "\r\nExplicit track artist: " + review_display_text(review_explicit_artist(release->loaded, target));
    int target_seconds = 0;
    if (!target->try_duration_seconds(target_seconds)) target_seconds = 0;
    text += "\r\nDiscogs duration: " + review_duration(target_seconds);
    file_info_impl info;
    if (!m_finfo_manager->items[file_index]->get_info(info)) {
        text += "\r\nCurrent local metadata unavailable. No alternatives evaluated.";
        return text.c_str();
    }
    int seconds = 0;
    if (!discogger_matching::rounded_duration(info.get_length(), seconds)) seconds = 0;
    text += "\r\nLocal title: " + review_local_value(info, "TITLE") +
        "\r\nLocal artist: " + review_local_value(info, "ARTIST") +
        "\r\nLocal disc / track: " + review_local_value(info, "DISCNUMBER") + " / " +
        review_local_value(info, "TRACKNUMBER") +
        "\r\nLocal remix: " + review_local_value(info, "REMIX") +
        "\r\nLocal version: " + review_local_value(info, "VERSION") +
        "\r\nLocal duration: " + review_duration(seconds) +
        "\r\nLocal release ID: " + review_local_value(info, "DISCOGS_RELEASE_ID");
    const char* local_id = review_single_value(info, "DISCOGS_RELEASE_ID");
    const auto local_key = local_id ? discogger_search::canonical_release_id(local_id) : std::string{};
    const auto remote_key = discogger_search::canonical_release_id(release->id.c_str());
    if (!local_key.empty() && !remote_key.empty())
        text += local_key == remote_key ? " (same ID; edition not verified)" : " (different release ID; review edition)";
    else text += " (not compared)";
    // Explicit, bounded review only; never fetch or rescore during owner-data paint.
    // Avoid partially reported alternatives for oversized or incomplete track lists.
    size_t total = 0, target_ordinal = 0;
    bool complete = discogger_matching::review_fits(0, release->discs.get_count());
    bool oversized = !complete;
    if (complete) {
        for (size_t d = 0; d < release->discs.get_count(); ++d) {
            const auto& cd = release->discs[d];
            if (!cd) { complete = false; break; }
            if (!discogger_matching::review_fits(total, cd->tracks.get_count())) {
                complete = false; oversized = true; break;
            }
            if (d == static_cast<size_t>(disc)) target_ordinal = total + static_cast<size_t>(track) + 1;
            total += cd->tracks.get_count();
            for (const auto& candidate : cd->tracks) {
                if (!candidate) { complete = false; break; }
            }
            if (!complete) break;
        }
    }
    const auto observed = observe_review_track(info, seconds, release->loaded,
        target_disc, target, complete ? target_ordinal : 0);
    text += "\r\nCurrent comparison: " + review_observation_text(observed);
    text += "\r\n\r\nOther tracks for manual comparison (not ranked or approved):";
    if (!complete) {
        text += oversized ? "\r\nNot scanned: release exceeds 1024 tracks or discs. Review manually." :
            "\r\nUnavailable: incomplete track list.";
        return text.c_str();
    }
    if (total > discogger_matching::joint_assignment_limit)
        text += "\r\nEach independent group can match up to 256 tracks. Check ambiguous or larger groups manually.";
    using discogger_match_policy::review_group;
    // Keep at most four display rows per group while counting every observed
    // candidate. Show stronger comparison clues before duration-only rows,
    // preserving release order within each group. No matching decision uses this.
    std::vector<std::string> groups[4];
    size_t count = 0, absolute = 0;
    for (size_t d = 0; d < release->discs.get_count(); ++d) {
        const auto& cd = release->discs[d];
        for (size_t t = 0; t < cd->tracks.get_count(); ++t) {
            ++absolute;
            if (d == static_cast<size_t>(disc) && t == static_cast<size_t>(track)) continue;
            const auto& candidate = cd->tracks[t];
            const auto evidence = observe_review_track(info, seconds, release->loaded, cd, candidate, absolute);
            const auto group = discogger_match_policy::alternative_group(evidence.exact_title,
                evidence.position, evidence.near_duration, evidence.version_conflict);
            if (group == review_group::none) continue;
            ++count;
            auto& rows = groups[static_cast<size_t>(group)];
            if (rows.size() >= 4) continue;
            std::string row = review_position(d, t, candidate) + ": " +
                review_display_text(candidate->title.c_str()) + " (" +
                (evidence.length > 0 ? review_duration(evidence.length) : "duration unknown") + ")";
            if (evidence.explicit_artist) row += "; artist: " + review_display_text(evidence.explicit_artist);
            rows.push_back(row + "\r\n  " + review_observation_text(evidence));
        }
    }
    size_t shown = 0;
    for (const auto group : {review_group::identity, review_group::version, review_group::duration}) {
        for (const auto& row : groups[static_cast<size_t>(group)]) {
            if (shown >= 4) break;
            text += "\r\n" + row;
            ++shown;
        }
        if (shown >= 4) break;
    }
    if (!count) text += "\r\nNone with an observed exact title, matching position, explicit mix conflict or known duration within 5 seconds.";
    if (count > shown) text += "\r\n+" + std::to_string(count - shown) + " more";
    text += "\r\nDisplay order: title/position, explicit mix conflict, then duration; release order within each group.";
    text += "\r\nRaw comparisons do not verify unique identity, totals, artist aliases or edition. Review before changing the pairing.";
    return text.c_str();
}

