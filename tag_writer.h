#pragma once
#include "foo_discogs.h"
#include "file_info_manager.h"
#include "error_manager.h"
#include "track_matching_utils.h"
#include "discogger_mapping_snapshot.h"
#include "discogger_match_policy.h"
#include <memory>
#include <vector>
#include <string>

#define MATCH_NA       -1
#define MATCH_SUCCESS   0
#define MATCH_FAIL      1
#define MATCH_ASSUME    2

struct track_mapping
{
	bool enabled;
	int discogs_disc;
	int discogs_track;
	t_size file_index;
    discogger_match_policy::match_basis basis = discogger_match_policy::match_basis::none;

public:

	track_mapping() : enabled(false), discogs_disc(0), discogs_track(0), file_index(0) {};

	bool operator!=(track_mapping &other) {
		return !(other.discogs_disc == discogs_disc &&
			other.discogs_track == discogs_track &&
			other.enabled == enabled &&
			other.file_index == file_index);
	}
};

typedef pfc::array_t<track_mapping> track_mappings_list_type;

// Read-only per-attempt metadb evidence; never a physical write snapshot.
using matching_file_snapshot = std::vector<std::unique_ptr<const file_info_impl>>;

class tag_result {

public:

    const tag_mapping_entry *tag_entry = nullptr;
    // Keep the correct mapping generation alive even after regeneration.
    // The raw view remains for existing readers and synchronous QA fixtures.
    std::shared_ptr<const tag_mapping_entry> tag_entry_owner;
	pfc::array_t<string_encoded_array> value;
	pfc::array_t<string_encoded_array> old_value;
	pfc::array_t<bool> r_approved;
	bit_array_bittable r_usr_modded;
	bit_array_bittable r_usr_approved;

	bool changed = false;
	bool result_approved = false;
};


typedef std::shared_ptr<tag_result> tag_result_ptr;
typedef pfc::array_t<tag_result_ptr> tag_results_list_type;

// The ordinary (unmasked) write decision is shared with the read-only
// detail preview. It grants no physical-write authority.
bool normal_tag_row_approved(const tag_result& result, size_t row, bool alternate_mode);
const char* normal_tag_row_plan(const tag_result& result, size_t row,
    size_t enabled_tracks, bool alternate_mode);
tag_result_ptr make_tag_value_draft(const tag_result_ptr& source);
bool tag_preview_values_equal(const tag_result& lhs, const tag_result& rhs);

class TagWriter : public ErrorManager {

public:

	TagWriter(file_info_manager_ptr finfo_manager, Release_ptr release);

	void write_tags();
	void match_tracks();
	void generate_tags(tag_mapping_list_type* alt_mappings, threaded_process_status& p_status, abort_callback& p_abort);

	Release_ptr GetRelease();
	const t_size GetArtCount(art_src artsrc = art_src::unknown);
	const pfc::array_t<ReleaseArtist_ptr> GetArtists();
	bool Staging_Results();
	void ResetMask();
	bool ResultsReady() { return atm_tag_results_ready && !m_preview_reload_required; }
    bool PreviewReloadRequired() const noexcept { return m_preview_reload_required.load(); }
    void RequireFreshPreview() noexcept {
        m_preview_reload_required.store(true);
        atm_tag_results_ready.store(false);
    }
    discogger_match_policy::match_basis review_basis_for_pair(size_t file_index, int disc, int track) const;
    pfc::string8 describe_match_review(size_t file_index, int disc, int track) const;

private:

	void write_tag(metadb_handle_ptr item, file_info &info, const tag_mapping_entry &entry, const pfc::string8 &tag_value);
	void write_tag(metadb_handle_ptr item, file_info &info, const tag_mapping_entry &entry, const pfc::array_t<string_encoded_array> &tag_values);

	const t_size get_artists_art_count();

    bool matching_release_tree_ready() const;
    matching_file_snapshot capture_matching_files(const metadb_handle_list& items) const;
	bool numbered_release_hints_match(const track_mappings_list_type& mappings, const matching_file_snapshot& snapshot);
    bool conflicting_track_version_hints(const track_mappings_list_type& mappings, const matching_file_snapshot& snapshot);
    bool conflicting_track_title_hints(const track_mappings_list_type& mappings, const matching_file_snapshot& snapshot);
    bool compatible_local_release_hints(const track_mappings_list_type& mappings,
                                        discogger_match_policy::review_reason& reason, const matching_file_snapshot& snapshot);
    // Internal provisional result, never a published automatic match status.
    static constexpr int match_partial = 3;
	int route_discogs_track_order(track_mappings_list_type &mappings,
                                  discogger_match_policy::review_reason& reason, const matching_file_snapshot& snapshot);
	int order_tracks_by_duration(track_mappings_list_type &mappings, bool numbered, const matching_file_snapshot& snapshot);
	int order_tracks_by_number(track_mappings_list_type &mappings, const matching_file_snapshot& snapshot);
	int order_tracks_by_assumption(track_mappings_list_type &mappings);

public:

	tag_results_list_type tag_results;
	file_info_manager_ptr m_finfo_manager;
	track_mappings_list_type m_track_mappings;

	//selections
	pfc::bit_array_bittable tag_results_mask;
	bool tag_results_mask_force_wu = false;
	PreView tag_results_mask_mode = PreView::Undef;

	int m_match_status = -1;
    discogger_match_policy::review_reason m_match_review_reason = discogger_match_policy::review_reason::none;

private:

	Release_ptr release;
    // The automatic attempt is distinct from later manual list permutations.
    struct match_review_record {
        metadb_handle_ptr file;
        ReleaseTrack_ptr target;
        int disc = -1, track = -1;
        discogger_match_policy::match_basis basis = discogger_match_policy::match_basis::none;
    };
    std::vector<match_review_record> m_match_review;
    std::string m_match_review_release_id;
    // Results alias an immutable mapping generation and retain it beyond regeneration.
    discogger_mapping::owned_snapshot<tag_mapping_entry> m_mapping_snapshot;

	service_ptr_t<titleformat_object> m_track_script;


	std::atomic<bool> atm_tag_results_ready = false;
    std::atomic<bool> m_preview_reload_required = false;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    // Only the native runner fixture may synthesize a published result list.
    friend class ILOD_preview;
#endif
};

typedef std::shared_ptr<TagWriter> TagWriter_ptr;
