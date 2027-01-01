#include "stdafx.h"
#include "discogger_artwork_identity.h"
#include "discogger_artwork_restart_marker.h"
#include <unordered_set>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include "discogs_interface.h"

#include "tags.h"
#include "art_download_attribs.h"
#include "ol_cache.h"
#include "configuration_dialog.h"
#include "crc.h"
#include "tasks.h"
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
#include "tests/runner-live-search-telemetry.h"
#endif
#include "discogger_preview_selection.h"
#include "discogger_artist_load_ownership.h"
#include "discogger_write_safety.h"
#include "discogger_task_completion.h"
#include "discogger_physical_targets.h"
#include "discogger_metadata_targets.h"
#include "discogger_write_workflow.h"
#include "discogger_workspace_transition.h"

void foo_discogs_threaded_process_callback::run(threaded_process_status &p_status, abort_callback &p_abort) {
	try {
		safe_run(p_status, p_abort);
	}
    catch (const exception_aborted&) {
        // Cancellation is a normal SDK control signal, not a fatal error.
        // Let threaded_process mark the worker as aborted and invoke on_abort.
        throw;
    }
	catch (foo_discogs_exception &e) {
		add_error(e, true);
	}
    catch (const discogger_write_safety::artwork_identity_error& e) {
        // Static identity/preflight diagnostics only; never hide a safe refusal
        // behind the generic unknown-task error or expose provider URLs.
        add_error(e.what(), true);
    }
	catch (...) {
		foo_discogs_exception ex;
		ex << "Unknown error running task.";
		add_error(ex, true);
	}
}

void foo_discogs_threaded_process_callback::on_done(HWND p_wnd, bool p_was_aborted) {
	if (p_was_aborted) {
		on_abort(p_wnd);
	}
	else {
		if (!fatal_error) {
			discogger_async::run_success_with_error_boundary(
				[&]() { on_success(p_wnd); },
				[&](const char* message) { add_error(message, true); });
		}
		if (errors.get_count()) {
			if (fatal_error) {
				if (const char* context = fatal_failure_context()) add_error(context, true);
			}
			if (!inline_error()) display_errors();
			if (fatal_error) {
				on_error(p_wnd);
			}
		}
	}
}

generate_tags_task::generate_tags_task(CPreviewTagsDialog *preview_dialog, TagWriter_ptr tag_writer,
    discogger_ui::generation_workflow_stamp workflow) :
    m_preview_dialog(preview_dialog),
    m_owner_window(preview_dialog ? preview_dialog->m_hWnd : nullptr),
    m_owner_ticket(preview_dialog ? preview_dialog->preview_owner_ticket() : discogger_ui::preview_owner_ticket{}),
    m_workflow_origin(std::move(workflow)),
    m_show_preview_dialog(false), m_tag_writer(std::move(tag_writer)) {}

generate_tags_task::generate_tags_task(CTrackMatchingDialog *track_matching_dialog, TagWriter_ptr tag_writer,
    bool show_preview_dialog, discogger_ui::generation_workflow_stamp workflow) :
    m_track_matching_dialog(track_matching_dialog),
    m_owner_window(track_matching_dialog ? track_matching_dialog->m_hWnd : nullptr),
    m_owner_ticket(track_matching_dialog ? track_matching_dialog->preview_owner_ticket() : discogger_ui::preview_owner_ticket{}),
    m_workflow_origin(std::move(workflow)),
    m_show_preview_dialog(show_preview_dialog), m_tag_writer(std::move(tag_writer)) {}

generate_tags_task::generate_tags_task(CTagCreditDialog* credits_dialog, TagWriter_ptr tag_writer, tag_mapping_list_type* alt_mappings) :
    m_credits_dialog(credits_dialog), m_owner_window(core_api::get_main_window()),
    m_show_preview_dialog(false), m_tag_writer(std::move(tag_writer)) {
    // The optional legacy input must not borrow a dialog-owned list in IO.
    if (alt_mappings) {
        m_alt_mappings = std::make_unique<tag_mapping_list_type>();
        for (size_t i = 0; i < alt_mappings->get_count(); ++i)
            m_alt_mappings->add_item(alt_mappings->get_item_ref(i));
    }
}

generate_tags_task::~generate_tags_task() { release_generation(); }

// All HWND and dialog access occurs on the UI thread. A weak instance token
// rejects closure and reuse even if the native HWND and C++ address recur.
bool generate_tags_task::origin_is_current() const {
    PFC_ASSERT(core_api::is_main_thread());
    if (!m_owner_window || !g_discogs || !::IsWindow(m_owner_window))
        return false;
    if (m_preview_dialog)
        return !m_owner_ticket.expired() && g_discogs->preview_tags_dialog == m_preview_dialog &&
            discogger_ui::live_generation_origin(m_owner_ticket, m_preview_dialog,
                g_discogs->preview_tags_dialog, m_owner_window, m_tag_writer, m_workflow_origin);
    if (m_track_matching_dialog)
        return !m_owner_ticket.expired() && g_discogs->track_matching_dialog == m_track_matching_dialog &&
            discogger_ui::live_generation_origin(m_owner_ticket, m_track_matching_dialog,
                g_discogs->track_matching_dialog, m_owner_window, m_tag_writer, m_workflow_origin);
    // The opaque legacy credit route has no concrete native owner type here.
    // It may not publish through a different track matching dialog.
    if (m_credits_dialog)
        return g_discogs->tag_credit_dialog == m_credits_dialog &&
               m_owner_window == core_api::get_main_window();
    return false;
}

bool generate_tags_task::acquire_generation() {
    PFC_ASSERT(core_api::is_main_thread());
    if (!g_discogs || m_generation_active || m_terminal_started) return false;
    std::lock_guard<std::mutex> guard(g_discogs->locked_tag_generation_rw_mutex);
    if (g_discogs->locked_tag_generation ||
        discogger_write_safety::physical_write_gate().busy()) return false;
    g_discogs->locked_tag_generation = true;
    m_generation_active = true;
    return true;
}

void generate_tags_task::release_generation() noexcept {
    // A task which never acquired, or already released, cannot clear another
    // generation's gate. No dialog access in the destructor fallback.
    if (!m_generation_active) return;
    if (g_discogs) {
        std::lock_guard<std::mutex> guard(g_discogs->locked_tag_generation_rw_mutex);
        g_discogs->locked_tag_generation = false;
    }
    m_generation_active = false;
}

bool generate_tags_task::reserve_for_preparation() {
    PFC_ASSERT(core_api::is_main_thread());
    return !m_launch_started && !m_terminal_started && origin_is_current() && acquire_generation();
}

void generate_tags_task::cancel_preparation() noexcept {
    if (m_launch_started) return;
    m_terminal_started = true;
    release_generation();
}

void generate_tags_task::start() {
    PFC_ASSERT(core_api::is_main_thread());
    if (m_launch_started || m_terminal_started) return;
    if (discogger_write_safety::physical_write_gate().busy()) {
        release_generation();
        log_msg("Tag generation refused while physical writing is active.");
        return;
    }
    if (!origin_is_current()) {
        log_msg("Tag generation refused: originating dialog is not live.");
        release_generation();
        return;
    }
    // Reserve before disabling UI: busy requests never disable a dialog.
    if (!m_generation_active && !acquire_generation()) {
        log_msg("tag generation is busy, try again later.");
        return;
    }
    // Preview is an explicit route, not a silent fallback from Write Tags.
    // Retain the required fresh review after a previous attempted write.
    if (m_track_matching_dialog && !m_show_preview_dialog && m_tag_writer->PreviewReloadRequired()) {
        release_generation();
        if (direct_status) direct_status("Review required - use Preview to reload physical tags.");
        return;
    }
    m_launch_started = true;
    try {
        if (m_track_matching_dialog) m_track_matching_dialog->enable(false);
        else if (m_preview_dialog) m_preview_dialog->enable(false, true);
        if (!origin_is_current()) { on_error(nullptr); return; }
        threaded_process::g_run_modeless(
            this,
            threaded_process::flag_show_abort |
            threaded_process::flag_show_delayed |
            threaded_process::flag_show_progress |
            threaded_process::flag_show_item,
            core_api::get_main_window(), "Generating tags...");
    } catch (...) {
        try { on_error(nullptr); } catch (...) { release_generation(); }
        throw;
    }
}

void generate_tags_task::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    // The worker retains only its writer and owned optional mapping input.
    // Closure affects UI publication, not access to a destroyed dialog.
    p_abort.check();
    m_tag_writer->generate_tags(m_alt_mappings.get(), p_status, p_abort);
}

void generate_tags_task::on_success(HWND p_wnd) {

    PFC_ASSERT(core_api::is_main_thread());
    if (!m_generation_active || m_terminal_started) return;
    m_terminal_started = true;
    // A completed task must not silently fall through from a closed preview
    // into the legacy "write tags" branch targeting another matching dialog.
    if (!origin_is_current()) {
        on_error(p_wnd); // Drop in-memory changes; revoke the generation lock.
        return;
    }

	if (m_preview_dialog && m_preview_dialog->IsWindow()) {

		m_preview_dialog->Enabled(true);
        if (!origin_is_current()) { on_error(p_wnd); return; }

		const size_t debug = TAGS.get_count();



		// pass tag writer tag mask -----------------------------------------------------------

		m_preview_dialog->cb_refresh_ui_tag_results(m_tag_writer->tag_results_mask);
        if (!origin_is_current()) { on_error(p_wnd); return; }
        m_preview_dialog->refresh_write_action();
        if (!origin_is_current()) { on_error(p_wnd); return; }

		m_tag_writer->ResetMask();
        const size_t new_res_count = m_tag_writer->tag_results.get_count();

		// preview exist generate list tags
		CPreviewLeadingTagDialog* preview_modal_tag_dialog = g_discogs->preview_modal_tag_dialog;
        if (preview_modal_tag_dialog && IsWindow(preview_modal_tag_dialog->m_hWnd) &&
            preview_modal_tag_dialog->IsForWriter(m_tag_writer)) {
            tag_result_ptr detailed_res;
            preview_modal_tag_dialog->GetResult(detailed_res);
            // The old draft owns its mapping generation. Do not dereference
            // an unowned old pointer or choose a replacement by row number.
            discogger_ui::preview_detail_choice next;
            if (detailed_res && detailed_res->tag_entry_owner &&
                detailed_res->tag_entry == detailed_res->tag_entry_owner.get() &&
                !pfc::guid_equal(detailed_res->tag_entry_owner->guid_tag, pfc::guid_null)) {
                const auto old_guid = detailed_res->tag_entry_owner->guid_tag;
                next = discogger_ui::choose_unique_preview_identity(new_res_count,
                    [&](size_t i) {
                        const auto& row = m_tag_writer->tag_results[i];
                        return row && row->tag_entry_owner &&
                            row->tag_entry == row->tag_entry_owner.get() &&
                            pfc::guid_equal(row->tag_entry_owner->guid_tag, old_guid);
                    });
            }
            if (!next.valid) {
                ::DestroyWindow(preview_modal_tag_dialog->m_hWnd);
            } else {
                const auto& next_result = m_tag_writer->tag_results[next.index];
                if (!next_result->tag_entry->enable_write && !next_result->tag_entry->enable_update) {
                    ::DestroyWindow(preview_modal_tag_dialog->m_hWnd);
                } else {
                    preview_modal_tag_dialog->ReloadItem(
                        core_api::get_main_window(), next.index, PreView::Undef, true);
                }
            }
        }


	}

	else if (m_show_preview_dialog) {

		// create/show preview and hide track matching dialog
		if (m_track_matching_dialog && m_track_matching_dialog->IsWindow()) {
			m_track_matching_dialog->enable(true);
            if (!origin_is_current() || g_discogs->preview_tags_dialog) { on_error(p_wnd); return; }

            bool opened = false;
            try {
                opened = discogger_ui::transition_workspace_page(
                    [this] { return origin_is_current(); },
                    [this] { m_track_matching_dialog->hide_for_workspace_preview(); },
                    [this] {
                        if (!origin_is_current() || g_discogs->preview_tags_dialog) return false;
                        fb2k::newDialog<CPreviewTagsDialog>(core_api::get_main_window(), m_tag_writer,
                            discogger_matching_workflow_origin{m_track_matching_dialog, m_owner_window, m_owner_ticket});
                        return origin_is_current() && g_discogs->preview_tags_dialog &&
                            ::IsWindow(g_discogs->preview_tags_dialog->m_hWnd) &&
                            g_discogs->preview_tags_dialog->IsForWriter(m_tag_writer) &&
                            g_discogs->preview_tags_dialog->IsForMatchingOrigin(m_track_matching_dialog, m_owner_window, m_owner_ticket);
                    },
                    [] {}); // on_error below restores the source once and releases the generation.

            } catch (...) {
                on_error(p_wnd);
                throw;
            }
            if (!opened) { on_error(p_wnd); return; }
            // The cover is optional and requested only after the actual
            // Preview page owns this writer; the hidden matching page
            // remains its original, ticket-fenced data owner.
            if (origin_is_current() && g_discogs->preview_tags_dialog) {
                auto* page = g_discogs->preview_tags_dialog;
                const auto page_ticket = page->preview_owner_ticket();
                const HWND page_window = page->m_hWnd;
                const auto page_current = [&] {
                    return origin_is_current() && !page_ticket.expired() &&
                        g_discogs->preview_tags_dialog == page && ::IsWindow(page_window) &&
                        page->m_hWnd == page_window && page->IsForWriter(m_tag_writer) &&
                        page->IsForMatchingOrigin(m_track_matching_dialog, m_owner_window, m_owner_ticket);
                };
                if (page_current()) m_track_matching_dialog->request_preview_cover();
                // A cover launch may pump messages and return to Match.
                // Do not close its newly reopened artwork pane on that route.
                if (page_current()) m_track_matching_dialog->finish_workspace_preview_hide();
            }

		}



	}
	else {

		// No implicit write from automatic navigation or a closed preview.
        if (!direct_current || !direct_status || !direct_current() ||
            !origin_is_current() || !m_tag_writer->ResultsReady()) {
            if (direct_status && origin_is_current())
                direct_status("No write - selection or settings changed. Review again.");
            on_error(p_wnd);
            return;
        }
        try {
            service_ptr_t<write_tags_task> task = new service_impl_t<write_tags_task>(m_tag_writer);
            task->direct_current = discogger_ui::fence_direct_current(direct_current, m_workflow_origin);
            task->direct_status = discogger_ui::fence_direct_status(direct_status, m_workflow_origin);
            task->workflow_complete = [close=workflow_complete, workflow=m_workflow_origin]() {
                if (workflow.current() && close) close();
            };
            task->direct_skip_art = ::IsDlgButtonChecked(m_owner_window, IDC_CHK_SKIP_ARTWORK) == BST_CHECKED;
            task->start();
        } catch (...) {
            on_error(p_wnd);
            throw;
        }
    }
    release_generation();
}

void generate_tags_task::on_abort(HWND p_wnd) {
    on_error(p_wnd);
}

void generate_tags_task::on_error(HWND) {
    PFC_ASSERT(core_api::is_main_thread());
    if (!m_generation_active || m_recovering) return;
    m_terminal_started = true;
    m_recovering = true;
    // Never hold the actual mutex across native window/message dispatch.
    try {
        m_tag_writer->ResetMask();
        if (origin_is_current() && m_preview_dialog) {
            m_preview_dialog->enable(true, true);
        } else if (origin_is_current() && m_track_matching_dialog) {
            m_track_matching_dialog->enable(true);
            if (origin_is_current() && !g_discogs->preview_tags_dialog) m_track_matching_dialog->show();
        }
    } catch (...) {
        release_generation();
        throw;
    }
    release_generation();
}

// Only called on the UI thread, while the physical-write lease excludes
// another Discogger writer. Detailed receipts remain session-only; the empty
// profile marker survives process exit. Neither authorizes automatic replay.
static discogger_write_safety::artwork_recovery_review artwork_review;
static bool approve_new_artwork_request(HWND owner, std::filesystem::path* accepted_path = nullptr) {
    const HWND parent = owner ? owner : core_api::get_main_window();
    const auto report_marker_error = [&](const char* reason) {
        uMessageBox(parent, reason, "Discogger: artwork safety check", MB_OK | MB_ICONERROR);
    };
    try {
        pfc::string8 profile = core_api::pathInProfile("configuration\\foo_discogger.artwork-incomplete-v1.pending");
        extract_native_path(profile, profile);
        const auto path = std::filesystem::u8path(profile.get_ptr());
        if (accepted_path) *accepted_path = path;
        discogger_write_safety::artwork_restart_marker marker(path);
        const bool persisted_pending = marker.open_pending();
        return artwork_review.approve_new_request([&](const char* evidence) {
            pfc::string8 warning;
            warning << "An earlier artwork dispatch may have been interrupted. "
                    << "Inspect the affected files and review the current artwork selection before continuing. "
                    << "A new request is not a rollback or a resume of the old plan.\n";
            if (persisted_pending && !artwork_review.pending())
                warning << "Only an empty interruption marker survived the restart. No destination list was saved.\n";
            warning << evidence << "\n\nHave you reviewed the earlier result, and do you want to start a NEW request?";
            if (uMessageBox(parent, warning.get_ptr(), "Discogger: review incomplete artwork request",
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_APPLMODAL) != IDYES) return false;
            return true;
        }, persisted_pending, [&] {
            if (persisted_pending) {
                try { marker.clear(); }
                catch (const discogger_write_safety::artwork_identity_error& e) {
                    report_marker_error(e.what());
                    throw;
                }
            }
        });
    } catch (const discogger_write_safety::artwork_identity_error& e) {
        report_marker_error(e.what());
    } catch (...) {
        report_marker_error("Cannot inspect artwork interruption evidence. No new writer authorized.");
    }
    return false;
}

write_tags_task::write_tags_task(TagWriter_ptr tag_writer, CPreviewTagsDialog* origin,
    artwork_request_ptr reviewed_artwork, bool preview_artwork_confirmed) :
    m_tag_writer(std::move(tag_writer)),
    m_preview_origin(origin),
    m_preview_window(origin ? origin->m_hWnd : nullptr),
    m_preview_ticket(origin ? origin->preview_owner_ticket() : discogger_ui::preview_owner_ticket{}),
    m_artwork_request(reviewed_artwork ? reviewed_artwork : capture_artwork_request()),
    m_preview_artwork_confirmed(origin && reviewed_artwork && preview_artwork_confirmed),
    m_artwork_skip_flags(CONF.album_art_skip_default_cust),
    m_write_lease(discogger_write_safety::acquire_physical_write_lease()) {
    if (!m_write_lease) throw locked_task_exception("Another Discogger tag/artwork write is active");
}

bool write_tags_task::preview_origin_is_current() const noexcept {
    // The approved physical operation survives normal closing of its preview.
    // Only the original living window owning this same writer can be repainted.
    return m_preview_origin && !m_preview_ticket.expired() && g_discogs &&
        g_discogs->preview_tags_dialog == m_preview_origin &&
        ::IsWindow(m_preview_window) && m_preview_origin->m_hWnd == m_preview_window &&
        m_preview_origin->IsForWriter(m_tag_writer);
}

void write_tags_task::start() {
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed |
		threaded_process::flag_show_progress |
		threaded_process::flag_show_item,
		core_api::get_main_window(),
		"Writing tags..."
	);
}

void write_tags_task::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {

    // The worker only prepares tags; the physical SDK writer is scheduled by
    // on_success on the UI thread. Preparation can be non-interruptible, so
    // check cancellation both before and after it. A cancelled task must not
    // be promoted into a physical metadata/artwork write.
    p_abort.check();
    // A virtual/subsong projection, empty path, missing handle or duplicate
    // physical file must never reach the generic metadata tag writer.
    discogger_require_physical_targets(m_tag_writer->m_finfo_manager->items);
    p_abort.check();
    const auto& targets = m_tag_writer->m_finfo_manager->info_wrappers;
    for (size_t i = 0; i < targets.get_count(); ++i) {
        const auto& file = targets[i];
        if (file && file->original_captured && file->original_info.meta_find("CUESHEET") != SIZE_MAX)
            throw foo_discogs_exception("Embedded CUE sheet detected. This selection is read-only. No tags or artwork were submitted.");
    }
    m_tag_writer->write_tags();
    p_abort.check();

}

void write_tags_task::on_success(HWND p_wnd) {
    const auto validate_command = [&]() {
        if (prompt_flags != CONF.tag_save_flags || (direct_current && !direct_current()))
            throw foo_discogs_exception("Write stopped: the matching window, rules or selection changed.");
    };
    validate_command();
    // Revalidate on UI thread before destructive-change approval or artwork.
    const auto require_reload = [this]() {
        m_tag_writer->RequireFreshPreview();
        m_tag_writer->ResetMask();
        if (direct_status) direct_status("Cancelled - nothing submitted. Preview to reload.");
        if (preview_origin_is_current())
            m_preview_origin->refresh_write_action();
    };
    discogger_require_physical_targets(m_tag_writer->m_finfo_manager->items);

    // Explicit user approval is required for any deletion, including a
    // reduction in the number of values of a multivalue field. This runs on
    // the UI callback thread before ANY asynchronous SDK write is scheduled.
    std::size_t removed_fields = 0, removed_values = 0;
    std::set<std::string> removed_names;
    std::string affected;
    size_t affected_count = 0;
    const auto& finfo = m_tag_writer->m_finfo_manager;
    for (size_t index = 0; index < finfo->info_wrappers.get_count(); ++index) {
        const auto& wrapper = finfo->info_wrappers[index];
        if (!wrapper || !wrapper->mask || !wrapper->original_captured) continue;
        const auto report = discogger_write_safety::inspect_tag_deletions(
            wrapper->original_info, wrapper->info, [&](const char* name) {
                if (removed_names.size() >= 16 || !name) return;
                std::string safe;
                for (size_t c = 0; name[c] && c < 64; ++c) {
                    const unsigned char ch = static_cast<unsigned char>(name[c]);
                    safe.push_back(ch >= 32 && ch <= 126 ? static_cast<char>(ch) : '?');
                }
                removed_names.insert(std::move(safe));
            });
        if (report.cuesheet_modified) {
            finfo->discard_pending_changes();
            m_tag_writer->RequireFreshPreview();
            m_tag_writer->ResetMask();
            throw foo_discogs_exception("Writing cancelled: CUESHEET changes require a dedicated, tested cue editor. Original physical tags were not submitted.");
        }
        if ((report.removed_fields || report.removed_values) && ++affected_count <= 16) {
            affected += "\nSelection #" + std::to_string(index + 1) + ": fields=" +
                std::to_string(report.removed_fields) + ", values=" + std::to_string(report.removed_values);
        }
        removed_fields += report.removed_fields;
        removed_values += report.removed_values;
    }
    bool tag_deletions_approved = false;
    if (removed_fields || removed_values) {
        const bool saved_removal = CONF.remove_other_tags && (prompt_flags & TAGSAVE_NO_REMOVE_PROMPT);
        pfc::string8 warning;
        warning << "Discogger is about to REMOVE " << removed_fields
                << " metadata field(s) and " << removed_values
                << " multivalue entry/entries from physical files.\n\nAffected fields:";
        for (const auto& name : removed_names) warning << "\n - " << name.c_str();
        if (removed_names.size() >= 16) warning << "\n - (additional fields may be affected)";
        warning << "\n" << affected.c_str();
        if (affected_count > 16) warning << "\nAdditional affected files: " << (affected_count - 16);
        warning << "\n\nThese removals cannot be undone automatically after a partial disk write."
                << "\nContinue with this destructive operation?";
        if (!saved_removal && uMessageBox(p_wnd ? p_wnd : core_api::get_main_window(), warning.get_ptr(),
            "Discogger: confirm metadata removals",
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_APPLMODAL) != IDYES) {
            finfo->discard_pending_changes();
            require_reload();
            return;
        }
        validate_command();
        tag_deletions_approved = true;
    }

	// Prepare optional artwork, but never launch it until the physical tag
	// writer reports success. The previous code launched it immediately.
	std::function<void()> artwork_after_tags;
    const auto completion = std::make_shared<discogger_ui::write_workflow_completion>(workflow_complete);
	if (!m_tag_writer->tag_results_mask.size()) {

		int lpskip = m_artwork_skip_flags;
		bool lo_skip_global_defs = (LOWORD(lpskip)) & ARTSAVE_SKIP_USER_FLAG;
		bool user_wants_skip_write_artwork = (HIWORD(lpskip)) & ARTSAVE_SKIP_USER_FLAG;

		bool bskip_art = direct_current ? direct_skip_art : (user_wants_skip_write_artwork || lo_skip_global_defs);

		const auto& config = m_artwork_request->config;
        const auto& selection = m_artwork_request->selection;
        bool bconf_art_save = (config.save_album_art || config.save_artist_art || config.embed_album_art || config.embed_artist_art);
        bool bcustom_art_save = !(selection == multi_uartwork(config, m_tag_writer->GetRelease()));
        bool bfile_match = selection.file_match;

		if (!bskip_art && (bconf_art_save || bcustom_art_save)) {
            const bool ask_art = artwork_replacement_confirmation_required(*m_artwork_request,
                m_tag_writer->GetRelease(), bskip_art, false, (prompt_flags & TAGSAVE_NO_ART_PROMPT) != 0);
            // Preview approval is only valid for the exact captured request.
            // If late state makes a previously unreviewed risk applicable,
            // do not silently submit tags or artwork.
            if (ask_art && !direct_current && !m_preview_artwork_confirmed) {
                finfo->discard_pending_changes();
                require_reload();
                throw foo_discogs_exception("Artwork replacement was not confirmed. Reload and review before writing.");
            }
            if (direct_current && ask_art) {
                if (uMessageBox(p_wnd ? p_wnd : core_api::get_main_window(),
                    "The selected rules may replace existing artwork. Continue with tags and artwork?",
                    "Discogger: confirm artwork replacement", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                    finfo->discard_pending_changes();
                    require_reload();
                    return;
                }
                validate_command();
            }
            if (!approve_new_artwork_request(p_wnd)) {
                finfo->discard_pending_changes();
                require_reload();
                return;
            }
            const pfc::string8 release_id = m_tag_writer->GetRelease()->id;
            const metadb_handle_list physical_items = m_tag_writer->m_finfo_manager->items;
            const auto artwork_lease = m_write_lease;
            const auto artwork_request = m_artwork_request;
            // Bind every artwork target to its reviewed physical file, not just
            // the subset that will be submitted to the SDK metadata writer.
            std::vector<std::string> reviewed;
            if (finfo->info_wrappers.get_count() != physical_items.get_count() ||
                !discogger_write_safety::capture_reviewed_artwork_identities(
                    physical_items.get_count(), [&](size_t i) -> std::string {
                        const auto& wrapper = finfo->info_wrappers[i];
                        return wrapper && wrapper->original_captured
                            ? wrapper->original_physical_identity : std::string{};
                    }, reviewed))
                throw foo_discogs_exception("Tagging stopped: complete reviewed artwork target identities are unavailable. Reload and review files.");
            const auto reviewed_identities =
                std::make_shared<const std::vector<std::string>>(std::move(reviewed));
            if (!discogger_write_safety::reviewed_artwork_identities_match(
                    *reviewed_identities, physical_items.get_count(),
                    [&](size_t i) { return physical_items[i]->get_path(); },
                    metadata_identity_reader()))
                throw foo_discogs_exception("Tagging stopped: reviewed artwork targets changed. Reload and review files.");
            const bool single_cover = !bcustom_art_save && physical_items.get_count() == 1 &&
                config.save_album_art && !config.embed_album_art && !config.album_art_overwrite &&
                !config.album_art_fetch_all && !config.save_artist_art && !config.embed_artist_art &&
                static_cast<const pfc::string8&>(config.album_art_directory_string).equals("$directory_path(%path%)") &&
                static_cast<const pfc::string8&>(config.album_art_filename_string).equals("cover$ifequal(%IMAGE_NUMBER%,1,,_%IMAGE_NUMBER%)");
            completion->expect_artwork();
            artwork_after_tags = [release_id, physical_items, bfile_match, artwork_lease, artwork_request, reviewed_identities, single_cover, completion]() {
                auto identities = reviewed_identities;
                // Metadata readback remains independent of file-ID continuity.
                // A legitimate host replacement may have persisted the requested
                // tags, but without continuity evidence it needs fresh review
                // before any further mutation, including the no-op targets.
                try {
                    if (!discogger_write_safety::reviewed_artwork_identities_match(
                            *reviewed_identities, physical_items.get_count(),
                            [&](size_t i) { return physical_items[i]->get_path(); },
                            metadata_identity_reader()))
                        throw std::runtime_error("unverified artwork continuity");
                } catch (...) {
                    // Never inherit approval across a host replacement. Only a
                    // fresh physical read and explicit approval of the replacement
                    // can authorize one non-overwriting external cover.
                    if (single_cover && physical_items[0]->get_subsong_index() == 0) {
                        file_info_manager fresh(physical_items);
                        if (!fresh.read_infos()) throw foo_discogs_exception("Artwork stopped. Reload the file to review its tags.");
                        const auto& item = fresh.info_wrappers[0];
                        const char* saved = item->info.meta_get("DISCOGS_RELEASE_ID", 0);
                        if (!saved || item->info.meta_get_count_by_name("DISCOGS_RELEASE_ID") != 1 ||
                            !release_id.equals(saved) || item->physical_identity.empty() ||
                            item->physical_identity == reviewed_identities->at(0))
                            throw foo_discogs_exception("Artwork stopped. Check the current file and Discogs release ID.");
                        const auto path = discogger_native_media_path(physical_items[0]->get_path());
                        pfc::string8 prompt;
                        prompt << "The file identity changed after saving tags. The current file has Discogs release "
                            << release_id << ":\n\n" << path.c_str()
                            << "\n\nSave a separate cover beside this file? Existing images will not be overwritten. No tags will be written again.";
                        if (uMessageBox(core_api::get_main_window(), prompt.get_ptr(),
                            "Discogger - Confirm separate cover", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION | MB_APPLMODAL) != IDYES)
                            return;
                        identities = std::make_shared<const std::vector<std::string>>(1, item->physical_identity);
                    } else {
                    uMessageBox(core_api::get_main_window(),
                        "Artwork was not saved because the original file identity could not be confirmed. "
                        "Completed tag changes are preserved.\n\n"
                        "Check the files. To save the artwork, open Search Discogs again, "
                        "select the same release and review the preview before saving.",
                        "Discogger - Review artwork again", MB_OK | MB_ICONWARNING | MB_APPLMODAL);
                    return;
                    }
                }
                service_ptr_t<download_art_task> task =
                    new service_impl_t<download_art_task>(release_id, physical_items, bfile_match, artwork_lease, artwork_request, identities);
                task->workflow_complete = [completion]() { completion->verified_artwork(); };
                task->start();
            };
		}
	}
    // The SDK payload is independent, but the live file-info manager is
    // still owned by its asynchronous completion. Never regenerate from it
    // here: failure cleanup may restore wrappers while a worker reads them.
    m_tag_writer->RequireFreshPreview();
    m_tag_writer->ResetMask();
    validate_command();
    m_tag_writer->m_finfo_manager->write_infos(std::move(artwork_after_tags), m_write_lease, tag_deletions_approved, direct_status,
        [completion]() { completion->verified_tags(); });
    // Presentation failure after a confirmed submission cannot trigger
    // on_error/discard while the physical SDK callback still owns the data.
    try {
        if (preview_origin_is_current()) {
            auto* detail = g_discogs->preview_modal_tag_dialog;
            if (detail && ::IsWindow(detail->m_hWnd) && detail->IsForWriter(m_tag_writer))
                ::DestroyWindow(detail->m_hWnd);
            if (preview_origin_is_current()) m_preview_origin->refresh_write_action();
        }
    } catch (...) {
        log_msg("Tag submission recorded; reload-review presentation failed.");
    }

}

void write_tags_task::on_abort(HWND p_wnd) {
    // A cancelled modeless task must revoke both independent preview states.
    on_error(p_wnd);
}

void write_tags_task::on_error(HWND p_wnd) {
    // A metadata restoration may itself throw (for example on allocation).
    // Always attempt the selection reset as well; never let cleanup escape
    // the SDK's on_done/on_abort callback and crash the foobar UI thread.
    m_tag_writer->RequireFreshPreview();
    const unsigned cleanup_failures = discogger_write_safety::cleanup_failed_preview(
        [this]() { m_tag_writer->m_finfo_manager->discard_pending_changes(); },
        [this]() { m_tag_writer->ResetMask(); });
    if (preview_origin_is_current()) {
        try { m_preview_origin->refresh_write_action(); } catch (...) {}
    }
    if (direct_status) direct_status("Write stopped - inspect the error and use Preview to reload.");
    if (cleanup_failures) {
        add_error("Tagging stopped: preview cleanup was incomplete. Reload the physical tags and regenerate the preview before retrying.", true);
        display_errors();
    }
}


class att_vcmp {
	af m_att = af::alb_emb;
public:
	att_vcmp(af att_flg) : m_att(att_flg) {}
	void set(af att_flg) { m_att = att_flg; }

	std::function< bool(const uartwork&, const uartwork&) > comp_uart_att = [=](const uartwork& left, const uartwork& right) {
		// Lambda function to compare 2 uartworks
		bool is_album = false;

		if (m_att == af::alb_sd)
			return (left.ucfg_album_save_to_dir == right.ucfg_album_save_to_dir);
		if (m_att == af::alb_ovr)
			return (left.ucfg_album_ovr == right.ucfg_album_ovr);
		else if (m_att == af::alb_emb)
			return (left.ucfg_album_embed == right.ucfg_album_embed);
		else if (m_att == af::art_sd)
			return (left.ucfg_art_save_to_dir == right.ucfg_art_save_to_dir);
		else if (m_att == af::art_ovr)
			return (left.ucfg_art_ovr == right.ucfg_art_ovr);
		else if (m_att == af::art_emb)
			return (left.ucfg_art_embed == right.ucfg_art_embed);
		return false;
	};
};

download_art_task::download_art_task(pfc::string8 release_id, metadb_handle_list items, bool file_match,
    discogger_write_safety::async_write_gate::lease write_lease, artwork_request_ptr request,
    std::shared_ptr<const std::vector<std::string>> reviewed_identities) :
    release_id(release_id), items(items), m_file_match(file_match),
    m_artwork_request(request ? std::move(request) : capture_artwork_request()),
    m_reviewed_identities(std::move(reviewed_identities)),
    m_write_lease(write_lease ? std::move(write_lease) : discogger_write_safety::acquire_physical_write_lease()) {
    if (!m_write_lease) throw locked_task_exception("Another Discogger tag/artwork write is active");
}

const char* download_art_task::fatal_failure_context() const {
    static const char* warning = "Artwork did not complete. Earlier sidecar or embedded images may already have changed; "
           "any preceding tag commit is not rolled back. Inspect affected physical files before retrying.";
    try {
        m_artwork_report = std::string(warning) + discogger_write_safety::artwork_failure_report(m_artwork_journal);
        return m_artwork_report.c_str();
    } catch (...) { return warning; }
}

void download_art_task::on_success(HWND) {
    // Successful task return alone is not physical readback. Require a fully
    // sealed/finished plan and terminal receipts, never close on uncertainties.
    using state = discogger_write_safety::artwork_receipt_state;
    const auto& entries = m_artwork_journal.entries();
    if (!workflow_complete || errors.get_count() || !m_artwork_journal.plan_sealed() ||
        m_artwork_journal.plan_dispatched() != m_artwork_journal.plan_size() ||
        entries.size() < m_artwork_journal.plan_size()) return;
    for (const auto& entry : entries)
        if (entry.state != state::verified && entry.state != state::unchanged &&
            entry.state != state::skipped_existing) return;
    workflow_complete();
}

void download_art_task::on_error(HWND) {
    artwork_review.remember_failed(m_artwork_journal);
}

void download_art_task::on_abort(HWND) {
    artwork_review.remember_failed(m_artwork_journal);
    // The host reports cancellation without a fatal error. Sequential artwork
    // operations may already have committed; never imply an all-or-nothing abort.
    add_error("Artwork cancelled.", true);
    add_error(fatal_failure_context(), true);
    display_errors();
}

void download_art_task::start() {
    if (!approve_new_artwork_request(core_api::get_main_window(), &m_artwork_marker_path)) return;
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed |
		threaded_process::flag_show_progress |
		threaded_process::flag_show_item,
		core_api::get_main_window(),
		"Downloading album/artist art..."
	);
}

void download_art_task::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    const auto& request = *m_artwork_request;
    const auto& config = request.config;
    const auto& selection = request.selection;
    std::map<pfc::string8, MemoryBlock> done_fetches;
    discogger_write_safety::artwork_batch_plan plan(m_artwork_journal,
        discogger_write_safety::make_artwork_native_identity_reader(),
		discogger_write_safety::make_artwork_native_destination_reader(),
        discogger_write_safety::make_artwork_native_version_reader());
    // The direct and chained artwork paths require the same physical target gate.
    discogger_require_physical_targets(items);
    if (m_reviewed_identities && m_reviewed_identities->size() != items.get_count())
        throw foo_discogs_exception("Dependent artwork withheld: reviewed selection count changed. Reload and review.");
    for (size_t index = 0; index < items.get_count(); ++index) {
        // Check the original witness in the SAME plan identity capture, not
        // a separate preliminary read that could bind a replacement object.
        const auto* reviewed = m_reviewed_identities ? &m_reviewed_identities->at(index) : nullptr;
        if (!plan.protect_physical(discogger_native_media_path(items[index]->get_path()).c_str(), reviewed))
            throw foo_discogs_exception("Artwork target identity is ambiguous, duplicated or no longer reviewed. No artwork writer started; reload and review.");
    }

	size_t lkey = encode_mr(0, release_id);
	Release_ptr release = discogs_interface->get_release(lkey, p_status, p_abort);

	bool bfile_match = selection.file_match;
	multi_uartwork multi_uartconf = multi_uartwork(config, release);

	bool bconf_album_save_or_embed = config.save_album_art || config.embed_album_art;
	bool bconf_artist_save_or_embed = config.save_artist_art || config.embed_artist_art;

	att_vcmp cust_cmp(af::alb_sd);
	bool bcust_album_save;
	bool bcust_album_embed;
	bool bcust_artist_save;
	bool bcust_artist_embed;

	if (selection.vuart.size() != multi_uartconf.vuart.size()) {
		bcust_album_save = bcust_album_embed = true;
		bcust_artist_save = bcust_artist_embed = true;
	}
	else {
			bcust_album_save = bfile_match || !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
			cust_cmp.set(af::alb_ovr);
			bcust_album_save |= !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
			cust_cmp.set(af::alb_emb);
			bcust_album_embed = !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);


			cust_cmp.set(af::art_sd);
			bcust_artist_save = bfile_match || !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
			cust_cmp.set(af::art_ovr);
			bcust_artist_save |= !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
			cust_cmp.set(af::art_emb);
			bcust_artist_embed = !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
	}
	bool bcust_album_save_or_embed = bcust_album_save || bcust_album_embed;
	bool bcust_artist_save_or_embed = bcust_artist_save || bcust_artist_embed;

	if (bconf_album_save_or_embed || bcust_album_save_or_embed) {

		art_download_attribs ada_mod;
		pfc::array_t<pfc::string8> done_files;

		size_t cartist_art = 0;

		for (ReleaseArtist_ptr wra : release->artists) {
			cartist_art += wra->full_artist->images.get_count();
		}

		bit_array_bittable dummy_saved_mask(release->images.get_count() + cartist_art);

		for (size_t i = 0; i < items.get_count(); i++) {

			bool bcall = false;
			bool bfile_match = m_file_match;

			if (bconf_album_save_or_embed && !bcust_album_save_or_embed) {

				ada_mod = art_download_attribs(config.save_album_art, config.embed_album_art, config.album_art_overwrite, config.album_art_fetch_all, false, {}, bfile_match, bcust_album_save_or_embed);
				bcall = true;
			}
			else {

				bool bitem_write = selection.save_to_dir(art_src::alb);
				bool bitem_embed = selection.embed_art(art_src::alb);
				bool bitem_overwrite = selection.ovr_art(art_src::alb);
				bool bitem_fetch_all = true;

				if (bitem_write || bitem_embed) {
					ada_mod = art_download_attribs(bitem_write, bitem_embed, bitem_overwrite, bitem_fetch_all /*always true, enter image loop*/, false, {}, bfile_match, bcust_album_save_or_embed);
					bcall = true;
				}
			}

			if (bcall) {
				g_discogs->save_album_art(release, items[i], ada_mod, request.guids, dummy_saved_mask, done_files, done_fetches, p_status, p_abort, request, &m_artwork_journal, &plan);
			}
		}
	}

	if (bconf_artist_save_or_embed || bcust_artist_save_or_embed) {

		art_download_attribs ada_mod;
		pfc::array_t<pfc::string8> done_files;

		size_t cartist_art = 0;

		for (ReleaseArtist_ptr wra : release->artists) {
			cartist_art += wra->full_artist->images.get_count();
		}

		bit_array_bittable dummy_saved_mask(release->images.get_count() + cartist_art);

		for (size_t i = 0; i < items.get_count(); i++) {

			bool bcall = false;
			bool bfile_match = m_file_match;

			if (bconf_artist_save_or_embed && !bcust_artist_save_or_embed) {

				ada_mod = art_download_attribs(config.save_artist_art, config.embed_artist_art, config.artist_art_overwrite, config.artist_art_fetch_all, false, {}, bfile_match, bcust_artist_save_or_embed);
				bcall = true;
			}
			else {

				bool bitem_write = selection.save_to_dir(art_src::art);
				bool bitem_embed = selection.embed_art(art_src::art);
				bool bitem_overwrite = selection.ovr_art(art_src::art);
				bool bitem_fetch_all = true;

				if (bitem_write || bitem_embed) {
					ada_mod = art_download_attribs(bitem_write, bitem_embed, bitem_overwrite, bitem_fetch_all /*always true, need to loop all images*/, false, {}, bfile_match, bcust_artist_save_or_embed);
					bcall = true;
				}
			}

			if (bcall) {
				g_discogs->save_artist_art(release, items[i], ada_mod, request.guids, dummy_saved_mask, done_files, done_fetches, p_status, p_abort, request, &m_artwork_journal, &plan);
			}
		}
	}
    discogger_write_safety::artwork_restart_marker marker(m_artwork_marker_path);
    plan.execute([&]() { p_abort.check(); }, [](size_t) {},
        [&] { marker.arm(); }, [&] { marker.clear(); });
}

download_art_paths_task::download_art_paths_task(CTrackMatchingDialog* m_dialog, pfc::string8 release_id, 
	metadb_handle_list items, pfc::array_t<GUID> album_art_ids, bool to_path_only, bool file_match) :
	m_dialog(m_dialog), m_release_id(release_id), m_items(items),
	m_album_art_ids(album_art_ids), m_to_path_only(to_path_only), m_file_match(file_match),
    m_artwork_request(capture_artwork_request()),
    m_write_lease(to_path_only ? discogger_write_safety::async_write_gate::lease{}
                               : discogger_write_safety::acquire_physical_write_lease()) {

}

void download_art_paths_task::start() {
    if (!m_to_path_only && m_write_lease && !approve_new_artwork_request(core_api::get_main_window(), &m_artwork_marker_path)) return;
    // Record the live initiating window on the UI thread, before modeless IO.
    if (m_dialog && g_discogs && g_discogs->track_matching_dialog == m_dialog &&
        ::IsWindow(m_dialog->m_hWnd))
        m_owner_window = m_dialog->m_hWnd;
    else
        m_owner_window = nullptr;
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed |
		threaded_process::flag_show_progress |
		threaded_process::flag_show_item,
		core_api::get_main_window(),
		"Downloading album/artist art..."
	);
}

void download_art_paths_task::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    const auto& request = *m_artwork_request;
    const auto& config = request.config;
    const auto& selection = request.selection;
    std::map<pfc::string8, MemoryBlock> done_fetches;
    discogger_write_safety::artwork_batch_plan plan(m_artwork_journal,
        discogger_write_safety::make_artwork_native_identity_reader(),
		discogger_write_safety::make_artwork_native_destination_reader(),
        discogger_write_safety::make_artwork_native_version_reader());
    if (!m_to_path_only) {
        if (!m_write_lease) {
            throw locked_task_exception("Another Discogger physical tag/artwork write is still active.");
        }
        discogger_require_physical_targets(m_items);
        for (size_t index = 0; index < m_items.get_count(); ++index) {
            if (!plan.protect_physical(discogger_native_media_path(m_items[index]->get_path()).c_str()))
                throw foo_discogs_exception("Artwork plan contains an ambiguous or duplicate physical path. No artwork writer started.");
        }
    } else if (discogger_inspect_file_targets(m_items, false) != discogger_write_safety::target_batch_decision::ready) {
        // Previews may include CUE subsongs and multiple tracks per file;
        // reject only unusable handles/paths, never perform a physical write.
        throw foo_discogs_exception("Artwork preview stopped: invalid or empty file target.");
    }

	size_t lkey = encode_mr(0, m_release_id);
	Release_ptr release = discogs_interface->get_release(lkey, p_status, p_abort);

	bit_array_bittable saved_mask(m_album_art_ids.size());
	bool bfile_match = selection.file_match;

	multi_uartwork multi_uartconf = multi_uartwork(config, release);

	if (!multi_uartconf.vuart.size()) {
		//do not save artwork configuration ?
		return;
	}

	bool bconf_album_save_or_embed = config.save_album_art || config.embed_album_art;
	bool bconf_artist_save_or_embed = config.save_artist_art || config.embed_artist_art;

	att_vcmp cust_cmp(af::alb_sd);
	bool bcust_album_save;
	bool bcust_album_embed;
	bool bcust_artist_save;
	bool bcust_artist_embed;

	if (selection.vuart.size() != multi_uartconf.vuart.size()) {
		bcust_album_save = bcust_album_embed = true;
		bcust_artist_save = bcust_artist_embed = true;
	}
	else {
		bcust_album_save = bfile_match || !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
		cust_cmp.set(af::alb_ovr);
		bcust_album_save |= !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
		cust_cmp.set(af::alb_emb);
		bcust_album_embed = !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);


		cust_cmp.set(af::art_sd);
		bcust_artist_save = bfile_match || !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
		cust_cmp.set(af::art_ovr);
		bcust_artist_save |= !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
		cust_cmp.set(af::art_emb);
		bcust_artist_embed = !std::equal(selection.vuart.begin(), selection.vuart.end(), multi_uartconf.vuart.begin(), cust_cmp.comp_uart_att);
	}
	bool bcust_album_save_or_embed = bcust_album_save || bcust_album_embed;
	bool bcust_artist_save_or_embed = bcust_artist_save || bcust_artist_embed;

	if (bconf_album_save_or_embed || bcust_album_save_or_embed) {

		pfc::array_t<pfc::string8> done_files;
		art_download_attribs ada_mod;

		for (size_t i = 0; i < m_items.get_count(); i++) {

			bool becall = false;
			bool bfile_match = m_file_match;

			if (bconf_album_save_or_embed && !bcust_album_save_or_embed) {

				ada_mod = art_download_attribs(config.save_album_art, config.embed_album_art, config.album_art_overwrite, config.album_art_fetch_all, m_to_path_only, {}, bfile_match, bcust_album_save_or_embed);
				becall = true;
			}
			else {

				bool bitem_write = selection.save_to_dir(art_src::alb);
				bool bitem_embed = selection.embed_art(art_src::alb);
				bool bitem_overwrite = selection.ovr_art(art_src::alb);
				bool bitem_fetch_all = true;

				if (bitem_write || bitem_embed) {
					ada_mod = art_download_attribs(bitem_write, bitem_embed, bitem_overwrite, true /*always true to image loop*/, m_to_path_only, {}, bfile_match, bcust_album_save_or_embed);
					becall = true;
				}
			}

			if (becall) {

				g_discogs->save_album_art(release, m_items[i], ada_mod, m_album_art_ids, saved_mask, done_files, done_fetches, p_status, p_abort, request, &m_artwork_journal, m_to_path_only ? nullptr : &plan);

				if (m_to_path_only) for (size_t walk = 0; walk < done_files.size(); walk++) {
					m_vres.emplace_back(std::pair(done_files[walk].get_ptr(), saved_mask));
				}
			}
		}
	}

	if (bconf_artist_save_or_embed || bcust_artist_save_or_embed) {

		art_download_attribs ada_mod;
		pfc::array_t<pfc::string8> done_files;

		for (size_t i = 0; i < m_items.get_count(); i++) {

			bool bcall = false;
			bool bfile_match = m_file_match;

			if (bconf_artist_save_or_embed && !bcust_artist_save_or_embed) {

				ada_mod = art_download_attribs(config.save_artist_art, config.embed_artist_art, config.artist_art_overwrite, config.artist_art_fetch_all, m_to_path_only, {}, bfile_match, bcust_artist_save_or_embed);
				bcall = true;
			}
			else {

				bool bitem_write = selection.save_to_dir(art_src::art);
				bool bitem_embed = selection.embed_art(art_src::art);
				bool bitem_overwrite = selection.ovr_art(art_src::art);
				bool bitem_fetch_all = true;

				if (bitem_write || bitem_embed) {

					ada_mod = art_download_attribs(bitem_write, bitem_embed, bitem_overwrite, bitem_fetch_all /*always true to loop all images*/, m_to_path_only, {}, bfile_match, bcust_artist_save_or_embed);
					bcall = true;
				}
			}

			if (bcall) {

				g_discogs->save_artist_art(release, m_items[i], ada_mod, m_album_art_ids, saved_mask, done_files, done_fetches, p_status, p_abort, request, &m_artwork_journal, m_to_path_only ? nullptr : &plan);

				if (m_to_path_only) for (size_t walk = 0; walk < done_files.size(); walk++) {
					m_vres.emplace_back(std::pair(done_files[walk].get_ptr(), saved_mask));
				}
			}
		}
	}
    if (!m_to_path_only) {
        discogger_write_safety::artwork_restart_marker marker(m_artwork_marker_path);
        plan.execute([&]() { p_abort.check(); }, [&](size_t index) { saved_mask.set(index, true); },
            [&] { marker.arm(); }, [&] { marker.clear(); });
        m_vres.emplace_back(pfc::string8(), saved_mask);
    }
}

const char* download_art_paths_task::fatal_failure_context() const {
    if (m_to_path_only) return nullptr; // A preview cannot write physical art.
    static const char* warning = "Artwork did not complete. Earlier sidecar or embedded images may already have changed. "
           "Inspect affected physical files before retrying.";
    try {
        m_artwork_report = std::string(warning) + discogger_write_safety::artwork_failure_report(m_artwork_journal);
        return m_artwork_report.c_str();
    } catch (...) { return warning; }
}

void download_art_paths_task::on_error(HWND) {
    if (!m_to_path_only) artwork_review.remember_failed(m_artwork_journal);
}

void download_art_paths_task::on_abort(HWND) {
    if (m_to_path_only) return;
    artwork_review.remember_failed(m_artwork_journal);
    add_error("Artwork cancelled.", true);
    add_error(fatal_failure_context(), true);
    display_errors();
}

void download_art_paths_task::on_success(HWND p_wnd) {

	std::shared_ptr<std::vector<std::pair<pfc::string8, bit_array_bittable>>> vpaths = std::make_shared<std::vector<std::pair<pfc::string8, bit_array_bittable>>>(m_vres);
#ifdef SIM_VA_MA_BETA
	CONF.find_release_dlg_flags &= ~CFindReleaseDialog::FLG_VA_AS_MA;
	CONF.save(CConf::cfgFilter::CONF, CONF, CFG_FIND_RELEASE_DIALOG_FLAG);

	if (g_discogs->configuration_dialog && IsWindow(g_discogs->configuration_dialog->m_hWnd)) {
		CConfigurationDialog* cfgdlg = static_cast<CConfigurationDialog*>(g_discogs->configuration_dialog);
		BOOL bdummy = 0;
		cfgdlg->OnCustomMsg_VA_as_MA_Reset(0, 0, 0, bdummy);
	}
#endif

    // Never dereference a dialog that may have been destroyed or replaced
    // while the artwork query was running in the background.
    if (!m_owner_window || !::IsWindow(m_owner_window) || !g_discogs ||
        !g_discogs->track_matching_dialog ||
        g_discogs->track_matching_dialog != m_dialog ||
        g_discogs->track_matching_dialog->m_hWnd != m_owner_window)
        return;
    g_discogs->track_matching_dialog->process_download_art_paths_done(
        m_release_id, vpaths, m_album_art_ids);
}


find_deleted_releases_task::find_deleted_releases_task(metadb_handle_list items) : m_items(items), m_finfo_manager(items) {
	m_finfo_manager.read_infos();
}

void find_deleted_releases_task::start() {
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed |
		threaded_process::flag_show_progress |
		threaded_process::flag_show_item,
		core_api::get_main_window(),
		"Finding deleted releases..."
	);
}

void find_deleted_releases_task::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {
	const size_t item_count = m_finfo_manager.get_item_count();

	pfc::string8 release_id;
	pfc::array_t<pfc::string8> finished;
	size_t finished_count = 0;

	for (size_t i = 0; i < item_count && !p_abort.is_aborting(); i++) {
		metadb_handle_ptr item = m_finfo_manager.get_item_handle(i);
		pfc::string8 formatted_release_name;
		item->format_title(nullptr, formatted_release_name, g_discogs->release_name_script, nullptr);

		p_status.set_item(formatted_release_name.get_ptr());
		p_status.set_progress(i + 1, item_count);

		file_info &finfo = m_finfo_manager.get_item(i);

		if (!g_discogs->file_info_get_tag(item, finfo, TAG_RELEASE_ID, release_id)) {
			continue;
		}

		bool duplicate = false;
		for (size_t j = 0; j < finished_count; j++) {
			if (STR_EQUAL(finished[j], release_id)) {
				duplicate = true;
				break;
			}
		}
		if (duplicate) {
			continue;
		}

		finished.append_single(release_id);
		finished_count++;

		try {
			size_t lkey = encode_mr(0, release_id);
			discogs_interface->get_release(lkey, p_status, p_abort, true, true);
		}
		catch (http_404_exception) {
			m_deleted_items.add_item(item);
		}
		catch (network_exception &e) {
			pfc::string8 error("release ");
			error << release_id;
			add_error(error, e, true);
			return;
		}
		catch (foo_discogs_exception &e) {
			pfc::string8 error("release ");
			error << release_id;
			add_error(error, e); //true);
		}
	}
}

void find_deleted_releases_task::on_success(HWND p_wnd) {
	finish();
}

void find_deleted_releases_task::on_abort(HWND p_wnd) {
}

void find_deleted_releases_task::on_error(HWND p_wnd) {
	finish();
}

void find_deleted_releases_task::finish() {
	if (m_deleted_items.get_count() > 0) {
		static_api_ptr_t<playlist_manager> pm;
		size_t playlist_id = pm->create_playlist("foo_discogger: invalid release ids", ~0, ~0);

		bit_array_true dummy;
		pm->playlist_insert_items(playlist_id, 0, m_deleted_items, dummy);
		pm->set_active_playlist(playlist_id);
	}
}


find_releases_not_in_collection_task::find_releases_not_in_collection_task(metadb_handle_list items) : items(items), m_finfo_manager(items) {
	m_finfo_manager.read_infos();
}

void find_releases_not_in_collection_task::start() {
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed |
		threaded_process::flag_show_progress |
		threaded_process::flag_show_item,
		core_api::get_main_window(),
		"Finding releases not in collection..."
		);
}

void find_releases_not_in_collection_task::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {
	p_status.set_progress(0, 1);
	
	const pfc::array_t<pfc::string8> &collection = discogs_interface->get_collection(p_status, p_abort);
	const size_t collection_count = collection.get_count();

	p_status.set_item("Checking for missing releases...");
	p_status.set_progress(1, 1);
	
	const size_t item_count = m_finfo_manager.get_item_count();
	pfc::string8 release_id;

	for (size_t i = 0; i < item_count && !p_abort.is_aborting(); i++) {
		file_info &finfo = m_finfo_manager.get_item(i);
		metadb_handle_ptr item = m_finfo_manager.get_item_handle(i);

		if (!g_discogs->file_info_get_tag(item, finfo, TAG_RELEASE_ID, release_id)) {
			continue;
		}

		bool found = false;
		for (size_t j = 0; j < collection_count; j++) {
			if (STR_EQUAL(collection[j], release_id)) {
				found = true;
				break;
			}
		}
		if (!found) {
			missing_items.add_item(item);
		}
	}
}

void find_releases_not_in_collection_task::on_success(HWND p_wnd) {
	finish();
}

void find_releases_not_in_collection_task::on_abort(HWND p_wnd) {
}

void find_releases_not_in_collection_task::on_error(HWND p_wnd) {
	finish();
}

void find_releases_not_in_collection_task::finish() {
	if (missing_items.get_count() > 0) {
		static_api_ptr_t<playlist_manager> pm;
		size_t playlist_id = pm->create_playlist("foo_discogger: not in collection", ~0, ~0);

		bit_array_true dummy;
		pm->playlist_insert_items(playlist_id, 0, missing_items, dummy);
		pm->set_active_playlist(playlist_id);
	}
}


void get_artist_process_callback::start(HWND parent) {
    m_owner_window = parent;
    // The owner dialog is accessed only on the GUI thread, never by safe_run.
    if (g_discogs && g_discogs->find_release_dialog &&
        g_discogs->find_release_dialog->m_hWnd == parent)
        m_search_ticket = g_discogs->find_release_dialog->current_search_request();
	pfc::string8 msg;
	msg << "Loading artist id " << m_artist_id << ": " << m_artist_name;

	threaded_process::g_run_modeless(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed,
		parent,
		msg
	);
}

bool get_artist_process_callback::check_in() {
	std::lock_guard lg(g_discogs->mx_vArtistLoadReleasesTasks);
	auto found_it =
		std::find_if(g_discogs->vArtistLoadReleasesTasks.begin(), g_discogs->vArtistLoadReleasesTasks.end(), [&](const pfc::string8& e) {
		return e.equals(m_artist_id); });
	bool found = found_it != std::end(g_discogs->vArtistLoadReleasesTasks);

	if (found) {
		return false;
	}
	else {
		g_discogs->vArtistLoadReleasesTasks.emplace_back(m_artist_id);
	}
	return true;
}

void get_artist_process_callback::check_out() {
	if (!m_artist_load_registered) return;
	std::lock_guard lg(g_discogs->mx_vArtistLoadReleasesTasks);
	auto found_it =
		std::find_if(g_discogs->vArtistLoadReleasesTasks.begin(), g_discogs->vArtistLoadReleasesTasks.end(), [&](const pfc::string8& e) {
		return e.equals(m_artist_id); });
	bool found = found_it != std::end(g_discogs->vArtistLoadReleasesTasks);
	if (found) {
		g_discogs->vArtistLoadReleasesTasks.erase(found_it);
	}
	m_artist_load_registered = false;
}

void get_artist_process_callback::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {

	if (m_bload_releases) {
		m_artist_load_registered = check_in();
		if (!m_artist_load_registered) {
			return;
		}
	}

	bool bsimple_list_sel = (m_cupdsrc == updRelSrc::ArtistProfile) && !m_bload_releases && !m_cupdsrc.oninit;

	m_artist = discogs_interface->get_artist(m_artist_id, m_bload_releases, p_status, p_abort,
		false, false, m_cupdsrc != updRelSrc::ArtistProfile, bsimple_list_sel);

    // A failed/empty provider result must not dereference a null artist.
    if (!m_artist) {
        p_status.set_item("artist details are not available.");
        return;
    }

	pfc::string8 status_msg;
	if (!(m_artist->loaded_preview || m_artist->loaded)) {
		status_msg = "artist details are not available.";
	}
	else if (m_artist->loaded_releases) {
		status_msg = "formatting artist releases...";
	}
	else {
		status_msg = "formatting artist preview...";
	}

	p_status.set_item(status_msg);
}

void get_artist_process_callback::on_success(HWND p_wnd) {

	// Release our marker even if the SDK returned a null artist. A duplicate
	// task never acquired the marker and must not cancel the real owner's load.
	if (m_bload_releases) {
		check_out();
	}

	if (m_artist) {

        // Honor a request made while an earlier artist load was running.
        const bool retry_refresh = m_bload_releases && m_artist->release_refresh.pending();

        // A finished network task must not target a closed/replaced dialog.
        if (!m_owner_window || !::IsWindow(m_owner_window) ||
            !g_discogs || !g_discogs->find_release_dialog ||
            g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
            return;

		//artist history
		//todo: only using search button
		if (m_cupdsrc != updRelSrc::ArtistProfile) {
			g_discogs->find_release_dialog->add_history(oplog_type::artist, kHistoryGetArtist, "", "", m_artist->id, m_artist->name);
		}

		// History may dispatch synchronous UI messages or close the dialog.
        if (!::IsWindow(m_owner_window) || !g_discogs ||
            !g_discogs->find_release_dialog ||
            g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
            !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
            return;

        // Already on the UI thread after both request checks. Starting another
        // locked worker just to set progress can silently lose a completed load.
        PFC_ASSERT(core_api::is_main_thread());
        g_discogs->find_release_dialog->on_get_artist_done(m_cupdsrc, m_artist);
        if (retry_refresh && m_owner_window && ::IsWindow(m_owner_window) &&
            g_discogs && g_discogs->find_release_dialog &&
            g_discogs->find_release_dialog->m_hWnd == m_owner_window &&
            g_discogs->find_release_dialog->is_current_search_request(m_search_ticket)) {
            CFindReleaseDialog* dlg = g_discogs->find_release_dialog;
            if (::IsWindow(dlg->m_hWnd) &&
                dlg->m_alist.Get_Selected_Id().equals(m_artist->id)) {
                cupdRelSrc refresh(updRelSrc::ArtistList);
                refresh.extended = true;
                dlg->convey_artist_list_selection(refresh);
            }
        }
	}
}

void get_artist_process_callback::on_abort(HWND p_wnd) {

	if (m_bload_releases) {
		check_out();
	}
}

void get_artist_process_callback::on_error(HWND p_wnd) {

	on_abort(p_wnd);
}


void get_multi_artists_process_callback::start(HWND parent) {
    m_owner_window = parent;
    // The owner dialog is accessed only on the GUI thread, never by safe_run.
    if (g_discogs && g_discogs->find_release_dialog &&
        g_discogs->find_release_dialog->m_hWnd == parent)
        m_search_ticket = g_discogs->find_release_dialog->current_search_request();
	pfc::string8 msg;
	std::string msg_ids;
	for (const auto& artist_id : m_artist_ids) msg_ids += (std::to_string(artist_id) + " ");

	msg << "Loading multiple artists " << msg_ids.c_str();

	threaded_process::g_run_modeless(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed,
		parent,
		msg
	);
}

bool get_multi_artists_process_callback::check_in() {
	std::lock_guard lg(g_discogs->mx_vArtistLoadReleasesTasks);
	for (size_t artist_id : m_artist_ids) {
		pfc::string8 walk_str_id; walk_str_id << artist_id;
		auto found_it =
			std::find_if(g_discogs->vArtistLoadReleasesTasks.begin(), g_discogs->vArtistLoadReleasesTasks.end(), [&](const pfc::string8& e) {
			return e.equals(walk_str_id); });
		bool found = found_it != std::end(g_discogs->vArtistLoadReleasesTasks);

		if (found) {
			continue;
		}
		else {
			pfc::string8 walk_str_id; walk_str_id << artist_id;
			m_checked_in_artist_ids.emplace_back(walk_str_id);
			g_discogs->vArtistLoadReleasesTasks.emplace_back(std::move(walk_str_id));
		}
	}
	return !m_checked_in_artist_ids.empty();
}

void get_multi_artists_process_callback::check_out() {
    // A completion and a later abort/error may both arrive. Only remove
    // markers this particular task still owns, and consume that ownership
    // exactly once while the shared registry mutex is held.
    std::lock_guard lg(g_discogs->mx_vArtistLoadReleasesTasks);
    discogger_async::release_owned_ids(
        m_checked_in_artist_ids, g_discogs->vArtistLoadReleasesTasks,
        [](const pfc::string8& owned, const pfc::string8& registered) {
            return owned.equals(registered);
        });
}

void get_multi_artists_process_callback::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {

    // When every ID is owned by another worker, check_in() returns false.
    // Still enumerate the selected artists for the UI; the per-ID ownership
    // gate below suppresses every duplicate *release* download. Returning
    // here used to publish an empty artist preview for a valid selection.
    if (m_bload_releases) check_in();

	size_t count = 0;
	for (auto artist_id : m_artist_ids) {

		pfc::string8 status_title("Get multi-artists... ");
		status_title << (PFC_string_formatter() << count + 1 << " of " << m_artist_ids.size()).c_str();
		p_status.set_title(status_title);
        // Preserve every artist in the selection, but do not launch a second
        // release download for an ID already owned by another worker.
        // check_in() registered only IDs present in m_checked_in_artist_ids.
        pfc::string8 registry_id;
        registry_id << artist_id;
        const bool owns_release_id = !m_bload_releases ||
            discogger_async::owns_id(m_checked_in_artist_ids, registry_id,
                [](const pfc::string8& owned, const pfc::string8& wanted) {
                    return owned.equals(wanted);
                });
        const bool first = count++ == 0;
        const bool release_requested = first ? m_cupdsrc.extended : m_bload_releases;
        const bool fetch_releases = discogger_async::should_load_owned_releases(
            release_requested, owns_release_id);
        Artist_ptr artist = discogs_interface->get_artist(
            std::to_string(artist_id).c_str(), fetch_releases, p_status, p_abort,
            false, false, m_cupdsrc != updRelSrc::ArtistProfile && m_bload_releases);

		m_artists.add_item(std::move(artist));
	}

	p_status.set_item("formatting artists preview...");
}

void get_multi_artists_process_callback::on_success(HWND p_wnd) {

	if (m_bload_releases) {
		check_out();
	}
    if (!m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
        return;

	if (m_artists.get_count()) {
		m_cupdsrc.oninit = true;
		g_discogs->find_release_dialog->on_get_artist_done(m_cupdsrc, m_artists[0]);
		if (m_artists.get_count() > 1) {
			pfc::array_t<Artist_ptr>tail; tail.resize(m_artists.get_count() - 1);
			int c = 1;
			for (auto & ti : tail) {
				ti.swap(m_artists[c++]);
			}
			m_artists.force_reset();
            // The first callback may have closed the modeless window.
            if (::IsWindow(m_owner_window) && g_discogs &&
                g_discogs->find_release_dialog &&
                g_discogs->find_release_dialog->m_hWnd == m_owner_window)
                g_discogs->find_release_dialog->on_search_artist_done_if_current(m_search_ticket, tail, pfc::array_t<Artist_ptr>(), true);
		}
	}
}

void get_multi_artists_process_callback::on_error(HWND p_wnd) {

	if (m_bload_releases) {
		check_out();
	}

	pfc::array_t<Artist_ptr>tail;

	m_artists.force_reset();
    if (!m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
        return;
	g_discogs->find_release_dialog->on_search_artist_done_if_current(m_search_ticket, pfc::array_t<Artist_ptr>(), pfc::array_t<Artist_ptr>(), true);

}

void get_multi_artists_process_callback::on_abort(HWND p_wnd) {

	if (m_bload_releases) {
		check_out();
	}
}


search_artist_process_callback::search_artist_process_callback(const char* search, bool dlgbutton, const int searchmode, const QueryDefMap qdm_search_query, const int db_dc_flags,
    std::string verified_lead, bool verified_single)
	: m_search(search), m_dlgbutton(dlgbutton), m_va(searchmode), m_qdm_search_query(qdm_search_query),
      m_verified_lead(std::move(verified_lead)), m_verified_single(verified_single), m_db_dc_flags(db_dc_flags) {
	//..
}

search_artist_process_callback::~search_artist_process_callback() {
	//..
}

void search_artist_process_callback::start(HWND parent) {
    m_owner_window = parent;
    // The owner dialog is accessed only on the GUI thread, never by safe_run.
    if (g_discogs && g_discogs->find_release_dialog &&
        g_discogs->find_release_dialog->m_hWnd == parent)
        m_search_ticket = g_discogs->find_release_dialog->current_search_request();

	pfc::string8 pop_title;
	if (m_va) {
		FieldValPair exp_pair;
		search_query::MapToText(m_qdm_search_query, exp_pair);
		pop_title << "Advanced search... " << exp_pair.first.c_str();
	}
	else {
		pop_title << "Searching artist...  " << m_search;
	}

	threaded_process::g_run_modeless(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort,
		parent,
		PFC_string_formatter() << pop_title
	);
}

void search_artist_process_callback::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    // This is the actual worker entry, not just a button or task scheduling.
    discogger_live_search_qa::worker_started.fetch_add(1);
#endif
	pfc::string8 msg;

	msg << "fetching artist list...";
    const auto owner = discogs_interface->fetcher->search_store();
    std::unique_ptr<discogger_search::response_store::session> batch;
    if (CONF.cache_max_objects > 0)
        batch = std::make_unique<discogger_search::response_store::session>(*owner, m_search.c_str(), p_abort);

 	if (m_va & SearchMode::AT) {

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
        discogger_live_search_qa::worker_advanced.fetch_add(1);
#endif
		m_res_searchquery = 
				discogs_interface->search_amt_artist(m_search, m_qdm_search_query, m_artist_exact_matches, m_artist_other_matches, p_status, p_abort, &m_optional_limit, m_verified_lead, m_verified_single);
	}
	else {

		if (m_va & SearchMode::VA) {
			// todo
			return;
		}
		else {
			discogs_interface->search_artist(m_search, m_artist_exact_matches, m_artist_other_matches, p_status, p_abort);
		}

	}

    p_abort.check();
    if (batch) {
        m_optional_limit.memory_reads = batch->memory_reads;
        m_optional_limit.disk_reads = batch->disk_reads;
        m_optional_limit.network_reads = batch->network_reads;
    }
    if (batch && !m_optional_limit.discovery_failed && !m_optional_limit.http_status &&
        !m_optional_limit.reached() && (m_artist_exact_matches.get_count() || m_artist_other_matches.get_count()))
        batch->commit();
	p_status.set_item(msg);
}

void search_artist_process_callback::on_success(HWND p_wnd) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    // Completed callback means the worker finished, even if the window closed.
    discogger_live_search_qa::worker_success.fetch_add(1);
#endif
    PFC_ASSERT(core_api::is_main_thread());
    // The modeless search can finish after the dialog was closed or replaced.
    // Never update a new window with an obsolete search's cached results.
    if (!m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
        return;
    CFindReleaseDialog* find_dlg = g_discogs->find_release_dialog;

	try {

		std::pair<size_t, size_t> res_cap;

		if (m_va & SearchMode::AT) {

			// AT

			res_cap = m_res_searchquery.first;

			FieldValPair exp_pair;
			search_query::MapToText(m_qdm_search_query, exp_pair, false);

			find_dlg->UpdateSearchQueryHasRun(exp_pair.first.c_str());
			find_dlg->UpdateSearchArtistHasRun("");

			if (m_dlgbutton) {

				// save query to search history

				std::string const  s = exp_pair.first;
				pfc::string8 scrc;
				std::ostringstream os;
				os << std::hex << std::setw(8) << std::setfill('0') << discogger_crc::crc32(s.begin(), s.end());
				scrc = os.str().c_str();

				find_dlg->add_history(oplog_type::query, kHistorySearchQuery, "", "",
					scrc, exp_pair.first.c_str());
			}

		}
		else {

			// DEFAULT

			g_discogs->find_release_dialog->m_query_mode = 0;

			// set result stat
			res_cap = m_res_searchquery.second;

			find_dlg->UpdateSearchQueryHasRun("");
			find_dlg->UpdateSearchArtistHasRun(m_search);

			if (m_dlgbutton) {

				find_dlg->UpdateSearchModeDisplayMode(nullptr);

				// save artist to search history

				if (m_artist_exact_matches.size()) {
					//artist history
					find_dlg->add_history(oplog_type::artist, kHistorySearchArtist, "", "",
						m_artist_exact_matches[0]->id, m_artist_exact_matches[0]->name);
				}
			}
		}

        // History and search-mode updates can dispatch synchronous Win32
        // messages. Recheck the original owner before scheduling presentation.
        if (!::IsWindow(m_owner_window) || !g_discogs ||
            !g_discogs->find_release_dialog ||
            g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
            return;
		service_ptr_t<on_search_artist_done_process_callback> task =
			new service_impl_t<on_search_artist_done_process_callback>(m_artist_exact_matches, m_artist_other_matches, false,
				res_cap, m_search_ticket, m_optional_limit);

        task->start(m_owner_window);
	}
	catch (locked_task_exception e)
	{
		log_msg(e.what());
	}

}

void search_artist_process_callback::on_abort(HWND p_wnd) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::worker_abort.fetch_add(1);
#endif
	//..
}

void search_artist_process_callback::on_error(HWND p_wnd) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    discogger_live_search_qa::worker_error.fetch_add(1);
#endif
	//..
}

void expand_master_release_process_callback::start(HWND parent) {
    PFC_ASSERT(core_api::is_main_thread());
    if (m_version_request || !m_master_release || m_master_release->loaded_releases ||
        !parent || !::IsWindow(parent) || !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != parent) return;
    CFindReleaseDialog* dialog = g_discogs->find_release_dialog;
    if (!::IsWindow(dialog->m_edit_filter)) return;
    m_owner_window = parent;
    m_search_ticket = dialog->current_search_request();
    m_filter_ticket = dialog->current_filter_request();
    m_filter_text = trim(uGetWindowText(dialog->m_edit_filter));
    m_release_edit_window = dialog->m_edit_release;
    m_release_edit_ticket = dialog->current_release_edit_request();
    if (::IsWindow(m_release_edit_window)) m_release_edit_text = uGetWindowText(m_release_edit_window);
    m_version_request = dialog->m_version_requests.acquire({m_master_release.get(),
        m_search_ticket, m_filter_ticket, static_cast<size_t>(m_query_mode), m_pos,
        dialog->m_dctree.current_cache_generation(), m_offlineArtist_id.get_ptr(), m_filter_text.get_ptr()});
    if (!m_version_request) return;
    try {
        // Copy children only after owning this exact request. No duplicate
        // worker mutates or retains the visible preview array.
        m_staged_master = std::make_shared<MasterRelease>(m_master_release->id.get_ptr());
        for (const Release_ptr& child : m_master_release->sub_releases) {
            m_staged_master->sub_releases.append_single(
                child ? std::make_shared<Release>(*child) : Release_ptr());
        }
        m_staged_master->loaded_releases = m_master_release->loaded_releases;
        threaded_process::g_run_modeless(this,
            threaded_process::flag_show_item | threaded_process::flag_show_delayed,
            parent, "Expanding master release...");
    } catch (...) {
        m_version_request.reset();
        throw;
    }
}

void expand_master_release_process_callback::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {
    // Worker-only: load versions without touching Win32 tree controls.
    p_abort.check();
    p_status.set_item("expanding master release...");
    if (!m_staged_master) return;
    // Partial AT results do not mean versions are complete.
    if (!m_staged_master->loaded_releases) {
        m_staged_master->load_releases(p_status, p_abort, false, m_offlineArtist_id, get_dbfetcher(), m_query_mode, true);
    }
    p_abort.check();
}

void expand_master_release_process_callback::on_success(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    const auto request = std::move(m_version_request);
    if (!m_master_release || !m_staged_master || !m_staged_master->loaded_releases ||
        !m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->m_version_requests.owns(request) ||
        g_discogs->find_release_dialog->m_dctree.current_cache_generation() != request->tree_generation ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket) ||
        !g_discogs->find_release_dialog->is_current_filter_request(m_filter_ticket) ||
        g_discogs->find_release_dialog->GetSearchMode() != static_cast<size_t>(m_query_mode) ||
        !::IsWindow(g_discogs->find_release_dialog->m_edit_filter) ||
        !trim(uGetWindowText(g_discogs->find_release_dialog->m_edit_filter)).equals(m_filter_text))
        return;
    // The active tree checks the master ID against its current artist before
    // expanding; a stale background load must not touch the old dialog.
    fake_threaded_process_status status;
    abort_callback_dummy abort;
    const HWND edit = g_discogs->find_release_dialog->m_edit_release;
    const bool allow_autofill = edit == m_release_edit_window && ::IsWindow(edit) &&
        g_discogs->find_release_dialog->current_release_edit_request() == m_release_edit_ticket &&
        pfc::string8(uGetWindowText(edit)).equals(m_release_edit_text);
    g_discogs->find_release_dialog->on_expand_master_release_done(
        m_master_release, m_pos, status, abort, m_staged_master, allow_autofill);
}

void expand_master_release_process_callback::on_abort(HWND p_wnd) {
	m_version_request.reset();
}

void expand_master_release_process_callback::on_error(HWND p_wnd) {
	m_version_request.reset();
}


void tree_apply_filter_process_callback::start(HWND parent) {
    // A worker must not operate on a Win32 TreeView or an obsolete dialog.
    m_owner_window = parent;
    if (g_discogs && g_discogs->find_release_dialog &&
        g_discogs->find_release_dialog->m_hWnd == parent) {
        m_search_ticket = g_discogs->find_release_dialog->current_search_request();
        m_filter_ticket = g_discogs->find_release_dialog->current_filter_request();
    }
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed,
		parent,
		m_strFilter.get_length() ? "preparing tree view releases..." : "filtering tree view releases..."
	);
}

void tree_apply_filter_process_callback::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    // The tree cache, EnableDispInfo and TreeView are UI-owned. Do not
    // call CFindReleaseDialog::apply_filter from a threaded_process worker.
    p_abort.check();
	p_status.set_item(!m_strFilter.get_length() ? "show all" : PFC_string_formatter() << "filter: " << m_strFilter);
}

void tree_apply_filter_process_callback::on_success(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    if (!m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket) ||
        !g_discogs->find_release_dialog->is_current_filter_request(m_filter_ticket))
        return;

    CFindReleaseDialog* find_dlg = g_discogs->find_release_dialog;
    // A delayed filter completion must not replace a newer edit or search.
    if (find_dlg->GetSearchMode() != static_cast<size_t>(m_query_mode) ||
        !trim(uGetWindowText(find_dlg->m_edit_filter)).equals(m_strFilter))
        return;

    fake_threaded_process_status status;
    abort_callback_dummy abort;
    try {
        find_dlg->apply_filter(m_strFilter, m_force_redraw, m_force_rebuild, status, abort);
    }
    catch (const foo_discogs_exception& e) {
        log_msg(e.what());
    }
    // apply_filter may have changed the active dialog; validate it again.
    on_abort(p_wnd);
}

void tree_apply_filter_process_callback::on_abort(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    if (!m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket) ||
        !g_discogs->find_release_dialog->is_current_filter_request(m_filter_ticket))
        return;
    CFindReleaseDialog* find_dlg = g_discogs->find_release_dialog;
    ::ShowWindow(find_dlg->m_release_tree, SW_SHOW);
    ::InvalidateRect(find_dlg->m_release_tree, NULL, TRUE);
}

void tree_apply_filter_process_callback::on_error(HWND p_wnd) {
	on_abort(p_wnd);
}



void on_search_artist_done_process_callback::start(HWND parent) {
    m_owner_window = parent;
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed,
		parent,
		"Search finished, preparing results..."
	);
}

void on_search_artist_done_process_callback::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    // No HWND/list/tree access is permitted on the threaded_process worker.
    p_abort.check();
    p_status.set_item(PFC_string_formatter() << m_p_artist_exact_matches.get_count()
        << " exact, " << m_p_artist_other_matches.get_count() << " other matches");
}

void on_search_artist_done_process_callback::on_success(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    if (!m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
        return;
    CFindReleaseDialog* find_dlg = g_discogs->find_release_dialog;
    find_dlg->on_search_artist_done_if_current(m_search_ticket, 
        m_p_artist_exact_matches, m_p_artist_other_matches, m_append, m_out_va_cap, m_optional_limit);
    // A synchronous display update can close or replace the modeless window.
    if (!::IsWindow(m_owner_window) || !g_discogs ||
        !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
        return;
    find_dlg->ilo_get_uilist()->Invalidate(true);
    init_scroolbars(find_dlg->ilo_get_uilist()->m_hWnd);
}

void on_search_artist_done_process_callback::on_abort(HWND p_wnd) {
	//..
}

void on_search_artist_done_process_callback::on_error(HWND p_wnd) {
	//..
}

void on_get_artist_done_process_callback::start(HWND parent) {
    m_owner_window = parent;
    // The owner dialog is accessed only on the GUI thread, never by safe_run.
    if (g_discogs && g_discogs->find_release_dialog &&
        g_discogs->find_release_dialog->m_hWnd == parent)
        m_search_ticket = g_discogs->find_release_dialog->current_search_request();
	threaded_process::g_run_modeless(
		this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort |
		threaded_process::flag_show_delayed,
		parent,
		"Artist ready, preparing results..."
	);
}

void on_get_artist_done_process_callback::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    // Only prepare non-UI progress on the worker; all tree updates are UI-thread.
    p_abort.check();
    p_status.set_item(m_artist.get() ? m_artist->name.get_ptr() : "");
}

void on_get_artist_done_process_callback::on_success(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    if (!m_artist || !m_owner_window || !::IsWindow(m_owner_window) ||
        !g_discogs || !g_discogs->find_release_dialog ||
        g_discogs->find_release_dialog->m_hWnd != m_owner_window ||
        !g_discogs->find_release_dialog->is_current_search_request(m_search_ticket))
        return;
    g_discogs->find_release_dialog->on_get_artist_done(m_updsrc, m_artist);
}

void on_get_artist_done_process_callback::on_abort(HWND p_wnd) {
	//..
}

void on_get_artist_done_process_callback::on_error(HWND p_wnd) {
	//..
}

process_release_callback::process_release_callback(CFindReleaseDialog *dialog, const pfc::string8 &release_id,
	const pfc::string8& offline_artist_id, pfc::string8 inno, const metadb_handle_list &items) :
		m_dialog(dialog), m_release_id(release_id),
		m_offline_artist_id(offline_artist_id), m_inno(inno), m_items(items)
{
    if (g_discogs && m_dialog && g_discogs->find_release_dialog == m_dialog)
        m_release_workflow_owner = m_dialog->workflow_owner_ticket();
	m_finfo_manager = std::make_shared<file_info_manager>(items);
	m_finfo_manager->read_infos();
}

void process_release_callback::start(HWND parent) {
    m_owner_window = parent;
    // Only capture the UI request ticket on the UI thread. The worker must
    // never touch CFindReleaseDialog or its HWND.
    if (!m_release_workflow_owner.expired() && g_discogs && g_discogs->find_release_dialog == m_dialog &&
        m_dialog && m_dialog->m_hWnd == parent)
        m_search_ticket = m_dialog->current_search_request();
	threaded_process::g_run_modeless(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_delayed |
		threaded_process::flag_show_abort,
		parent,
		"Processing release...");
}

bool process_release_callback::owner_is_current() const {
    PFC_ASSERT(core_api::is_main_thread());
    return !m_release_workflow_owner.expired() && m_owner_window && ::IsWindow(m_owner_window) &&
        g_discogs && g_discogs->find_release_dialog == m_dialog &&
        m_dialog && m_dialog->m_hWnd == m_owner_window &&
        m_dialog->is_current_search_request(m_search_ticket);
}

void process_release_callback::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {

	pfc::string8 base_status = "fetching release information...";
	p_status.set_item(base_status);

	Release_ptr p_release;

	try {

		unsigned long lkey = encode_mr(0, m_release_id);
		p_release = discogs_interface->get_release(lkey, m_offline_artist_id, p_status, p_abort);
        // A release metadata request should not wait for image bytes.
        // Art pane and optional Preview request their own selected-edition cover.

	}
	catch (foo_discogs_exception e) {
		throw e;
	}
	catch (...) {
		throw;
	}

	// Win32 dialog visibility is UI-thread-owned. Do not hide or dereference
    // the originating dialog from this network/metadata worker.

#ifdef SIM_VA_MA_BETA
	bool bva_as_ma = CONF.find_release_dlg_flags & CFindReleaseDialog::FLG_VA_AS_MA;

	if (bva_as_ma) {

		titleformat_hook_impl_multiformat hook(&p_release);
		hook.set_release(&p_release);

		pfc::string8 rel_artist_ids_tag;
		auto track = m_items.get_item(0);

		service_ptr_t<titleformat_object> tf_script;
		static_api_ptr_t<titleformat_compiler>()->compile_force(tf_script, "[%RELEASE_ARTISTS_ID%]");
		track->format_title(nullptr, rel_artist_ids_tag, tf_script, nullptr);

		std::unordered_set<std::string> unique_ids;

		if (!rel_artist_ids_tag.get_length()) {

			TagWriter tag_writer(m_finfo_manager, p_release);
			tag_mapping_list_type ml;
			tag_mapping_entry entry = { TAG_GUID_ARTIST_ID, "RELEASE ARTISTS ID", true, false, false, false, false, "%<ARTISTS_ID>%" }; ///*"%RELEASE_ARTISTS_ID%"*/ };
			ml.add_item(entry);
			generate_track_mapping(tag_writer, p_release.get());
			tag_writer.generate_tags(&ml, p_status, p_abort);
			tag_result_ptr tag_result = tag_writer.tag_results[0];

			string_encoded_array flat_result;
			flat_result.expand_depth(2); flat_result.encode();
			for (string_encoded_array trk_res : tag_result->value) {
				trk_res.limit_depth(1);

				if (flat_result.get_citem(0).print() == "") {
					flat_result.set_item(0, trk_res);
				}
				else {
					flat_result.shallow_append(trk_res);
				}
			}
			flat_result.flatten();

			for (size_t i = 0; i < flat_result.get_citems().size(); i++) {
				std::string buffer = flat_result.get_citem(i).print().c_str();
				if (buffer.size()) {
					unique_ids.insert(flat_result.get_citem(i).print().c_str());
				}
			}
		}
		else {
			std::vector<pfc::string8> vfake_artists;
			split(rel_artist_ids_tag, ";", 0, vfake_artists);
			for (pfc::string8 w : vfake_artists) {
				w.trim(' ');
				if (w.get_length()) {
					unique_ids.insert(w.c_str());
				}
			}
		}

		if (unique_ids.size()) {
			std::vector<std::string> vtrue_artists;
			for (ReleaseArtist_ptr w : p_release->artists) {
				vtrue_artists.emplace_back(w->id);
			}
			for (std::string stdfw : unique_ids) {
				pfc::string8 fw(stdfw.c_str());
				fw = fw.trim(' ');
				if (!fw.get_length()) {
					continue;
				}
				auto find_it = std::find(vtrue_artists.begin(), vtrue_artists.end(), fw.c_str());
				if (find_it == vtrue_artists.end()) {

					Artist_ptr tmpArtist_ptr = std::make_shared<Artist>(fw);

					bool done = false;
					Artist_ptr tmp_artist_ptr;
					for (ReleaseDisc_ptr wdisc : p_release->discs) {
						if (done) break;
						for (ReleaseTrack_ptr wtrack : wdisc->tracks) {
							if (done) break;
							for (ReleaseArtist_ptr wartist : wtrack->artists) {
								if (done) break;
								if (wartist->id.equals(fw) && !wartist->roles.get_count()) {

									done = true;

									ReleaseArtist_ptr tmpArtistRelease_ptr = std::make_shared<ReleaseArtist>(fw.c_str(), tmp_artist_ptr, true);
									Artist_ptr full_artist = discogs_interface->get_artist(fw, false, p_status, p_abort, false, true);
									tmpArtistRelease_ptr->load(p_status, p_abort, false);
									//fullartist
									tmpArtistRelease_ptr->id = full_artist->id;
									tmpArtistRelease_ptr->name = full_artist->name;
									tmpArtistRelease_ptr->roles.append_single(string_encoded_array("beta credit artwork"));
									p_release->artists.append_single(tmpArtistRelease_ptr);
								}
							}
						}
					}
				}
			}
		}
	}
#endif //SIM_VA_MA_BETA

	m_tag_writer = std::make_shared<TagWriter>(m_finfo_manager, p_release);
	if (p_release) {
		m_tag_writer->match_tracks();
	}
}

void process_release_callback::generate_track_mapping(TagWriter& tagwriter, const Release *p_release) {

		tagwriter.m_track_mappings.force_reset();

		for (size_t i = 0; i < p_release->discs.size(); i++) {

			track_mapping tm_track;
			tm_track.discogs_disc = i;

			for (size_t j = 0; j < p_release->discs[i]->tracks.get_count(); j++) {
				tm_track.discogs_track = j;
				tm_track.file_index = j;
				tm_track.enabled = true;
				tagwriter.m_track_mappings.append_single(tm_track);
			}
		}
}

void process_release_callback::on_success(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    // The ticket binds this response to the original live Win32 owner.
    if (!owner_is_current() || !m_tag_writer) return;
    auto tw_release = m_tag_writer->GetRelease();
    if (!tw_release) return;

    // An already-open preview belongs to another selection. Do not hide
    // the search or record a history entry for a release we did not open.
    if (g_discogs->track_matching_dialog) return;
    const bool opened = discogger_ui::transition_workspace_page(
        [this] { return owner_is_current(); },
        [this] { m_dialog->hide(); },
        [this]() -> bool {
            // ShowWindow(SW_HIDE) may synchronously invalidate the origin.
            // The existing creation mutex is retained; the transition helper
            // does not hold a lock while restoring or hiding the source page.
            std::lock_guard<std::mutex> ul(g_discogs->create_match_tracking_mutex);
            if (!owner_is_current() || g_discogs->track_matching_dialog) return false;
            fb2k::newDialog<CTrackMatchingDialog>(core_api::get_main_window(), m_tag_writer, false,
                discogger_release_workflow_origin{m_dialog, m_owner_window, m_release_workflow_owner, m_search_ticket});
            auto* next = g_discogs ? g_discogs->track_matching_dialog : nullptr;
            return owner_is_current() && next && ::IsWindow(next->m_hWnd) &&
                next->IsForWriter(m_tag_writer) &&
                next->IsForReleaseOrigin(m_dialog, m_owner_window, m_release_workflow_owner, m_search_ticket);
        },
        [this] {
            // Never reopen the search behind another, possibly reentrant,
            // matching page. Preserve its exact selection and query state.
            if (owner_is_current() && !g_discogs->track_matching_dialog &&
                !::IsWindowVisible(m_owner_window)) m_dialog->show();
        });
    if (opened && owner_is_current()) {
        // add_history persists SQLite state. Never run for a stale/failed page.
        rppair row = std::pair(std::pair(tw_release->id, tw_release->title),
                              std::pair("", ""));
        m_dialog->add_history(oplog_type::release, kHistoryProccessRelease, row);
    }
}

void process_release_callback::on_abort(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    if (owner_is_current() && !g_discogs->track_matching_dialog &&
        !discogger_ui::workspace_transition_active()) m_dialog->show();
}

void process_release_callback::on_error(HWND p_wnd) {
    PFC_ASSERT(core_api::is_main_thread());
    if (owner_is_current() && !g_discogs->track_matching_dialog &&
        !discogger_ui::workspace_transition_active()) m_dialog->show();
}

process_artwork_preview_callback::process_artwork_preview_callback(CTrackMatchingDialog* dialog, const Release_ptr& release, const size_t img_ndx, const bool bartist, bool onlycache, bool get_mibs, std::uint64_t request_version, discogger_ui::preview_cancel_token cancel, bool metadata_only) :
	m_dialog(dialog), m_owner_window(dialog ? dialog->m_hWnd : nullptr),
    m_completion(dialog ? dialog->preview_owner_ticket() : discogger_ui::preview_owner_ticket{}),
    m_release(release), m_img_ndx(img_ndx), m_bartist(bartist), m_onlycache(onlycache), m_get_mibs(get_mibs), m_cancel(std::move(cancel)), m_metadata_only(metadata_only), m_request_version(request_version) {
	m_musicbrainz_mibs = {};
}

void process_artwork_preview_callback::start(HWND parent) {
    try {
	threaded_process::g_run_modeless(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_delayed |
		threaded_process::flag_show_abort,
		parent,
		"Processing track matching artwork preview..."
	);
    } catch(...) {finish_preview(false);throw;}
}

namespace {
void check_preview_cancel(const discogger_ui::preview_cancel_token& cancel,abort_callback& abort) {
    abort.check();
    if(discogger_ui::preview_cancelled(cancel))throw exception_aborted();
}
}
void process_artwork_preview_callback::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    check_preview_cancel(m_cancel,p_abort);
	p_status.set_item("Fetching artwork preview information...");
	
	if (m_release) {
		if (m_get_mibs) {
			do {
				try {
					p_status.set_item("Fetching MusicBrainz ids...");
					pfc::string8 html;
					pfc::string8 mib_request_url;
					//RELEASE MIB
					mib_request_url = "https://www.musicbrainz.org/ws/2/url?inc=release-rels&fmt=json&resource=https://www.discogs.com/release/";
					mib_request_url << m_release->id;
					check_preview_cancel(m_cancel,p_abort);
					discogs_interface->fetcher->fetch_html_simple_log(mib_request_url, "", html, p_abort);
					check_preview_cancel(m_cancel,p_abort);
					
					try {
						JSONParser jp(html);
						if (json_is_object(jp.root)) {
							json_t* s = json_object_get(jp.root, "relations");
							json_t* ar_s = json_array_get(s, 0);
							json_t* t = json_object_get(ar_s, "release");
							m_musicbrainz_mibs.release = JSONAttributeString(t, "id");
						}
					}
					catch (...) {
						log_msg("Error parsing release MBid");
					}

					if (m_release->master_id.get_length()) {
						//release group mib
						mib_request_url = "https://www.musicbrainz.org/ws/2/url?inc=release-group-rels&fmt=json&resource=https://www.discogs.com/master/";
						mib_request_url << m_release->master_id;
						check_preview_cancel(m_cancel,p_abort);
						discogs_interface->fetcher->fetch_html_simple_log(mib_request_url, "", html, p_abort);
						check_preview_cancel(m_cancel,p_abort);

						try {
							JSONParser jp(html);
							if (json_is_object(jp.root)) {
								json_t* s = json_object_get(jp.root, "relations");
								json_t* ar_s = json_array_get(s, 0);
								json_t* t = json_object_get(ar_s, "release_group");
								m_musicbrainz_mibs.release_group = JSONAttributeString(t, "id");
							}
						}
						catch (...) {
							log_msg("Error parsing release_group MBid");
						}
					}
					if (m_release->artists.get_count() && m_release->artists[0] &&
                        m_release->artists[0]->full_artist && m_release->artists[0]->full_artist->id.get_length()) {
						//artist mib
						mib_request_url = "https://www.musicbrainz.org/ws/2/url?inc=artist-rels&fmt=json&resource=https://www.discogs.com/artist/";
						mib_request_url << m_release->artists[0]->full_artist->id;
						check_preview_cancel(m_cancel,p_abort);
						discogs_interface->fetcher->fetch_html_simple_log(mib_request_url, "", html, p_abort);
						check_preview_cancel(m_cancel,p_abort);

						try {
							JSONParser jp(html);
							if (json_is_object(jp.root)) {
								json_t* s = json_object_get(jp.root, "relations");
								json_t* ar_s = json_array_get(s, 0);
								json_t* t = json_object_get(ar_s, "artist");
								m_musicbrainz_mibs.artist = JSONAttributeString(t, "id");
							}
						}
						catch (...) {
							log_msg("Error parsing artist MBid");
						}
					}

					if (m_musicbrainz_mibs.release.get_length()) {
						//check cover artwork
						mib_request_url = "https://musicbrainz.org/release/";
						mib_request_url << m_musicbrainz_mibs.release << "/cover-art";
						check_preview_cancel(m_cancel,p_abort);
						discogs_interface->fetcher->fetch_html_simple_log(mib_request_url, "", html, p_abort);
						check_preview_cancel(m_cancel,p_abort);
						m_musicbrainz_mibs.coverart = html.get_length() && html.find_first("Cover Art (0)", 0) == pfc_infinite;
					}
				}
				catch (network_exception) {
					break;
				}
				catch (const exception_aborted&) {
                    throw;
				}
				catch (...) {
					log_msg("Unhandled error parsing MBid");
					throw;
				}

			} while (false);
		}

        check_preview_cancel(m_cancel,p_abort);
        if(m_metadata_only)return;
		pfc::string8 id;
		pfc::string8 url;
		bool has_thumb;

		try {
			has_thumb = discogs_interface->get_thumbnail_from_cache(m_release, m_bartist, m_img_ndx, m_small_art,
				p_status, p_abort);
		}
        catch(const exception_aborted&){throw;}
		catch (foo_discogs_exception& e) {
			has_thumb = false;
			add_error("Reading artwork preview small album art cache", e, false);
		}
		catch (...) {
			has_thumb = false;
			foo_discogs_exception e;
			e << "Unknown exception";
			add_error("Failed operation reading artwork preview small album art cache", e, false);
		}

        check_preview_cancel(m_cancel,p_abort);
		if (!has_thumb) {

			if (!m_onlycache) {
				p_status.set_item("Fetching artwork preview small album art...");
				try {
					pfc::array_t<Image_ptr> images;

					if (m_bartist) {
						Artist_ptr artist;
						size_t artist_img_ndx;
						if (discogs_interface->img_artists_ndx_to_artist(m_release, m_img_ndx, artist, artist_img_ndx) && artist) {
							images = artist->images;
							if (artist_img_ndx < images.get_count() && images[artist_img_ndx] &&
                                images[artist_img_ndx]->url150.get_length()) {
								check_preview_cancel(m_cancel,p_abort);
								discogs_interface->fetcher->fetch_url(images[artist_img_ndx]->url150, "", m_small_art, p_abort, false);
								check_preview_cancel(m_cancel,p_abort);
							}
						}
					}
					else {
						images = m_release->images;
						if (m_img_ndx < images.get_count() && images[m_img_ndx] &&
                            images[m_img_ndx]->url150.get_length()) {
							check_preview_cancel(m_cancel,p_abort);
							discogs_interface->fetcher->fetch_url(images[m_img_ndx]->url150, "", m_small_art, p_abort, false);
							check_preview_cancel(m_cancel,p_abort);
						}
					}
				}
                catch(const exception_aborted&){throw;}
				catch (foo_discogs_exception& e) {
					add_error("Fetching artwork preview small album art", e, false);
				}
				catch (...) {
					foo_discogs_exception e;
					e << "Unknown exception.";
					add_error("Failed operation Fetching artwork preview small album art", e, false);
				}
			}
		}
	}
}

namespace {
// Called only on the UI thread. The lifetime witness is checked BEFORE any
// access through the raw dialog pointer; HWND/address reuse is not ownership.
bool current_track_preview_owner(CTrackMatchingDialog* dialog, HWND window,
    const discogger_ui::preview_completion_ticket& completion) {
    PFC_ASSERT(core_api::is_main_thread());
    return completion.owner_alive() && window && ::IsWindow(window) && g_discogs &&
        g_discogs->track_matching_dialog == dialog && dialog && dialog->m_hWnd == window;
}
}

bool process_artwork_preview_callback::owner_is_current() const {
    return current_track_preview_owner(m_dialog, m_owner_window, m_completion);
}

void process_artwork_preview_callback::finish_preview(bool present) {
    if (!m_completion.take() || !owner_is_current()) return;
    try {
        using namespace discogger_ui;
        const preview_slot slot{m_metadata_only?preview_job_kind::links:preview_job_kind::remote,m_img_ndx,m_bartist};
        const bool current=m_dialog->settle_artwork_request(slot,m_cancel,present&&
            (m_metadata_only?!m_musicbrainz_mibs.empty():m_small_art.get_count()!=0));
        if(present&&current){
            if(m_metadata_only)m_dialog->process_musicbrainz_links_done(m_release,m_musicbrainz_mibs);
            else m_dialog->process_artwork_preview_done(m_release,m_img_ndx,m_bartist,m_request_version,m_small_art,m_musicbrainz_mibs);
        }
    } catch (...) {
        if (owner_is_current()) m_dialog->pending_previews_done(1);
        throw;
    }
    if (owner_is_current()) m_dialog->pending_previews_done(1);
}

void process_artwork_preview_callback::on_success(HWND) { finish_preview(true); }
void process_artwork_preview_callback::on_abort(HWND) { finish_preview(false); }
void process_artwork_preview_callback::on_error(HWND) { finish_preview(false); }


process_file_artwork_preview_callback::process_file_artwork_preview_callback(CTrackMatchingDialog* dialog, const Release_ptr& release, metadb_handle_list items, const size_t img_ndx, const bool bartist, std::uint64_t request_version, discogger_ui::preview_cancel_token cancel) :
	m_dialog(dialog), m_owner_window(dialog ? dialog->m_hWnd : nullptr),
    m_completion(dialog ? dialog->preview_owner_ticket() : discogger_ui::preview_owner_ticket{}),
    m_release(release), m_items(items), m_directory_format(CONF.album_art_directory_string.get_script()),
    m_img_ndx(img_ndx), m_bartist(bartist), m_request_version(request_version), m_cancel(std::move(cancel)) {
}

void process_file_artwork_preview_callback::start(HWND parent) {
    try {
	threaded_process::g_run_modeless(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort,
		parent,
		"Processing local files track matching artwork preview..."
	);
    } catch(...) {finish_preview(false);throw;}
}

void process_file_artwork_preview_callback::safe_run(threaded_process_status& p_status, abort_callback& p_abort) {
    check_preview_cancel(m_cancel,p_abort);
	p_status.set_item("Fetching local files artwork preview information...");

	if (discogger_ui::can_fetch_file_artwork_preview(static_cast<bool>(m_release), m_items.get_count())) {
		p_status.set_item("Fetching local files artwork preview small album art...");
		try {
			bool bexists = true;
			pfc::string8 directory;
			file_info_impl info;
			titleformat_hook_impl_multiformat hook(p_status, &m_release);
            if (!m_directory_format.is_valid()) return;
			m_directory_format->run_hook(m_items[0]->get_location(), &info, &hook, directory, nullptr);
			// hardcode "nullptr" as don't write anything.  ???
			if (STR_EQUAL(directory, "nullptr")) {
				bexists = false;
			}

			pfc::string8 file_name = m_img_ndx < album_art_ids::num_types() ? album_art_ids::query_name(m_img_ndx) : "";
			pfc::chain_list_v2_t<pfc::string8> splitfile;
			pfc::splitStringByChar(splitfile, file_name.get_ptr(), ' ');
			if (splitfile.get_count()) file_name = *splitfile.first();
			file_name << ".jpg";

			pfc::string8 full_path(directory);
			full_path << "\\" << file_name;

#pragma warning(suppress:4996)
			std::filesystem::path p= std::filesystem::u8path(full_path.get_ptr());
			int filesize = -1;
			if (std::filesystem::exists(p)) {
				filesize = std::filesystem::file_size(p);
			}
			else {
				return;
			}

			pfc::stringcvt::string_os_from_utf8 cvt_bitmap(full_path);
			Gdiplus::Bitmap local_bitmap(cvt_bitmap.get_ptr(), false);
            check_preview_cancel(m_cancel,p_abort);
			m_small_art = GenerateTmpBitmapsFromRealSize(m_release->id, m_img_ndx, full_path, m_temp_file_names);
            check_preview_cancel(m_cancel,p_abort);
			return;
		}
        catch(const exception_aborted&){throw;}
		catch (foo_discogs_exception& e) {
			add_error("Fetching local files artwork preview small album art", e, false);
		}
		catch (...) {
			foo_discogs_exception e;
			e << "Unknown exception.";
			add_error("Operation failed Fetching local files artwork preview small album art", e, false);
		}
	}
}

bool process_file_artwork_preview_callback::owner_is_current() const {
    return current_track_preview_owner(m_dialog, m_owner_window, m_completion);
}

void process_file_artwork_preview_callback::release_images() noexcept {
    // Transferred icons have been cleared. Stale/failed callbacks still
    // own every untransferred handle, independent of the dialog lifetime.
    release_preview_images(m_small_art);
}

process_file_artwork_preview_callback::~process_file_artwork_preview_callback() { release_images(); }

void process_file_artwork_preview_callback::finish_preview(bool present) {
    if (!m_completion.take() || !owner_is_current()) {
        release_images();
        return;
    }
    try {
        const bool current=m_dialog->settle_artwork_request(
            {discogger_ui::preview_job_kind::local,m_img_ndx,m_bartist},m_cancel,present);
        if (present&&current)
            m_dialog->process_file_artwork_preview_done(m_release, m_items, m_img_ndx, m_bartist, m_request_version, m_small_art, m_temp_file_names);
    } catch (...) {
        release_images();
        if (owner_is_current()) m_dialog->pending_previews_done(1);
        throw;
    }
    release_images();
    if (owner_is_current()) m_dialog->pending_previews_done(1);
}

void process_file_artwork_preview_callback::on_success(HWND) { finish_preview(true); }
void process_file_artwork_preview_callback::on_abort(HWND) { finish_preview(false); }
void process_file_artwork_preview_callback::on_error(HWND) { finish_preview(false); }


void test_oauth_process_callback::start(HWND parent) {
	threaded_process::g_run_modal(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort,
		parent,
		"Testing Discogs OAuth support..."
	);
}

void test_oauth_process_callback::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {
	if (test_token.get_length() && test_token_secret.get_length()) {
		p_status.set_item("Checking Discogs identity...");
		discogs_interface->fetcher->test_oauth(test_token, test_token_secret, p_abort);
	}
	else {
		add_error("Error: Enter a personal token in Discogger > Account.");
	}
}

void test_oauth_process_callback::report(const char* text) {
    if (current.expired() || !::IsWindow(page)) return;
    uSetDlgItemText(page, IDC_STATIC_CFG_OAUTH_MSG, text);
}

void test_oauth_process_callback::on_success(HWND) {
    report("Discogs identity verified.");
}

void test_oauth_process_callback::on_error(HWND) {
    report("Verification failed. Check the token and connection.");
}

void authorize_oauth_process_callback::start(HWND parent) {
	threaded_process::g_run_modal(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort,
		parent,
		"Requesting Discogs OAuth Authorization Code..."
	);
}

void authorize_oauth_process_callback::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {
	p_status.set_item("Authorizing OAuth...");
	pfc::string8 auth_url = discogs_interface->fetcher->get_oauth_authorize_url(p_abort);
	display_url(auth_url);
}


void generate_oauth_process_callback::start(HWND parent) {
	threaded_process::g_run_modal(this,
		threaded_process::flag_show_item |
		threaded_process::flag_show_abort,
		parent,
		"Generating Discogs OAuth tokens..."
	);
}

void generate_oauth_process_callback::safe_run(threaded_process_status &p_status, abort_callback &p_abort) {
	p_status.set_item("Generating OAuth tokens...");
	token = discogs_interface->fetcher->generate_oauth(code, p_abort);
	if (token == nullptr) {
		add_error("Error: Invalid PIN Code.");
	}
}

void generate_oauth_process_callback::on_success(HWND p_wnd) {

	CConfigurationDialog* dlg = g_discogs->configuration_dialog;
	if (token) {
		uSetWindowText(dlg->m_hwndTokenEdit, token->key().c_str());
		uSetWindowText(dlg->m_hwndSecretEdit, token->secret().c_str());
		delete token;
		token = nullptr;
	}

}
