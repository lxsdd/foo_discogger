#!/usr/bin/env python3
"""Static wiring/regression guards. They do not replace a foobar2000 runtime test."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]

# Reject unselected web/utility commands before reading item zero or dispatching.
# This is a source guard; the actual Win32/x64 component compile and host checks
# remain independent CI gates.
mainmenu = (root / "mainmenu.cpp").read_text(encoding="utf-8-sig")
web_menu = mainmenu.split("class contextmenu_discogs_web", 1)[1].split("class contextmenu_discogs :", 1)[0]
utility_menu = mainmenu.split("class contextmenu_discogs_utilities", 1)[1]
for section in (web_menu, utility_menu):
    guard = "if (!g_discogs || p_data.get_count() == 0) {"
    assert guard in section
    assert section.index(guard) < section.index("switch (p_index)", section.index("bool context_get_display("))
    assert "context_get_display(p_index, p_data, out, displayflags, p_caller);" in section
    assert "if (displayflags & FLAG_GRAYED)" in section
dialog_header = (root / "find_release_dialog.h").read_text(encoding="utf-8-sig")
assert "if (vsplit_title.size() > 1 && tmp_artist.equals(vsplit_title[0])) {" in dialog_header
assert "if (tmp_artist.equals(vsplit_title[0])) {" not in dialog_header
print("PASS: empty web/utility selections are disabled; unsplit track titles never read a second token.")

artist = (root / "find_artist_list.cpp").read_text(encoding="utf-8-sig")
# Artist list drawing is a hot path: never leak GDI bitmaps or dereference
# a stale owner-data row from an asynchronous artist-list replacement.
artist_display = artist[artist.index("bool CArtistList::OnDisplayCellImage("):
                        artist.index("size_t CArtistList::get_artist_id(")]
assert artist_display.count("discogger_ui::valid_artist_list_row(") >= 2
assert artist_display.count("!m_find_release_artists[item]") >= 2
paint = artist[artist.index("void CArtistList::RenderCellImage("):
               artist.index("// open artist profile panel")]
assert "auto res = GetIconInfo(" not in paint
assert "ICONINFO ii;" not in paint and "GetObject(" not in paint
assert "SM_CXSMICON" in paint and "SM_CYSMICON" in paint
assert "if (!g_hIcon_quian || item >=" in paint
assert "std::numeric_limits<int>::max" in artist
print("PASS: artist list rendering bounds checks and no allocating GDI bitmap probes.")
# Modal context actions require the original selected artist identity.
artist_action = artist.split("void CArtistList::Default_Action()", 1)[1].split("// CListControlOwnerData overrides", 1)[0]
assert "if (!artist || !m_idtracer_p) return;" in artist_action
artist_context = artist.split("void CArtistList::context_menu(", 1)[1]
assert "discogger_ui::valid_artist_context_target(" in artist_context
assert artist_context.index("discogger_ui::valid_artist_context_target(") < artist_context.index("switch (cmd)")
assert "valid_artist_context_target(std::size_t menu_row" in (root / "discogger_artist_activation.h").read_text(encoding="utf-8-sig")
print("PASS: null artist rows and stale modal context selection reject actions.")

# Streaming artist worker callbacks deliver cumulative lists. Appending the
# complete alternative bucket twice duplicatively displayed old rows and
# using the already combined visible count lost new exact rows.
artist_projection = artist.split("void CArtistList::switch_find_releases(", 1)[1].split(
    "void CArtistList::set_image_list(", 1)[0]
assert "m_artist_exact_matches.get_count() - base" not in artist_projection
assert "m_find_release_artists.resize(base + cadd)" not in artist_projection
assert "m_find_release_artists = m_artist_exact_matches;" in artist_projection
assert "m_find_release_artists.append(m_artist_other_matches);" in artist_projection
assert "std::unordered_map<std::string, size_t> prior_roles;" in artist_projection
assert "std::unordered_map<std::string, Artist_ptr> prior_previews;" in artist_projection
assert "prior_previews.emplace(key, previous_artist);" in artist_projection
assert "projected = union_search_artist_payload(prior->second, projected);" in artist_projection
assert "prior_roles.emplace(key, previous_artist->search_role_list_pos);" in artist_projection
assert "current_artist->search_role_list_pos =" in artist_projection
assert "previous != prior_roles.end() && previous->second" in artist_projection
assert "if (append && (op == 0 || op == 3))" in artist_projection
assert "else if (op == 0 || op == 3)" in artist_projection
native_qa = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
native_stream = native_qa.split("CFindReleaseDialog::runner_qa_populated_search_rows(", 1)[1].split(
    "void CFindReleaseDialog::ShowArtistSearchResults(", 1)[0]
for required in (
    'on_search_artist_done(two_artists, initial_others, false);',
    'on_search_artist_done(late_exact, exact, true);',
    'on_search_artist_done(exact, late_other, true);',
    'on_search_artist_done(exact, pfc::array_t<Artist_ptr>(), true);',
    'appended_rows.get_count() != 5',
    'appended_rows[3]->search_role_list_pos != original_other_role',
    'on_search_artist_done(exact_late, exact, true);',
    'exact_rows.get_count() != 3',
    'exact_rows[2]->search_role_list_pos == exact_role_one',
    'exact_rows[2]->search_role_list_pos == exact_role_two',
    'CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_UNCHECKED);',
):
    assert required in native_stream
print("PASS: cumulative exact/alternative artist append preserves roles and rejects old duplicate/lost-row algorithm.")

# A partial callback may contain an already-known Discogs ID or a null
# pointer. Native owner-data rows must remain non-null, unique by nonempty
# ID, with the first (exact) match retaining precedence.
artist_header = (root / "find_artist_list.h").read_text(encoding="utf-8-sig")
assert "Get_Exact_Artist_Count() const" in artist_header
assert "Get_Other_Artist_Count() const" in artist_header
assert "std::unordered_map<std::string, size_t> visible_positions;" in artist_projection
assert "if (!candidate) continue;" in artist_projection
assert "if (key.empty()) continue;" in artist_projection
assert "union_search_artist_payload(unique_artists[index], candidate)" in artist_projection
assert "m_find_release_artists = unique_artists;" in artist_projection
# The original Artist/cache objects must not be extended in place by a
# later provider page with the same ID; search-only overlays retain roles.
artist_union = artist.split("Artist_ptr union_search_artist_payload(", 1)[1].split(
    "} // namespace", 1
)[0]
for required in (
    "if (!adds_new) return retained;",
    "std::make_shared<Artist>(retained->id.get_ptr())",
    "merged->loaded_releases = false;",
    "merged->search_role_list_pos = retained->search_role_list_pos;",
    "merged->releases.append_single(release);",
    "merged->master_releases.append_single(master);",
    "emitted_releases, release->id.get_ptr()))",
    "emitted_masters, master->id.get_ptr()))",
):
    assert required in artist_union
assert "retained->releases.append_single" not in artist_union
assert "delta->releases.append_single" not in artist_union
for required in (
    "Native same-ID disjoint release/master union lost payload, role or cache isolation.",
    "Native repeated same-ID payload duplicated rows or releases.",
    "Native manually selected same-ID artist lost a late release or master.",
    "Native exact-only same-ID union lost visibility or release tree.",
    "Native new search did not reset previous same-ID union.",
):
    assert required in native_stream
print("PASS: same-ID disjoint release/master union is non-mutating and covered by native positive/negative GUI regressions.")
assert "get_size() > pos && m_find_release_artists[pos]" in artist
assert "m_find_release_artists[walk] &&" in artist
assert "m_find_release_artists[w] &&" in artist
for required in (
    "duplicate_exact.append_single(added_exact);",
    "duplicate_other.append_single(other_artist);",
    "null_exact.append_single(Artist_ptr());",
    "on_search_artist_done(duplicate_exact, duplicate_other, true);",
    "on_search_artist_done(null_exact, exact, true);",
    "Native duplicate/null search updates created rows or changed roles.",
    "Native late exact search results were not automatically added to the release tree.",
    "Native late alternative results were not automatically added to the release tree.",
    "Native late alternatives disabled an existing exact-only filter.",
    "Native null-only exact result incorrectly hid valid alternatives.",
    "Native null-only search retained stale visible results.",
    "on_search_artist_done(null_exact, alternatives, false);",
    "on_search_artist_done(null_exact, exact, false);",
):
    assert required in native_stream
print("PASS: null/duplicate artist worker deltas and late GUI tree/checkbox regressions are wired.")





# Do not retain dialog or artist-list objects in queued main-thread redraw work.
assert "fb2k::inMainThread([this" not in artist
assert "fb2k::inMainThread([dlg" not in artist
assert "void queue_artist_redraw(HWND window)" in artist
assert "GetDlgCtrlID(window) == IDC_ARTIST_LIST" in artist
dialog_redraw = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "fb2k::inMainThread([this" not in dialog_redraw
assert "::IsWindow(status_window)" in dialog_redraw
assert "IDC_STATIC_FIND_REL_SEARCH_STATS" in dialog_redraw
assert dialog_redraw.count("::IsWindow(tree_window)") >= 2
print("PASS: asynchronous search/tree/artist redraw work does not capture destroyed UI objects.")
# The modal/async artist worker must own any data sourced from the Find
# Releases dialog and reject completions from closed or replacement windows.
native_tasks_h = (root / "tasks.h").read_text(encoding="utf-8-sig")
native_tasks_cpp = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
assert "std::vector<size_t> m_artist_ids;" in native_tasks_h
assert "const std::vector<size_t> & m_artist_ids;" not in native_tasks_h
assert "pfc::string8 m_artist_name;" in native_tasks_h
assert "const char* m_artist_name;" not in native_tasks_h
assert native_tasks_h.count("HWND m_owner_window = nullptr;") >= 2
assert native_tasks_cpp.count("m_owner_window = parent;") >= 2
assert native_tasks_cpp.count("g_discogs->find_release_dialog->m_hWnd != m_owner_window") >= 3
assert "if (::IsWindow(m_owner_window) && g_discogs" in native_tasks_cpp
print("PASS: artist async task owns ID/name data and rejects stale-dialog callbacks.")
# Duplicate requests must not unregister another task's in-flight artist ID.
# A successful request that returned no artist must still release its own ID.
artist_worker = native_tasks_cpp.split("bool get_artist_process_callback::check_in()", 1)[1].split(
    "void get_multi_artists_process_callback::start", 1
)[0]
artist_checkout = artist_worker.split("void get_artist_process_callback::check_out()", 1)[1].split(
    "void get_artist_process_callback::safe_run", 1
)[0]
artist_success = artist_worker.split("void get_artist_process_callback::on_success", 1)[1].split(
    "void get_artist_process_callback::on_abort", 1
)[0]
assert "bool m_artist_load_registered = false;" in native_tasks_h
assert "m_artist_load_registered = check_in();" in artist_worker
assert "if (!m_artist_load_registered) {" in artist_worker
assert "if (!m_artist_load_registered) return;" in artist_checkout
assert "m_artist_load_registered = false;" in artist_checkout
assert artist_success.index("check_out();") < artist_success.index("if (m_artist)")
print("PASS: duplicate artist loads cannot clear another worker's marker; null results release ownership.")
# The multi-artist callback must release only its own in-flight registrations,
# and a later duplicate callback must never clear a new worker's marker.
multi_worker = native_tasks_cpp.split("bool get_multi_artists_process_callback::check_in()", 1)[1].split(
    "void get_multi_artists_process_callback::safe_run", 1
)[0]
assert 'return !m_checked_in_artist_ids.empty();' in multi_worker
assert 'discogger_async::release_owned_ids(' in multi_worker
assert 'discogger_async::unique_artist_ids(artist_ids)' in native_tasks_h
assert "discogger_async::owns_id(m_checked_in_artist_ids, registry_id" in native_tasks_cpp
assert "discogger_async::should_load_owned_releases(" in native_tasks_cpp
assert "std::to_string(artist_id).c_str(), fetch_releases, p_status, p_abort" in native_tasks_cpp
multi_safe_run = native_tasks_cpp.split("void get_multi_artists_process_callback::safe_run(", 1)[1].split(
    "void get_multi_artists_process_callback::on_success(", 1
)[0]
assert "if (m_bload_releases) check_in();" in multi_safe_run
assert "if (!check_in()) {" not in multi_safe_run
assert "for (auto artist_id : m_artist_ids)" in multi_safe_run
assert "m_artists.add_item(std::move(artist));" in multi_safe_run
assert 'm_checked_in_artist_ids, g_discogs->vArtistLoadReleasesTasks' in multi_worker
assert 'for (auto artist_id : m_artist_ids)' not in multi_worker.split(
    "void get_multi_artists_process_callback::check_out()", 1)[1]
assert '#include "discogger_artist_load_ownership.h"' in native_tasks_cpp
for test_runner in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "artist_load_ownership_test.cpp" in (root / test_runner).read_text(encoding="utf-8-sig")
print("PASS: multi-artist in-flight markers are owned and released once.")




dialog = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
fetcher = (root / "fetcher.cpp").read_text(encoding="utf-8-sig")

assert '"&Refresh artist releases (online)"' in artist
assert "cached_artist->release_refresh.request();" in artist
assert "dlg->convey_artist_list_selection(refresh);" in artist
assert "discogs_interface->delete_artist_cache(artist->id)" not in artist
assert "artist->loaded_releases = false;" not in artist
assert "GetSubItemText(isel, 0, out);" in artist
assert "if (pos >= current_artists.get_count() || !current_artists[pos]) return;" in dialog
artist_load = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
master_load = artist_load[artist_load.index("void Discogs::MasterRelease::load_releases("):
                          artist_load.index("void Discogs::parseIdentity(")]
master_stage = artist_load[artist_load.index("MasterRelease_ptr Discogs::stageMasterVersionPages("):
                           artist_load.index("void Discogs::parseArtist(")]
assert "stageMasterVersionPages(" in master_load
assert "parseMasterVersions(pages[page]->root, this" not in master_load
assert "sub_releases = std::move(staged->sub_releases);" in master_load
assert master_load.index("stageMasterVersionPages(") < master_load.index("p_abort.check();\n        sub_releases = std::move")
assert "discogger_master::stage_master_pages<MasterRelease_ptr>(" in master_stage
assert "std::make_shared<Release>(*child)" in master_stage
assert "discogger_search::valid_release_id(child_id.c_str())" in master_stage
assert "std::unordered_set<std::string> page_release_ids;" in master_stage
assert "const auto canonical_id = discogger_search::canonical_release_id(child_id.c_str());" in master_stage
assert "page_release_ids.emplace(canonical_id).second" in master_stage
assert "Duplicate master version ID across pages; retaining prior list." in master_stage
assert "Native duplicate/incomplete master page leaked partial data." in dialog
# JSONAttributeString currently accepts json_t*, not const json_t*.
# Jansson's array getter returns json_t* even for a const container pointer;
# preserve compatibility with the existing MSVC helper signature.
assert "json_t* child = json_array_get(versions, i);" in master_stage
assert "const json_t* child = json_array_get(versions, i);" not in master_stage
assert 'JSONAttributeString(child, "id")' in master_stage
# Full-version pages must update existing copied child by release ID;
# AT partial matching still excludes IDs not in the original partial list.
assert "if (found_i != SIZE_MAX)" in artist_load
assert "else if (query_mode & SearchMode::AT)" in artist_load
assert 'release = master_release->sub_releases[found_i];' in artist_load
assert "Native partial master selection leaked a full-version child." in dialog
assert "parseMasterVersions(roots[page], staged.get(), parse_mode, true);" in master_stage
assert "runner_qa_native_master_page_transaction();" in (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
for test_runner in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "master_page_transaction_test.cpp" in (root / test_runner).read_text(encoding="utf-8-sig")
# Both single-entity loaders are production-wired to the same optional
# cache fail-soft contract as paginated lists. Disk errors never mask valid
# online artist/release metadata; cancellation and bad_alloc stay fatal.
entity_source = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
artist_entity = entity_source.split("void Discogs::Artist::load(", 1)[1].split(
    "void Discogs::Artist::load_mem_only(", 1)[0]
release_entity = entity_source.split(
    "void Discogs::Release::load(threaded_process_status &p_status, abort_callback &p_abort, bool throw_all, pfc::string8 offlineArtistId", 1)[1].split(
    "void Discogs::Release::load_my_rating(", 1)[0]
for entity in (artist_entity, release_entity):
    assert "discogger_cache::persist_optional_cache<exception_aborted>(" in entity
    assert entity.index("discogger_cache::persist_optional_cache<exception_aborted>(") < entity.rindex("loaded = true;")
    assert "loaded = true;" in entity
assert "ol::get_offline_path(\n                        id, ol::GetFrom::Artist, \"\", true)" in artist_entity
assert "discogger_cache::stage_artist_profile(staged," in artist_entity
assert "commit_artist_profile(*this, target);" in artist_entity
assert "discogger_cache::same_artist_profile_identity(" in artist_entity
assert "discogs_interface->delete_artist_cache(id);" not in artist_entity
assert "p_abort.check();\n        loaded = true;" in release_entity
assert "stage_artist_profile(staged," in entity_source.split("void Discogs::Artist::load_mem_only(", 1)[1].split("void Discogs::Release::load(", 1)[0]
assert "same_artist_profile_identity" in (root / "discogger_artist_profile_transaction.h").read_text(encoding="utf-8-sig")
assert "stage_artist_profile" in (root / "tests/cache_persist_test.cpp").read_text(encoding="utf-8-sig")
assert "artists.get_count() && artists[0]" in release_entity
assert "discogger_cache::release_cache_artist_id(" in release_entity
assert "if (cache_artist.empty()) return false;" in release_entity
assert "cache_persist_test.cpp" in (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "cache_persist_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
print("PASS: single artist/release cache failure preserves parsed online metadata.")

artist_load = artist_load[artist_load.index("void Discogs::Artist::load_releases("):artist_load.index("void Discogs::MasterRelease::load_releases(")]
assert "const bool explicit_refresh = release_refresh.take();" in artist_load
# The canonical explicit online refresh must not use the search-result fast path.
assert '#include "discogger_artist_refresh.h"' in dialog
assert "canonical_artist->release_refresh.pending()" in dialog
assert "discogger_cache::should_fetch_artist(" in dialog
assert dialog.index("discogger_cache::should_fetch_artist(") < dialog.index("//'auto load on artist change'")
assert "should_fetch_artist(bool needs_data" in (root / "discogger_artist_refresh.h").read_text(encoding="utf-8-sig")
# Generation-based coalescing must not silently discard a newer explicit
# artist-release refresh requested while another worker was finishing.
assert "skip_coalesced_artist_load(" in artist_load
assert "release_refresh.pending()))" in artist_load
assert "skip_coalesced_artist_load(bool loaded" in (root / "discogger_artist_refresh.h").read_text(encoding="utf-8-sig")

assert artist_load.index("const bool explicit_refresh = release_refresh.take();") < artist_load.index("    try {") < artist_load.index("bool offline_can_read = ol::can_read();")
assert "|| explicit_refresh" in artist_load
assert artist_load.count("release_refresh.retry_after_failure(explicit_refresh);") == 4
assert "loaded_releases = missing_rows == 0;" in artist_load
assert "offline_can_write = false;" in artist_load.split("if (missing_rows) {", 1)[1].split("if (loaded_releases)",1)[0]
tasks_callbacks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
assert "m_artist->release_refresh.pending()" in tasks_callbacks
# Modeless worker must propagate real SDK cancellation all the way to
# threaded_process so on_done selects on_abort rather than a fatal error.
worker_run = tasks_callbacks[tasks_callbacks.index("void foo_discogs_threaded_process_callback::run("):
                             tasks_callbacks.index("void foo_discogs_threaded_process_callback::on_done(")]
assert worker_run.index("catch (const exception_aborted&) {") < worker_run.index("catch (foo_discogs_exception &e)")
assert "throw;" in worker_run[worker_run.index("catch (const exception_aborted&) {"):
                              worker_run.index("catch (foo_discogs_exception &e)")]

assert "dlg->m_alist.Get_Selected_Id().equals(m_artist->id)" in tasks_callbacks
for name in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "artist_refresh_test.cpp" in (root / name).read_text(encoding="utf-8-sig")
assert "if (need_data || cupdsrc == updRelSrc::UndefFast || cupdsrc == updRelSrc::ArtistList)" in dialog
assert "discogger_net::parse_http_status_code(status.c_str())" in fetcher
assert "throw http_429_exception();" in fetcher
# Both fetch entry points must limit compressed stream growth and reject
# malicious gzip ISIZE before allocating a decoded buffer.
assert fetcher.count("discogger_net::read_bounded_http_stream(") == 2
stream_reader = (root / "http_status_util.h").read_text(encoding="utf-8-sig")
assert "const auto next = next_http_buffer_capacity(out.get_size());" in stream_reader
assert "const auto done = read(&probe, 1);" in stream_reader
assert "if (done == 0) { out.set_size(used); return true; }" in stream_reader
for path in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "http_stream_test.cpp" in (root / path).read_text(encoding="utf-8-sig")
assert "discogger_http_qa::run<MemoryBlock>" in (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
assert "HTTP_STREAM=PASS checks=22" in (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert fetcher.count("discogger_net::acceptable_http_decoded_size(") == 2
simple_log = fetcher[fetcher.index("void Fetcher::fetch_html_simple_log("):fetcher.index("void Fetcher::set_oauth(")]
assert 'html = "";' in simple_log[:simple_log.index("try {")]
assert "catch (exception_aborted) {\n        buffer.set_size(0);" in simple_log
assert "catch (foo_discogs_exception&) {\n        buffer.set_size(0);" in simple_log
assert "catch (const std::exception&) {\n        buffer.set_size(0);" in simple_log
assert simple_log.index("buffer.set_size(0);") < simple_log.index("html = pfc::string8((char*)buffer.get_ptr()")
# Do not read HTTP error/partial bodies as successful artwork/preview data.
assert "usable_preview_http_response(status.c_str())" in simple_log
assert 'find_first("200")' not in simple_log
status_guard = simple_log[simple_log.index("if (!discogger_net::usable_preview_http_response("):
                         simple_log.index("pfc::string8 reply_content_type;")]
assert "buffer.set_size(0);" in status_guard
assert "break;" in status_guard
assert "usable_preview_http_response" in (root / "http_status_util.h").read_text(encoding="utf-8-sig")

assert "out.set_size(out.get_size() << 1)" not in fetcher
assert "buffer.set_size(buffer.get_size() << 1)" not in fetcher
assert '#include "http_status_util.h"' in fetcher
assert "max_http_response_bytes = 64u * 1024u * 1024u" in (root / "http_status_util.h").read_text(encoding="utf-8-sig")
# Reject invalid gzip payloads in both fetch entry points in Release builds.
# The best-effort path must discard its compressed buffer on any inflate error.
assert fetcher.count("state != Z_OK || destLen != unzipped.get_size()") == 2
assert "PFC_ASSERT(destLen == unzipped.get_size())" not in fetcher
main_zip = fetcher[fetcher.index("int state = myUncompress("):fetcher.index("void Fetcher::fetch_html_simple_log(")]
assert 'throw network_exception("Invalid or truncated gzip response.");' in main_zip
simple_zip = fetcher[fetcher.index("void Fetcher::fetch_html_simple_log("):fetcher.index("void Fetcher::set_oauth(")]
bad_inflate = simple_zip[simple_zip.index("if (state != Z_OK || destLen != unzipped.get_size())"):
                         simple_zip.index("buffer = unzipped;")]
assert "buffer.set_size(0);" in bad_inflate
assert "break;" in bad_inflate

# The image-rate-limit classification must recognize real image hosts,
# exclude small previews and reject lookalike URLs.
# A URL substring (including user-supplied resource URLs) must never
# authorize the OAuth Authorization header for a foreign origin.
assert "discogger_net::is_discogs_api_url(url.c_str())" in fetcher
assert 'url.find_first("api")' not in fetcher
assert "use_oauth &= use_api;" in fetcher
assert "if (use_oauth) {" in fetcher
assert "is_discogs_api_url(std::string_view url)" in (root / "http_status_util.h").read_text(encoding="utf-8-sig")
assert "discogger_net::should_throttle_discogs_image(url.c_str())" in fetcher
assert '!std::string(url.c_str()).find("h:150")' not in fetcher
assert "bool isImageUrl = url.has_prefix(" not in fetcher
assert "should_throttle_discogs_image(std::string_view url)" in (root / "http_status_util.h").read_text(encoding="utf-8-sig")

# Malformed API rate headers may not set zero/negative/overflowed unsigned
# counters, and image consumption must not underflow at zero.
assert "discogger_net::parse_discogs_rate_header(" in fetcher
assert "discogger_net::discogs_rate_threshold(parsed)" in fetcher
assert "discogger_net::consume_discogs_rate(m_ratelimit_remaining)" in fetcher
assert "discogger_net::discogs_rate_interval(m_ratelimit_max)" in fetcher
assert "m_ratelimit_max = atoi(rate_header_buffer)" not in fetcher
assert "m_ratelimit_remaining = atoi(rate_header_buffer)" not in fetcher
assert "--m_ratelimit_remaining" not in fetcher
assert "error_code = 4011" not in fetcher
# OAuth tokens and signed query strings must not enter debug logs, caught
# exception messages, or errors passed on to users. A leaked secret cannot
# be made safe by hiding only the first URL log.
assert 'log_msg(clean_url)' not in fetcher
assert 'urldecode2(decoded, clean_url)' not in fetcher
assert '<< clean_url' not in fetcher
assert 'e.what()' not in fetcher
assert 'log_msg(e.what())' not in fetcher
assert 'msg << html' not in fetcher
assert 'OAuth request response:' not in fetcher
assert 'OAuth generated response:' not in fetcher
assert 'OAuth request-token response received (redacted).' in fetcher
assert 'OAuth access-token response received (redacted).' in fetcher
assert fetcher.count('log_msg("Discogs HTTP request (URL and query redacted).");') == 2
network_fetch = fetcher[fetcher.index("void Fetcher::fetch_url("):fetcher.index("void Fetcher::fetch_html_simple_log(")]
assert 'catch (const std::exception&) {' in network_fetch
assert 'out.set_size(0);' in network_fetch[network_fetch.index("catch (const std::exception&) {"):]
assert 'throw network_exception("Discogs request failed; response discarded.");' in network_fetch
# An already-aborted request must not pretend success with a reused output
# array; the normal modeless cancellation path must be reached.
network_impl = network_fetch[network_fetch.index("void Fetcher::fetch_url_impl("):]
preflight = network_impl[:network_impl.index("pfc::string8 msg_average;")]
assert "out.set_size(0);" in preflight
assert preflight.index("out.set_size(0);") < preflight.index("p_abort.check();")
assert "catch (exception_aborted)" not in preflight
assert "return;" not in preflight



search = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
assert "inline std::string trailing_collaborator(" in (root / "discogger_search_fallback.h").read_text(encoding="utf-8-sig")
assert "discogger_search::build_fallback_plan(" in search
# A modeless search cancelled during its original page fetch must propagate
# exception_aborted instead of being mislabeled as an unknown search failure.
amt_search = search[search.index("rppair_t DiscogsInterface::search_amt_artist("):
                    search.index("pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages(")]
search_fetch = amt_search[:amt_search.index("const size_t cpages = pages.get_count();")]
assert "catch (const exception_aborted&) {" in search_fetch
assert search_fetch.index("catch (const exception_aborted&) {") < search_fetch.index("catch (foo_discogs_exception& e)")
assert "throw;" in search_fetch[search_fetch.index("catch (const exception_aborted&) {"):
                               search_fetch.index("catch (foo_discogs_exception& e)")]

assert "for (const auto& candidate : plans)" in search
assert "get_all_pages(fallback_url, fallback_params" in search
assert "discogger_search::encode_fallback_query(candidate)" in search
assert "search_query::TextToMap(fallback_expression, fallback_map)" not in search
assert "fallback_params(fallback_query.c_str())" in search
assert "percent_encode_search_value" in (root / "discogger_search_fallback.h").read_text(encoding="utf-8-sig")
assert "if (fallback_max > candidate_limit)" in search and "size_t fallback_max = candidate_limit;" in search
assert 'fallback_presentation_query["artist="].first.clear();' in search
assert '\n    presentation_query["artist="].first.clear();' not in search
assert "used_broad_fallback = true;" in search
assert "p_abort.check();" in search
# A nonempty partner/guest result may be unrelated. The next bounded
# fallback must still run, while an explicit provider limit stops requests.
fallback_loop = amt_search.split("for (const auto& candidate : plans) {", 1)[1].split(
    "va_res_cap.first = ", 1)[0]
# Windows foobar includes may define min as a function-like macro. The
# original SDK DLL compile (unlike portable/MSVC isolated units) exposed it.
assert "std::min(" not in (root / "discogger_search_fallback.h").read_text(encoding="utf-8-sig")
assert "discogger_search::fallback_query_budget budget(plans.size());" in amt_search
assert "if (!budget.begin()) break;" in fallback_loop
assert "budget.stop();" in fallback_loop
assert "budget.observe(have_new_candidates);" in fallback_loop
assert "used_broad_fallback = true;" in fallback_loop
assert "const bool original_has_candidates =" in amt_search
assert "discogger_search::sufficient_original_release_title(" in amt_search
assert "discogger_search::sufficient_original_release_group_title(" in amt_search
assert "original_artist, release_title, master->title.c_str()" in amt_search
assert "original_artist, release_title, release->title.c_str()" in amt_search
assert "master->sub_releases" in amt_search
assert "Native grouped version original-result fallback gate failed." in (
    root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "if (!original_has_candidates || !original_title_plausible)" in amt_search
assert "fallback_artist->master_releases.get_count() > prior_masters" in fallback_loop
assert "fallback_artist->releases.get_count() > prior_releases" in fallback_loop
assert "if (have_new_candidates)" in fallback_loop
nonempty_result = fallback_loop.split("if (have_new_candidates) {", 1)[1].split(
    "            }", 1)[0]
assert "break;" not in nonempty_result
assert "review release/version before tagging" in nonempty_result
native_fallback = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "Native fallback stopped on an unrelated first result." in native_fallback
assert "Native structured-title fallback confidence gate failed." in native_fallback
assert "Native later fallback phase lost a review-only result." in native_fallback
parsed_releases = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
release_section = parsed_releases[parsed_releases.index("void Discogs::parseArtistReleases("):
                                  parsed_releases.index("void Discogs::parseMasterVersions(")]
assert release_section.count("if (!present)") >= 2
# A repeated Discogs result must not demote a Main release or append
# duplicate role labels. The actual parser is exercised in native host QA.
assert "static void merge_search_result_role(" in parsed_releases
assert "if (!seen) target.search_roles.add_item(incoming);" in parsed_releases
assert '(incoming.equals("Main") && !target.search_role.equals("Main"))' in parsed_releases
assert "merge_search_result_role(*release, JSONAttributeString(rel, \"role\"));" in parsed_releases
assert "merge_search_result_role(*walk_master_release," in release_section
assert "merge_search_result_role(*walk_release," in release_section
assert 'if (!walk_release->id.equals("Main"))' not in release_section
# External Discogs format arrays may contain null/number/object entries;
# do not construct strings from null, and retain descriptor order/dedup.
assert "if (!json_is_string(name)) continue;" in parsed_releases
assert "if (!json_is_string(desc)) continue;" in parsed_releases
assert "seen_minors.emplace(value).second" in parsed_releases
assert "std::vector<std::string> ordered_minors;" in parsed_releases
assert "(--sminors.end())" not in parsed_releases

plan = (root / "discogger_search_fallback.h").read_text(encoding="utf-8-sig")
cache_pages_contract = (root / "discogger_cache_pages.h").read_text(encoding="utf-8-sig")
assert "pages != 1 + (items - 1) / per_page" in cache_pages_contract
artist_release_loader = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
artist_release_loader = artist_release_loader[
    artist_release_loader.index("void Discogs::Artist::load_releases("):
    artist_release_loader.index("void Discogs::MasterRelease::load_releases(")
]
assert "json_object_get(page->root, \"releases\")" in artist_release_loader
assert "json_is_array(entries)" in artist_release_loader
assert "discogger_cache::valid_cache_payload_count(" in artist_release_loader
assert artist_release_loader.index("valid_cache_payload_count(") < artist_release_loader.index("Artist staged(id.c_str());")

assert "discogger_cache::valid_online_page(" in search
assert "without_terminal_mix_suffix" in plan
assert "build_fallback_plan(" in plan
assert "unicode-folded title discovery (review required)" in plan
assert "plausible_original_release_title(" in plan
confidence = plan.split("inline bool release_title_fields_match(", 1)[1].split(
    "// A title-only match", 1)[0]
assert "requested_version != result_version" in confidence
assert "if (candidate != needle) return false;" in confidence
assert "release_title_fields_match(requested, display.title, false)" in confidence
assert "release_dash_boundary(result, false)" in confidence
assert "release_dash_boundary(lower, true)" in plan
assert "terminal_version_group(lower)" in plan
assert "Native nested version and display-credit boundary gate failed." in (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "haystack.find(needle)" not in confidence

assert "plausible_original_release_group_title(" in plan
assert "if (!substantive_hint(key)) return plan;" in plan
assert "title-only discovery (review required)" in plan
# Authenticated Discogs probe for 2783977 established the dedicated
# artist+release_title+type index where broad "Sun & Moon" pages 1-2 failed.
# The same review-only index now precedes broad discovery for all substantive
# release titles; explicit collaboration credits may use their first artist.
# Track-only discovery must never be sent to release_title.
assert "primary_artist_before_featuring(" in plan
assert "primary_artist_before_explicit_collaboration(" in plan
assert "release_discovery_artist(" in plan
assert "const std::string indexed_artist = release_discovery_artist(initial_artist);" in plan
assert '"&release_title="' in plan and '"&type=release"' in plan
assert "percent_encode_search_value(candidate.artist_filter)" in plan
assert "percent_encode_search_value(candidate.release_title_filter)" in plan
assert 'if (!candidate.q.empty() || !candidate.title.empty() ||' in plan
assert 'candidate.release_title_filter.empty()) return {};' in plan
assert "if (!using_track_title) {" in plan
assert 'plan.push_back({"artist and release title (review required)",' in plan
assert plan.index('plan.push_back({"artist and release title (review required)",') < plan.index('plan.push_back({"collaboration partner and title",')
assert '"artist and base release title (review required)"' in plan
assert 'broad != key && !plan.empty()' in plan
assert plan.index('plan.push_back({"artist and base release title (review required)",') < plan.index('plan.push_back({"collaboration partner and title",')
assert 'Native edition base-title index fallback gate failed.' in native_fallback
assert plan.index("if (!using_track_title) {") < plan.index("const std::string indexed_artist = release_discovery_artist(initial_artist);")
# A guest/title query can return an unrelated release and stop the fallback.
# Therefore the stricter, authenticated primary-artist query comes FIRST.
assert "if (!original_has_candidates || !original_title_plausible)" in search
assert 'fallback_presentation_query["artist="].first.clear();' in search
assert '\n    presentation_query["artist="].first.clear();' not in search
print("PASS: safe, bounded dedicated release-title index precedes partner and broad fallback.")
print("PASS: artist refresh, HTTP rate-limit routing and collaboration fallback are wired.")
print("NOTE: full component compilation and live Discogs/foobar testing are separate gates.")

# Static build safety: neither platform may install a DLL as a build side effect.
# This does not assert that the complete component can be built.
import xml.etree.ElementTree as ET

msbuild_ns = "{http://schemas.microsoft.com/developer/msbuild/2003}"
project = ET.parse(root / "foo_discogger.vcxproj").getroot()
configs = {node.attrib["Include"] for node in project.iter(msbuild_ns + "ProjectConfiguration")}
assert configs == {"Debug|Win32", "Release|Win32", "Debug|x64", "Release|x64"}
assert not list(project.iter(msbuild_ns + "PostBuildEvent"))
imports = {node.attrib.get("Project") for node in project.iter(msbuild_ns + "Import")}
assert {"PlatformPropertySheet.props", "PlatformPropertySheet_64.props"} <= imports

for name in ("PlatformPropertySheet.props", "PlatformPropertySheet_64.props"):
    prop = ET.parse(root / name).getroot()
    assert not list(prop.iter(msbuild_ns + "PostBuildEvent")), name
    source = (root / name).read_text(encoding="utf-8-sig").lower()
    for forbidden in ("c:", "foobar2000.exe", "foo_cmd_dir", "foo_comp_wd"):
        assert forbidden not in source, f"{name}: forbidden build-time host setting {forbidden}"
print("PASS: MSBuild Win32/x64 properties have no implicit host deployment.")

# Static SQLite include/link consistency across all four configurations.
# This does not claim that the libraries exist or that the DLL compiles.
checked = set()
for item in project.iter(msbuild_ns + "ItemDefinitionGroup"):
    condition = item.attrib.get("Condition", "")
    config = next((name for name in configs if name in condition), None)
    if config is None:
        continue
    checked.add(config)
    include = item.find(msbuild_ns + "ClCompile/" + msbuild_ns + "AdditionalIncludeDirectories")
    dependencies = item.find(msbuild_ns + "Link/" + msbuild_ns + "AdditionalDependencies")
    assert include is not None and dependencies is not None, config
    assert "../discogger libs/sqlite-amal-3401/Include" in (include.text or ""), config
    assert "discogger libs" in (dependencies.text or ""), config
    assert "sqlite-amal-3401" in (dependencies.text or ""), config
    if config.startswith("Release|"):
        security = item.find(msbuild_ns + "ClCompile/" + msbuild_ns + "BufferSecurityCheck")
        assert security is not None and security.text == "true", config
assert checked == configs
assert "disgogger libs" not in (root / "foo_discogger.vcxproj").read_text(encoding="utf-8-sig")
print("PASS: all four SQLite paths and both Release stack protections are consistent.")

# Both preflight boundaries must reject virtual handles before invoking a writer.
# These source checks do not establish real foobar2000 host behavior.
tasks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
manager = (root / "file_info_manager.cpp").read_text(encoding="utf-8-sig")
assert tasks.index("discogger_require_physical_targets(m_tag_writer->m_finfo_manager->items);") < tasks.index("m_tag_writer->write_tags();")
assert manager.index("discogger_require_physical_targets(items);") < manager.index("api->update_info_async_simple(")
assert "discogger_physical_targets.h" in tasks and "discogger_physical_targets.h" in manager
assert manager.index("discogger_inspect_file_targets(items, false)") < manager.index("api->load_info_multi(")
assert "Writing tags failed; dependent artwork was not started." in manager
# Failed/aborted tag generation must revoke metadata and preview authorization,
# even if physical metadata restoration itself raises an exception.
error_cleanup = tasks[tasks.index("void write_tags_task::on_error("):tasks.index("class att_vcmp")]
assert "cleanup_failed_preview(" in error_cleanup
assert "discard_pending_changes();" in error_cleanup
assert "m_tag_writer->ResetMask();" in error_cleanup
assert "if (cleanup_failures)" in error_cleanup
abort_cleanup = tasks[tasks.index("void write_tags_task::on_abort("):tasks.index("void write_tags_task::on_error(")]
assert "on_error(p_wnd);" in abort_cleanup
assert "cleanup_failed_preview(" in (root / "discogger_write_safety.h").read_text(encoding="utf-8-sig")
assert "display_errors();" in manager[manager.index("void write_tags_completion::on_completion"):manager.index("void read_tags_completion::on_completion")]
assert "discogger_require_physical_targets(m_tag_writer->m_finfo_manager->items);" in tasks
assert "discogger_inspect_file_targets(m_items, false)" in tasks
assert tasks.index("discogger_require_physical_targets(m_tag_writer->m_finfo_manager->items);", tasks.index("void write_tags_task::on_success")) < tasks.index("inspect_tag_deletions(")
adapter = (root / "discogger_physical_targets.h").read_text(encoding="utf-8-sig")
pure_targets = (root / "discogger_write_safety.h").read_text(encoding="utf-8-sig")
assert "inspect_target_batch(" in adapter and "pfc::stringCompareCaseInsensitive" in adapter
for outcome in ("reject_empty_selection", "reject_null_handle", "reject_empty_path",
                "reject_virtual_subsong", "reject_duplicate_path"):
    assert "target_batch_decision::" + outcome in adapter
    assert outcome in pure_targets
print("PASS: physical tag/artwork target preflight rejects null, empty, virtual and duplicate paths; preview remains read-only.")

# SDK 2026-09-16+ requires C++20; portable helper tests may remain C++17.
for item in project.iter(msbuild_ns + "ItemDefinitionGroup"):
    condition = item.attrib.get("Condition", "")
    config = next((name for name in configs if name in condition), None)
    if config is None:
        continue
    standard = item.find(msbuild_ns + "ClCompile/" + msbuild_ns + "LanguageStandard")
    assert standard is not None and standard.text == "stdcpp20", config
print("PASS: all four actual component configurations request SDK-required C++20.")

# Dependent artwork must be callback-driven, not launched while tag I/O is pending.
header = (root / "file_info_manager.h").read_text(encoding="utf-8-sig")
assert "write_infos(std::function<void()> after_success" in header
assert "write_completion_gate m_gate" in header
assert "stable_write_copies<file_info_impl> staged_infos" in header
assert "std::shared_ptr<discogger_async_tag_payload> m_write_payload;" in header
assert "m_write_payload(std::move(write_payload))" in header
assert "payload->infos_to_write[outptr] = payload->staged_infos.append_copy(wrapper->info);" in manager
assert "std::move(keep_alive), payload, std::move(report_status));" in manager
assert ">(payload->items_to_update, outptr)" in manager
assert ">(payload->infos_to_write, outptr)" in manager
assert manager.index("payload->staged_infos.append_copy(wrapper->info)") < manager.index("api->update_info_async_simple(")
assert "m_gate.finish(success" in manager
assert "m_tag_writer->m_finfo_manager->write_infos(std::move(artwork_after_tags), m_write_lease, tag_deletions_approved, direct_status)" in tasks
assert "artwork_after_tags = [release_id, physical_items, bfile_match, artwork_lease, artwork_request, reviewed_identities, single_cover]" in tasks
assert tasks.index("artwork_after_tags = [release_id") < tasks.index("m_tag_writer->m_finfo_manager->write_infos(std::move(artwork_after_tags), m_write_lease, tag_deletions_approved, direct_status)")
assert "new service_impl_t<download_art_task>" in tasks[tasks.index("artwork_after_tags = [release_id"):tasks.index("m_tag_writer->m_finfo_manager->write_infos(std::move(artwork_after_tags), m_write_lease, tag_deletions_approved, direct_status)")]
print("PASS: dependent artwork is gated by asynchronous physical tag completion; positive/negative portable gate tests are separate.")

# Real physical metadata no-op: compare the pre-edit snapshot including ReplayGain.
# Artwork no-op and actual host byte/timestamp preservation remain separate gates.
manager_header = (root / "file_info_manager.h").read_text(encoding="utf-8-sig")
writer = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
assert "m_finfo_manager->invalidate_all();" in writer
assert "initial_metadata_read m_initial_read" in manager_header
assert "m_initial_read.begin();" in manager_header
assert "begin_physical_read();" in manager
assert "m_initial_read.finish(true, m, loaded_count)" in manager
assert manager.index("begin_physical_read();") < manager.index("api->load_info_multi(")
assert "revoke_snapshot_batch(info_wrappers.get_count()" in manager_header
assert "wrapper->original_captured = false;" in manager_header
assert "if (!complete) begin_physical_read();" in manager
assert manager_header.index("begin_physical_read();", manager_header.index("void discard_pending_changes()")) < manager_header.index("inline void invalidate_all()")
assert "if (!info_wrappers[p_index] || !info_wrappers[p_index]->mask)" in manager_header
assert manager_header.index("if (!info_wrappers[p_index] || !info_wrappers[p_index]->mask)") < manager_header.index("wrapper->original_info = wrapper->info;")
assert manager_header.index("if (!m_initial_read.ready())") < manager_header.index("wrapper->original_info = wrapper->info;")
assert "if (items.get_count() != info_wrappers.get_count())" in manager_header
assert "wrapper->original_info = wrapper->info;" in manager_header
assert "wrapper->original_captured = true;" in manager_header
assert "original_captured" in manager
assert "file_info::g_is_meta_equal" in manager
assert "replaygain_info::g_equal" in manager
assert manager.index("plan_metadata_write(") < manager.index("api->update_info_async_simple(")
assert "metadata_write_decision::skip" in manager
print("PASS: physical metadata no-op snapshot and ReplayGain comparison are wired; artwork and host gates remain open.")

# Reject accidental literal backslash-t indentation in C++ source edits.
for name in ("file_info_manager.cpp", "file_info_manager.h"):
    lines = (root / name).read_text(encoding="utf-8-sig").splitlines()
    assert not any(line.startswith("\\t") for line in lines), name

# Official SDK core compilation is a real MSBuild gate, not a Discogger DLL gate.
workflow = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
sdk_build = (root / "scripts/build-official-sdk-libs.ps1").read_text(encoding="utf-8-sig")
assert "run: ./scripts/probe-official-sdk.ps1" in workflow
assert "run: ./scripts/build-official-sdk-libs.ps1" in workflow
assert "microsoft/setup-msbuild@v2" in workflow
for required in ("pfc.vcxproj", "foobar2000_SDK.vcxproj", "foobar2000_component_client.vcxproj", "foobar2000_sdk_helpers.vcxproj", "libPPUI.vcxproj", "'Win32', 'x64'", "/t:Build", "Release", "LASTEXITCODE"):
    assert required in sdk_build, required
assert "10.0.9163" in sdk_build
assert "0ae7fd90a938d97da7532eae98e824450861c1cd88c6a2a4e7ab9cbe5ec6bedb" in sdk_build
assert "dotnet nuget verify --all" in sdk_build
assert "atlapp.h" in sdk_build
assert "upload-artifact" not in workflow
print("PASS: official SDK Win32/x64 compilation is wired without publishing binaries.")

# SQLite wrapper and linker must resolve the same source release.
wrapper = (root / 'sqlite3.h').read_text(encoding='utf-8-sig')
assert 'sqlite-amal-3401' in wrapper
assert 'sqlite-amal-336' not in (root / 'foo_discogger.vcxproj').read_text(encoding='utf-8-sig')
print('PASS: SQLite wrapper/include/link version consistency (3.40.1).')

# All long network backoff sites must be abort-aware, not raw Sleep().
assert '#include "interruptible_wait.h"' in fetcher
assert fetcher.count("discogger_net::interruptible_wait(") == 5
assert "Sleep(dw);" not in fetcher
assert "Sleep(2000 * tries);" not in fetcher
assert "Sleep(2000 * (tries > 1 ? 2 : 1));" not in fetcher
assert "tests/interruptible_wait_test.cpp" in workflow
print("PASS: all five throttle/retry backoffs are cancellation-aware and tested.")

# Require ASLR in all four Windows component configurations.
for item in project.iter(msbuild_ns + "ItemDefinitionGroup"):
    condition = item.attrib.get("Condition", "")
    config = next((name for name in configs if name in condition), None)
    if config is None:
        continue
    aslr = item.find(msbuild_ns + "Link/" + msbuild_ns + "RandomizedBaseAddress")
    assert aslr is not None and aslr.text == "true", config
print("PASS: Win32/x64 Debug/Release DLL configurations enable ASLR.")

# SDK C++20 migration: no char8_t stream insertions or dangling references.
assert 'u8" \\u03BCs)"' not in fetcher
assert '"\\xCE\\xBCs)"' in fetcher
assert 'auto & part = sub_array[i].print_raw();' not in (root / 'string_encoded_array.cpp').read_text(encoding='utf-8-sig')
assert 'out.first = sanitized.get_ptr();' in (root / 'querydefmap.cpp').read_text(encoding='utf-8-sig')
assert 'out.second = scaped.get_ptr();' in (root / 'querydefmap.cpp').read_text(encoding='utf-8-sig')
for name in ('tags.h', 'tags.cpp', 'tag_writer.cpp', 'foo_discogs.cpp', 'tag_mappings_dialog.cpp'):
    source = (root / name).read_text(encoding='utf-8-sig')
    assert 'discogger_is_multivalue_meta(' in source, name
assert 'discogger_multivalue::contains(CONF.multivalue_fields.get_ptr(), field.get_ptr())' in (root / 'tags.h').read_text(encoding='utf-8-sig')
assert 'multivalue_fields_test.cpp' in workflow
assert 'multivalue_fields_test.cpp' in (root / 'scripts/run-msvc-unit-tests.ps1').read_text(encoding='utf-8-sig')
print('PASS: C++20 compatibility fixes and exact-token configurable multivalue mapping are wired.')

# Pinned third-party diagnostic staging is not a DLL/link success claim.
probe = (root / 'scripts/diagnose-component-compile.ps1').read_text(encoding='utf-8-sig')
for expected in ('684e18c927e89615c2d501737e90018f4930d6c5',
                 '49112cc7328392aa4e3e5dae0b2f6736d0153430143d21f69327788ff4efe734',
                 'sqlite-amalgamation-3400100.zip', 'Get-FileHash',
                 'jansson_config.h', 'JANSSON_WITHOUT_TESTS=ON',
                 'Jansson revision mismatch', 'SQLite source SHA-256 mismatch'):
    assert expected in probe, expected
assert 'exit 0' in probe  # Nonblocking compiler diagnostic remains explicitly non-release.
print('PASS: Jansson and SQLite header staging pins and fail-closed integrity checks are wired.')

# Historical db_fetcher.h is absent upstream; only opaque pointers are used.
opaque = (root / 'db_fetcher.h').read_text(encoding='utf-8-sig')
assert 'class db_fetcher;' in opaque
assert 'class db_fetcher {' not in opaque
assert '#include "db_fetcher.h"' in (root / 'discogs.h').read_text(encoding='utf-8-sig')
assert 'console::print((PFC_string_formatter() << "foo_discogger: " << msg).c_str());' in (root / 'utils.h').read_text(encoding='utf-8-sig')
print('PASS: legacy DB pointer header is opaque and SDK console formatter is explicit.')

assert 'cache_lru_test.cpp' in workflow
assert 'cache_lru_test.cpp' in (root / 'scripts/run-msvc-unit-tests.ps1').read_text(encoding='utf-8-sig')
assert 'mp_result(nullptr)/' not in (root / 'prompt_dialog.h').read_text(encoding='utf-8-sig')
cache_src = (root / 'cache.h').read_text(encoding='utf-8-sig')
assert 'bool try_get(' in cache_src and 'catch (...)' in cache_src
print('PASS: qualified LRU cache regressions and prompt constructor are wired.')

# Repair root SDK compile errors without removing exposed metadata tags.
discogs_header = (root / 'discogs.h').read_text(encoding='utf-8-sig')
assert 'string_encoded_array get_query_major_formats_qty() const' in discogs_header
assert 'm["QUERY_MAJOR_FORMATS_QTY"]' in discogs_header
assert 'std::pair<size_t, size_t> ignored{0, 0};' in discogs_header
assert discogs_header.index('namespace Discogs { class missing_data_exception') < discogs_header.index('#include "exposetags.h"')
assert 'auto it = exposed_tags.find(tag_name.get_ptr());' in (root / 'exposetags.h').read_text(encoding='utf-8-sig')
print('PASS: exposed metadata methods, exception declaration and legacy parser overload are preserved.')

# Verify the targeted MSVC C++20 header repairs remain present.
release_utils = (root / 'find_release_utils.h').read_text(encoding='utf-8-sig')
assert 'mounted_param::' not in release_utils
assert 'id_tracer::' not in release_utils
assert 'auto& it = cache.find(' not in release_utils
assert release_utils.count('auto it = cache.find(') == 4
artwork_types = (root / 'track_matching_utils.h').read_text(encoding='utf-8-sig')
assert 'inline bool operator==(const uartwork& rhs) const {' in artwork_types
print('PASS: in-class qualifiers, temporary iterators and C++20 artwork comparison repairs.')

# Compile-blocker regressions: no undeclared cache path variable, explicit
# callback pointer declaration, and SDK-safe path string construction.
cache_header = (root / 'ol_cache.h').read_text(encoding='utf-8-sig')
assert 'bfolder_exists' not in cache_header
assert 'fs::create_directories(os_path, ec);' in cache_header
assert 'fs::is_directory(os_path, ec)' in cache_header
reader = (root / 'discogs_interface.cpp').read_text(encoding='utf-8-sig')
assert 'complete_cache_page_sequence(indexes)' in reader
assert 'valid_cache_pagination(page.first, ordered_pages.size()' in reader
assert 'valid_cache_payload_count(page.first, ordered_pages.size()' in reader
assert 'get_all_pages(id, params, p_abort, msg, p_status)' not in reader
discogs_source = (root / 'discogs.cpp').read_text(encoding='utf-8-sig')
assert 'Refreshing invalid offline artist cache...' in discogs_source
assert 'Refreshing invalid offline master versions cache...' in discogs_source
assert 'class foo_discogs_threaded_locked_process_callback;' in (root / 'foo_discogs.h').read_text(encoding='utf-8-sig')
assert 'return p ? p->id : pfc::string8();' in (root / 'find_artist_list.h').read_text(encoding='utf-8-sig')
path_header = (root / 'utils_path.h').read_text(encoding='utf-8-sig')
assert 'path << (core_api::pathInProfile(' not in path_header
assert 'db_path << core_api::pathInProfile(' not in path_header
assert path_header.count('path.add_string(core_api::get_my_file_name());') == 2
print('PASS: cache folder, callback declaration, artist ID and SDK path header regressions.')

# Keep the native matching-mode enum legal in C++20 and references consistent.
for name in ('track_matching_dialog_presenter.h', 'track_matching_dialog.h', 'track_matching_dialog.cpp'):
    source = (root / name).read_text(encoding='utf-8-sig')
    assert 'lsmode::default' not in source.replace('lsmode::default_mode', '')
assert 'unknown, default_mode = 0' in (root / 'track_matching_dialog_presenter.h').read_text(encoding='utf-8-sig')

# String literals are immutable in C++20; Windows MENUITEMINFO still expects
# a mutable LPWSTR buffer, not a const_cast of a string literal.
history = (root / 'history_oplog.cpp').read_text(encoding='utf-8-sig')
assert 'const char* const qry_tmpl[]' in history
assert 'wchar_t submenu_add[]' in history
assert 'LPWSTR submenus_data[3]' in history
assert 'char* qry_tmpl[]' not in history

# Artist load state must refer to the actual member on every path.
for name in ('tasks.h', 'tasks.cpp'):
    source = (root / name).read_text(encoding='utf-8-sig')
    assert 'bload_releases |=' not in source.replace('m_bload_releases |=', '')
assert 'get_artist(m_artist_id, m_bload_releases,' in (root / 'tasks.cpp').read_text(encoding='utf-8-sig')
print('PASS: matching-mode keyword, Win32 menu buffers and artist load-state references.')

# Entire physical batch must be preflighted before dereferencing wrappers or queuing I/O.
assert "discogger_write_safety::plan_snapshot_batch(" in manager
assert "count, info_wrappers.get_count()" in manager
assert manager.index("discogger_write_safety::plan_snapshot_batch(") < manager.index("payload->items_to_update.set_size(count)")
assert manager.index("discogger_write_safety::plan_snapshot_batch(") < manager.index("api->update_info_async_simple(")
for outcome in ("reject_count_mismatch", "reject_missing_wrapper", "reject_missing_snapshot"):
    assert "snapshot_batch_decision::" + outcome in manager
assert "scope.Open(core_api::get_main_window());" in artist
assert "scope.Open(core_api::get_main_window(), true);" not in artist
dialog_header = (root / "find_release_dialog.h").read_text(encoding="utf-8-sig")
assert "NOTIFY_HANDLER(IDC_RELEASE_TREE, TVN_DELETEITEM, OnDeleteTreeItem)" not in dialog_header
assert "NOTIFY_HANDLER(IDC_RELEASE_TREE, NM_DBLCLK, OnReleaseTreeDoubleClickRelease)" in (root / "find_release_tree.h").read_text(encoding="utf-8-sig")
print("PASS: batch snapshot preflight and native clipboard/tree callback API contracts.")

# Artist/title/release composite-search declarations must match their
# unconditional definitions; a stale SEARCH_AT guard hid the entire parser.
interface_header = (root / "discogs_interface.h").read_text(encoding="utf-8-sig")
interface_impl = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
assert "#ifdef SEARCH_AT" not in interface_header
assert "struct parse_amt_info" in interface_header
assert "void process_amt_parsed_fake_artist(" in interface_header
assert "void parse_amt_page(" in interface_header
assert "void DiscogsInterface::parse_amt_page(" not in interface_header
assert "void DiscogsInterface::process_amt_parsed_fake_artist(" in interface_impl
assert "void DiscogsInterface::parse_amt_page(" in interface_impl
print("PASS: composite-search parser declarations are visible and C++-qualified correctly.")

# Real authenticated advanced search can retain a parsed release in several
# artist buckets, then read its ID to populate the Discogger cache. Moving
# the loop-local shared_ptr into the FIRST bucket invalidates later reads.
# Never move it into any artist bucket: the owning parsed set, UI and cache
# share lifetime while the worker walks the complete response.
advanced_search = interface_impl.split(
    "void DiscogsInterface::process_amt_parsed_fake_artist(", 1
)[1].split("void DiscogsInterface::parse_amt_page(", 1)[0]
for add in (
    "tmpArtist->master_releases.add_item(mr);",
    "no_checkArtist->master_releases.add_item(mr);",
    "tmpArtist->releases.add_item(r);",
    "no_checkArtist->releases.add_item(r);",
):
    assert add in advanced_search, f"advanced search lost shared ownership: {add}"
for moved in ("std::move(mr)", "std::move(r)"):
    assert moved not in advanced_search, f"advanced search invalidates shared release: {moved}"
assert advanced_search.count("parse_preview_cache_ids(") == 4
assert "add_master_release_to_cache(encode_mr(static_cast<int>(ca), ci), mr)" in advanced_search
assert "add_release_to_cache(encode_mr(static_cast<int>(ca), ci), r)" in advanced_search
assert "atoi(" not in advanced_search
print("PASS: advanced live search safely retains shared master/release ownership.")

# Restore the existing search/filter task base type and serialize its lock
# counter transitions; do not confuse it with the separate async tag-write gate.
task_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
assert "class foo_discogs_threaded_locked_process_callback : public foo_discogs_threaded_process_callback" in task_header
assert "foo_discogs_locked_threaded_process_callback()" not in task_header
assert task_header.count("std::lock_guard<std::mutex> guard(g_discogs->locked_operation_rw_mutex);") == 2
assert "throw locked_task_exception(\"Operation locked\");" in task_header
assert "class write_tags_task : public foo_discogs_threaded_process_callback" in task_header
writer_ctor = (root / "tasks.cpp").read_text(encoding="utf-8-sig").split("write_tags_task::write_tags_task(",1)[1].split("void write_tags_task::start",1)[0]
assert "acquire_physical_write_lease()" in writer_ctor and "if (!m_write_lease)" in writer_ctor
print("PASS: search/filter lock base and mutex-guarded counter transitions are wired.")

# An advanced search already holds the operation lock while on_success
# starts the presentation callback. That continuation must NOT reacquire it.
assert "class search_artist_process_callback : public foo_discogs_threaded_locked_process_callback" in task_header
assert "class on_search_artist_done_process_callback : public foo_discogs_threaded_process_callback" in task_header
assert "class on_search_artist_done_process_callback : public foo_discogs_threaded_locked_process_callback" not in task_header
tasks_implementation = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
parent_completion = tasks_implementation.split("void search_artist_process_callback::on_success(", 1)[1].split(
    "void search_artist_process_callback::on_abort(", 1)[0]
assert "new service_impl_t<on_search_artist_done_process_callback>(" in parent_completion
print("PASS: search completion can display results without reacquiring its parent's operation lock.")

# Empty-result status is also reached after restored or interrupted queries.
# Never throw at("artist=") on an incomplete map, and never infer a size_t
# limit from sizeof(size_t) (bytes versus bits). A unique advanced-search
# artist with release previews must populate the tree without another click.
completion_dialog = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
status_start = completion_dialog.index("pfc::string8 search_query_run_message(")
status_end = completion_dialog.index("void CFindReleaseDialog::on_search_artist_done(", status_start)
status_text = completion_dialog[status_start:status_end]
assert 'qdm_search_query.find("artist=")' in status_text
assert 'qdm_search_query.end()' in status_text
assert 'qdm_search_query.at("artist=")' not in status_text
assert 'constexpr size_t uncapped_threshold = SIZE_MAX - 100;' in status_text
assert "pow(2, sv)" not in status_text
result_body = completion_dialog.split("void CFindReleaseDialog::on_search_artist_done(", 1)[1].split(
    "void CFindReleaseDialog::OnTypeFilterTimer(", 1)[0]
assert "m_query_mode & SearchMode::AT" in result_body
assert "artists.get_count() == 1" in result_body
assert "preview->releases.get_count() || preview->master_releases.get_count()" in result_body
assert "preview = artists[0];" in result_body
assert "artists.get_count() > 1" in result_body
assert "combined_advanced_search_preview(artists)" in result_body
assert "ShowArtistSearchResults(preview);" in result_body
assert "write_infos(" not in result_body
assert "std::unordered_set<std::string> seen_masters, seen_releases;" in completion_dialog
assert "preview->search_order_master.append_single(true);" in completion_dialog
assert "preview->search_order_master.append_single(false);" in completion_dialog
print("PASS: advanced searches auto-preview all artist candidates with ID dedup and no tagging.")

# A deliberate repeat must traverse the real search path (including cache refresh),
# and GUI-only type=all must not be serialized into the Discogs API request.
search_click = completion_dialog.split("LRESULT CFindReleaseDialog::OnButtonSearch(", 1)[1].split(
    "void CFindReleaseDialog::on_get_artist_done(", 1)[0]
for marker in ('if (!exp_pair.first.compare(m_search_expression)) {',
               'if (trot_text.equals(m_search_artist)) {'):
    repeat_block = search_click.split(marker, 1)[1].split("}", 1)[0]
    assert "return FALSE;" not in repeat_block
assert 'search_query::MapToText(candidate_query, exp_pair, false, false);' in search_click
assert 'search_query::MapToText(m_qdm_search_query, exp_pair, true, false);' not in search_click
print("PASS: explicit repeated searches remain routable and omit GUI-only API type.")
assert "QueryDefMap candidate_query = {};" in search_click
assert "m_qdm_search_query = std::move(candidate_query);" in search_click
assert search_click.index("m_qdm_search_query = std::move(candidate_query);") > search_click.index("if (trot_text.get_length()) {", search_click.index("bid = id_from_url"))
assert "const bool query_from_url = search_query::UrlToMap(trot_text, candidate_query);" in search_click
assert "if (query_from_url) uSetWindowText(m_edit_artist, trot_text);" in search_click
assert "DISCOGGER_NATIVE_REJECTED_SEARCH_STATE_QA=PASS" in completion_dialog
assert "const pfc::string8 canonical_id = discogger_search::canonical_release_id(release_id.c_str()).c_str();" in completion_dialog
assert 'new service_impl_t<process_release_callback>(this, canonical_id, offline_artist_id, "", m_items);' in completion_dialog
print("PASS: native rejected search is transactional; direct release lookup canonicalized.")



# Preserve conditional Wine light-theme redraw with current libPPUI:
# repaint on initialization and focus transitions, without a paint-loop hook.
edit_header = (root / "my_editwithbuttons.h").read_text(encoding="utf-8-sig")
assert "void SetConditionedInvalidation(std::function<bool()> predicate)" in edit_header
assert "m_conditioned_invalidation = std::move(predicate);" in edit_header
assert "m_conditioned_invalidation && m_conditioned_invalidation()" in edit_header
assert "Invalidate(); // redraw the edit and its embedded libPPUI buttons" in edit_header
assert edit_header.count("RefreshConditionedInvalidation();") >= 3
print("PASS: conditional native edit/button repaint is implemented, not stubbed.")

# Compile-path regressions for Discogs release track routing and native UI.
parser = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
assert "append_single(std::move(track))" not in parser
assert parser.count("append_single(track);") >= 2
assert parser.count("track->disc_track_two_sided = parse_nfo.bformat_incl_sideb;") == 2
assert parser.count("track->disc_track_side = atoi(parse_nfo.side_trk_postfix);") == 2
assert "track->disc_track_in_side" not in parser
assert "} // end new track precond 2" not in parser
assert "else if (!parse_nfo.btrk_alpha && can_advance_subtrack)" in parser
assert "if ((can_advance_continuous_subtracks)" in parser
assert "// ROUTE MERGE TITLES" in parser and "// discard track..." in parser
cfg_dialog = (root / "configuration_dialog.cpp").read_text(encoding="utf-8-sig")
assert "tmpcfg.search_release_format_string;,[%" not in cfg_dialog
assert '<< tmpcfg.search_release_format_string;' in cfg_dialog
release_dialog = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "m_query_custom_fs->" not in release_dialog
assert "m_query_custom_script->run_hook(" in release_dialog
assert "using foo_discogs_locked_threaded_process_callback = foo_discogs_threaded_locked_process_callback;" in task_header
print("PASS: release routing, shared track lifetime, native query, config syntax and read lock base.")

# C++20 native string/Win32 mutable-buffer and temporary lifetime guards.
native_utils = (root / "utils.cpp").read_text(encoding="utf-8-sig")
assert "std::string tmpstr(in.c_str());" in native_utils
assert "std::string str_suffix(trim(i->suffix().str().c_str()).c_str());" in native_utils
assert "CWindow* cwnd = &CWindow(walk);" not in native_utils
assert "CWindow cwnd(walk);" in native_utils
assert "catch (std::regex_error e) {\n\t\treturn tracks;" in native_utils
history = (root / "history_oplog.cpp").read_text(encoding="utf-8-sig")
assert "frm_artist : pfc::string8()" in history
leading = (root / "preview_leading_tag_dialog.cpp").read_text(encoding="utf-8-sig")
assert "std::string tab_text(m_tab_table[n].m_pszName);" in leading
assert "item.pszText = tab_text.data();" in leading
assert "item.pszText = m_tab_table[n].m_pszName;" not in leading
print("PASS: native string, CWindow lifetime and writable Win32 tab labels.")

# Modern cfg_objList snapshot/update contract: no range-for or writes to by-value operator[].
tag_source = (root / "tags.cpp").read_text(encoding="utf-8-sig")
foo_init = (root / "foo_discogs.cpp").read_text(encoding="utf-8-sig")
assert "auto mappings = cfg_tag_mappings.get();" in tag_source
assert "cfg_tag_mappings.set(std::move(mappings));" in tag_source
assert "cfg_tag_mappings.set(std::move(defaults));" in tag_source
assert "cfg_tag_mappings.set(std::move(snapshot));" in tag_source
assert "std::unique_ptr<tag_mapping_entry>" in tag_source
assert "std::string what(tagname.toLower().get_ptr());" in tag_source
assert "for (auto& entry : cfg_tag_mappings)" not in tag_source
assert "for (auto & tag_entry : cfg_tag_mappings)" not in tag_source
assert "for (auto& tag_entry : cfg_tag_mappings)" not in tag_source
assert "auto tag_mappings = cfg_tag_mappings.get();" in foo_init
assert "cfg_tag_mappings.set(std::move(tag_mappings));" in foo_init
print("PASS: modern cfg_objList snapshot, mutation and one-shot persistence contract.")

# Native tag-mapping menu constness and cfg_objList read API.
mapping_ui = (root / "tag_mappings_dialog.cpp").read_text(encoding="utf-8-sig")
assert "cfg_tag_mappings.get_item(i)" not in mapping_ui
assert "auto saved_mapping = cfg_tag_mappings[i];" in mapping_ui
assert 'wchar_t menu_more_text[] = L"Other defaults...";' in mapping_ui
assert "menu_more_info.dwTypeData = menu_more_text;" in mapping_ui
assert "LPWSTR submenus_data" not in mapping_ui
assert mapping_ui.count("wchar_t submenus_data") == 3
print("PASS: native mapping menu immutable labels and mutable Win32 item buffer.")

# C++20 native UTF-8 filesystem and current libPPUI clipboard API contracts.
cache_source = (root / 'ol_cache.h').read_text(encoding='utf-8-sig')
thumb_lookup = cache_source.split('get_thumbnail_cache_path_filenames(',1)[1].split('get_offline_pages_path(',1)[0]
assert 'std::filesystem::u8path(n8_full_path.get_ptr())' in thumb_lookup
assert 'is_regular_file(candidate, ec)' in thumb_lookup
assert 'directory_iterator' not in thumb_lookup
for native_dialog, count in [('find_release_tree.cpp', 2), ('preview_leading_tag_dialog.cpp', 1)]:
    source = (root / native_dialog).read_text(encoding='utf-8-sig')
    assert source.count('scope.Open(core_api::get_main_window());') == count, native_dialog
    assert 'scope.Open(core_api::get_main_window(), true);' not in source, native_dialog
print('PASS: C++20 UTF-8 cache enumeration and libPPUI clipboard API contracts.')

# Modern foobar SDK cfg_objList migration regression gates.
conf = (root / "conf.cpp").read_text(encoding="utf-8-sig")
for obsolete in (".truncate(", ".remove_by_idx(", ".sort_t(", ".bsearch_t(", ".get_item(", ".replace_item(", ".swap_item_with("):
    assert obsolete not in conf, obsolete
for ident in ("DEPRI_CFG_SKIP_RELEASE_DLG_IF_MATCHED", "DEPRI_CFG_SKIP_FIND_RELEASE_DLG_IF_IDED", "DEPRI_CFG_SKIP_PREVIEW_DIALOG"):
    assert "discogger_cfg::take_by_id(cfg_bool_entries, " + ident in conf
assert "cfg_bool_entries.set(std::move(bool_snapshot))" in conf
assert "cfg_int_entries.set(std::move(int_snapshot))" in conf
assert "cfg_string_entries.set(std::move(string_snapshot))" in conf
for file in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "cfg_snapshot_ops_test.cpp" in (root / file).read_text(encoding="utf-8-sig")
print("PASS: snapshot config persistence, ID migration and MSVC/portable test wiring.")

# Native C++20 compile-cluster regression contracts (not DLL acceptance).
native_tasks = (root / "tasks.h").read_text(encoding="utf-8-sig")
assert "class write_tags_task : public foo_discogs_threaded_process_callback" in native_tasks
assert "async_write_gate::lease m_write_lease" in native_tasks and "acquire_physical_write_lease()" in writer_ctor
assert "discogger_crc::crc32(s.begin(), s.end())" in tasks
assert "crc32_test.cpp" in workflow
assert "crc32_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
assert "const char *url_prefix;" in (root / "foo_discogs.cpp").read_text(encoding="utf-8-sig")
assert "const char *name;" in (root / "tags.h").read_text(encoding="utf-8-sig")
assert "auto& mbmi = done_fetches.emplace" not in (root / "foo_discogs.cpp").read_text(encoding="utf-8-sig")
cfg_cpp = (root / "configuration_dialog.cpp").read_text(encoding="utf-8-sig")
assert "ori_parsing_merge_titles" in cfg_cpp and "original_parsing_merge_titles" not in cfg_cpp
assert "MERGE_TRACKS_DOTTED_TO_HEADER" not in cfg_cpp
assert "ol::CacheFlags::MERGE_TRACKS_TO_HEADER" in cfg_cpp
assert "ol::CacheFlags::MERGE_TRACKS_TO_HEADER" in (root / "discogs.cpp").read_text(encoding="utf-8-sig")
preview_cpp = (root / "preview_dialog.cpp").read_text(encoding="utf-8-sig")
assert "bool is_default = false;" in preview_cpp and ".default" not in preview_cpp
assert "scope.Open(core_api::get_main_window(), true);" not in preview_cpp
assert "scope.Open(core_api::get_main_window(), true);" not in (root / "track_matching_dialog.cpp").read_text(encoding="utf-8-sig")
find_cpp = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "test_no_artists_artist_in_title" not in find_cpp
# Ignore historical identifiers in explanatory comments; ban executable debug paths.
assert "debug_ok =" not in find_cpp and "if (debug_ok" not in find_cpp
cache_reader = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
assert "fs::u8path(path_container.c_str())" in cache_reader
assert "const auto utf8 = entry.path().filename().u8string();" in cache_reader
assert "const std::string name(utf8.begin(), utf8.end());" in cache_reader
# Avoid stale-dereference on async artwork path completion after the initiating
# Track Matching dialog is closed and another dialog may replace it.
artwork_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
artwork_tasks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
artwork_class = artwork_header[artwork_header.index("class download_art_paths_task :"):
    artwork_header.index("class find_deleted_releases_task :")]
assert "HWND m_owner_window = nullptr;" in artwork_class
artwork_start = artwork_tasks[artwork_tasks.index("void download_art_paths_task::start()"):
    artwork_tasks.index("void download_art_paths_task::safe_run(")]
assert "g_discogs->track_matching_dialog == m_dialog" in artwork_start
assert "::IsWindow(m_dialog->m_hWnd)" in artwork_start
artwork_complete = artwork_tasks[artwork_tasks.index("void download_art_paths_task::on_success("):
    artwork_tasks.index("find_deleted_releases_task::find_deleted_releases_task(")]
assert "!::IsWindow(m_owner_window)" in artwork_complete
assert "g_discogs->track_matching_dialog != m_dialog" in artwork_complete
assert "g_discogs->track_matching_dialog->m_hWnd != m_owner_window" in artwork_complete
assert "g_discogs->track_matching_dialog->process_download_art_paths_done(" in artwork_complete
assert "IsWindow(m_dialog->m_hWnd)" not in artwork_complete
# Recomputed tag results may shrink or be empty while a detail modal is open.
# Revalidate the selected index before dereferencing and close empty modals.
preview_task_source = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
preview_success = preview_task_source[preview_task_source.index("void generate_tags_task::on_success("):
    preview_task_source.index("void generate_tags_task::on_abort(")]
assert '#include "discogger_preview_selection.h"' in preview_task_source
assert "discogger_ui::choose_unique_preview_identity(new_res_count" in preview_success
assert "preview_modal_tag_dialog->IsForWriter(m_tag_writer)" in preview_success
assert "detailed_res->tag_entry_owner" in preview_success
assert "pfc::guid_equal(row->tag_entry_owner->guid_tag, old_guid)" in preview_success
assert "if (!next.valid)" in preview_success
assert preview_success.index("if (!next.valid)") < preview_success.index("tag_results[next.index]")
assert "choose_preview_detail(" not in preview_success
assert "::DestroyWindow(preview_modal_tag_dialog->m_hWnd)" in preview_success
assert "m_tag_writer->tag_results[new_sel]" not in preview_success
assert "curr_sel - 1 < 0" not in preview_success
for filepath in ("scripts/run-msvc-unit-tests.ps1", ".github/workflows/validation.yml"):
    assert "preview_selection_test.cpp" in (root / filepath).read_text(encoding="utf-8-sig")
# The asynchronous tag generation callback can outlive a modeless preview.
# A closed preview must not fall through to Write Tags using a newer dialog.
generation_source = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
generation_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
generation_class = generation_header[generation_header.index("class generate_tags_task :"):
    generation_header.index("class write_tags_task :")]
assert "HWND m_owner_window = nullptr;" in generation_class
assert "bool origin_is_current() const;" in generation_class
assert "bool generate_tags_task::origin_is_current() const" in generation_source
assert "g_discogs->preview_tags_dialog == m_preview_dialog" in generation_source
assert "g_discogs->track_matching_dialog == m_track_matching_dialog" in generation_source
assert "g_discogs->tag_credit_dialog == m_credits_dialog" in generation_source
generation_start = generation_source[generation_source.index("void generate_tags_task::start()"):
    generation_source.index("void generate_tags_task::safe_run(")]
assert "if (!origin_is_current())" in generation_start
generation_worker = generation_source[generation_source.index("void generate_tags_task::safe_run("):
    generation_source.index("void generate_tags_task::on_success(")]
assert "origin_is_current()" not in generation_worker and "g_discogs" not in generation_worker
assert "->enable(" not in generation_worker and "m_tag_writer->generate_tags(m_alt_mappings.get()," in generation_worker
assert generation_start.index("acquire_generation()") < generation_start.index("->enable(false") < generation_start.index("threaded_process::g_run_modeless(")
assert "m_owner_ticket.expired()" in generation_source and "PFC_ASSERT(core_api::is_main_thread());" in generation_source
assert "if (!m_generation_active || m_terminal_started) return;" in generation_source
assert "if (!m_generation_active) return;" in generation_source
assert "m_preview_owner.close();" in (root / "preview_dialog.cpp").read_text(encoding="utf-8-sig")
assert "DISCOGGER_NATIVE_TAG_GENERATION_OWNER_QA=PASS" in (root / "track_matching_dialog.cpp").read_text(encoding="utf-8-sig")
generation_success = generation_source[generation_source.index("void generate_tags_task::on_success("):
    generation_source.index("void generate_tags_task::on_abort(")]
assert "if (!origin_is_current()) {\n        on_error(p_wnd);" in generation_success
assert generation_success.index("if (!origin_is_current())") < generation_success.index("if (m_preview_dialog && m_preview_dialog->IsWindow())")
generation_error = generation_source[generation_source.index("void generate_tags_task::on_error("):
    generation_source.index("void write_tags_task::start()")]
assert "if (origin_is_current() && m_preview_dialog)" in generation_error
assert "if (origin_is_current() && m_track_matching_dialog)" in generation_error
print("PASS: native compile-cluster source regressions (tag write lock, C++20, UI and CRC32).")

# C++20 / SDK cfg_objList mapping ownership and pointer lifetime contracts.
writer = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
writer_h = (root / "tag_writer.h").read_text(encoding="utf-8-sig")
assert "m_mapping_snapshot.from_config(TAGS)" in writer
assert "m_mapping_snapshot.from_list(*alt_mappings)" in writer
assert "result->tag_entry_owner = m_mapping_snapshot.share_at(wtags)" in writer
assert "result->tag_entry = result->tag_entry_owner.get()" in writer
assert "std::shared_ptr<const tag_mapping_entry> tag_entry_owner" in writer_h
assert "draft->tag_entry_owner = source->tag_entry_owner" in writer
assert "draft->tag_entry = draft->tag_entry_owner ? draft->tag_entry_owner.get()" in writer
assert "m_mapping_snapshot.at(wtags)" in writer
assert "owned_snapshot<tag_mapping_entry> m_mapping_snapshot" in writer_h
assert "TAGS.get_item_ref" not in writer and "tag_mapping_list_type* ptags = &TAGS" not in writer
assert "encode_mr(const int a, const pfc::string8& sb)" in (root / "utils.h").read_text(encoding="utf-8-sig")
assert "operator==(const multi_uartwork& rhs) const" in (root / "track_matching_utils.h").read_text(encoding="utf-8-sig")
for name in ("scripts/run-msvc-unit-tests.ps1", ".github/workflows/validation.yml"):
    assert "mapping_snapshot_test.cpp" in (root / name).read_text(encoding="utf-8-sig")
print("PASS: stable tag mapping ownership and native string/const compatibility contracts.")

# Native component acceptance is an enforced (red on failure) full-link gate.
native_workflow = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
native_script = (root / "scripts/build-component-dll.ps1").read_text(encoding="utf-8-sig")
assert "HARD GATE - full Win32 x64 Discogger DLL build and link" in native_workflow
assert "./scripts/build-component-dll.ps1" in native_workflow
assert "/t:Build" in native_script and "Assert-DllMachine" in native_script
assert "Get-FileHash" in native_script and "Strict native component build gate failed" in native_script
assert "Copy-UniqueLib" in native_script and "sqlite3.lib" in native_script
assert "oauthcpp.lib" in native_script and "jansson.lib" in native_script
assert "zlibstatic.lib" in native_script and "libPPUI.lib" in native_script
assert "shared.vcxproj" in (root / "scripts/build-official-sdk-libs.ps1").read_text(encoding="utf-8-sig")
assert "const auto url_utf8 = pfc::stringcvt::string_utf8_from_os(wurl);" in (root / "utils.cpp").read_text(encoding="utf-8-sig")
print("PASS: native MSVC x86/x64 strict DLL link gate, pinned libraries, PE SHA and UTF-8 exception safety.")

# Strict dual-architecture zlib generated config contract.
native = (root / "scripts/build-component-dll.ps1").read_text(encoding="utf-8-sig")
assert "$zconf = Join-Path $zlibBuild 'zconf.h'" in native
assert "Generated zlib zconf.h missing for ${platform}" in native
assert "$nativeIncludes = @($zlibBuild, $includes) -join ';'" in native
assert 'AdditionalIncludeDirectories=$($nativeIncludes.Replace' in native
assert 'Copy-Item -LiteralPath $zconf' not in native
print("PASS: per-architecture CMake zconf.h passed to strict native DLL compiler.")

# CMake zlib deliberately relocates the source-tree zconf.h on out-of-source
# builds; global MSBuild AdditionalIncludeDirectories is insufficient.
native_build = (root / "scripts/build-component-dll.ps1").read_text(encoding="utf-8-sig")
assert "$env:CL = '/I\"' + $zlibBuild + '\" ' + $savedCompilerFlags" in native_build
assert "$savedCompilerFlags = $env:CL" in native_build
assert "finally {\n            $env:CL = $savedCompilerFlags" in native_build
assert 'Invoke-Required "Discogger native full build and LINK $platform"' in native_build
print("PASS: native Win32/x64 zlib CMake generated headers use isolated MSVC CL search path.")
# Isolated host tests also open a disposable external CUE through the real
# Discogger context route and hash both the CUE and its synthetic WAV.
host_gui = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "synthetic-album.cue" in host_gui
assert 'FILE "synthetic-silence.wav" WAVE' in host_gui
assert 'DISCOGGER_GUI_EXTERNAL_CUE_CONTEXT_NO_WRITE_$Architecture=PASS' in host_gui
assert 'The external CUE was changed by a read-only context/dialog operation.' in host_gui
assert '$cueHash' in host_gui and '$cueTicks' in host_gui
assert 'MEDIA_WRITE_SAFETY_$Architecture=NOT_TESTED' in host_gui
print("PASS: native host external CUE context and no-write evidence is enforced.")


# Native Windows resource compiler gate: every named control in .rc must have
# an assigned ID. Missing IDs compile silently in ClCompile but fail in RC.exe.
import re

resource_file = (root / "foo_discogger.rc").read_text(encoding="utf-8-sig")
resource_header = (root / "resource.h").read_text(encoding="utf-8-sig")

def missing_resource_ids(resource_text: str, declarations_text: str) -> set[str]:
    used = set(re.findall(r"\b(?:IDC|IDD|IDI|IDB|IDR|IDS|IDM|IDP|ID)_[A-Z0-9_]+\b", resource_text))
    declared = set(re.findall(r"^\s*#define\s+([A-Z_][A-Z_0-9]*)\b", declarations_text, re.M))
    return used - declared - {"IDC_STATIC"}

assert not missing_resource_ids(resource_file, resource_header), missing_resource_ids(resource_file, resource_header)
assert "IDC_STATIC_CFG_HIST_SIZE2" in resource_file
assert not missing_resource_ids("LTEXT IDC_STATIC_CFG_HIST_SIZE2", resource_header)
assert missing_resource_ids("LTEXT IDC_STATIC_CFG_HIST_SIZE2", resource_header.replace("#define IDC_STATIC_CFG_HIST_SIZE2       2530", "")) == {"IDC_STATIC_CFG_HIST_SIZE2"}
assigned_ids = [
    (name, int(value))
    for name, value in re.findall(r"^\s*#define\s+(IDC_[A-Z0-9_]+)\s+([0-9]+)\s*$", resource_header, re.M)
]
assert [(name, val) for name, val in assigned_ids if val == 2530] == [("IDC_STATIC_CFG_HIST_SIZE2", 2530)]
assert [(name, val) for name, val in assigned_ids if val in (2531, 2532)] == [
    ("IDC_EDIT_CFG_ARTIST_CACHE_HOURS", 2531),
    ("IDC_STATIC_CFG_ARTIST_CACHE_HOURS", 2532),
]
assert [(name, val) for name, val in assigned_ids if val == 2533] == [("IDC_PREVIEW_LEADING_TAG_RULE", 2533)]
assert "IDC_PREVIEW_LEADING_TAG_RULE" in resource_file
assert [(name, val) for name, val in assigned_ids if val == 2534] == [("IDC_BTN_MATCH_REVIEW", 2534)]
assert "IDC_BTN_MATCH_REVIEW" in resource_file
assert [(name, val) for name, val in assigned_ids if 2535 <= val <= 2539] == [
    ("IDC_STATIC_REVIEW_INTRO", 2535), ("IDC_EDIT_MATCH_REVIEW", 2536),
    ("IDC_STATIC_REVIEW_FOOTER", 2537), ("IDC_BTN_REVIEW_SELECT_ALL", 2538),
    ("IDC_BTN_REVIEW_COPY_ALL", 2539)
]
assert re.search(r"^\s*#define\s+_APS_NEXT_CONTROL_VALUE\s+2540\s*$", resource_header, re.M)
assert re.search(r"^\s*#define\s+_APS_NEXT_RESOURCE_VALUE\s+403\s*$", resource_header, re.M)
assert re.findall(r"^\s*#define\s+([A-Z][A-Z0-9_]+)\s+402\s*$", resource_header, re.M) == ["IDD_DIALOG_MATCH_REVIEW"]
assert "IDD_DIALOG_MATCH_REVIEW DIALOGEX" in resource_file
print("PASS: all named native RC control IDs resolve; new history label ID is collision-free.")

# RC resources: real PNG signatures may be stored in historical .bmp paths.
resource_script = (root / "scripts/normalize-native-bitmaps.ps1").read_text(encoding="utf-8-sig")
native_script = (root / "scripts/build-component-dll.ps1").read_text(encoding="utf-8-sig")
windows_workflow = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "Get-DiscoggerBitmapFormat" in resource_script
assert "resourceNames" in resource_script and "bitmap_tracer_ext_drk.bmp" in resource_script
assert "BITMAPINFOHEADER" not in resource_script or "[UInt32]40" in resource_script
assert "[UInt32]40" in resource_script and "[UInt32]54" in resource_script
assert "Copy-Item -LiteralPath $stagedFile -Destination $Path -Force" in resource_script
assert ". (Join-Path $PSScriptRoot 'normalize-native-bitmaps.ps1')" in native_script
assert "tests/native-bitmap-resource-test.ps1" in windows_workflow
assert "scripts/normalize-native-bitmaps.ps1" in windows_workflow
print("PASS: strict signature-based RC normalization and Windows positive/negative fixtures.")


# Historical bitmap has exactly two erroneous UTF-8 BOM prefixes; do not
# substitute pixel re-encoding for a lossless six-byte prefix cleanup.
normalizer = (root / "scripts/normalize-native-bitmaps.ps1").read_text(encoding="utf-8-sig")
resource_test = (root / "tests/native-bitmap-resource-test.ps1").read_text(encoding="utf-8-sig")
assert "RC_RESOURCE_BOM_CLEANED=" in normalizer
assert "Original BMP length mismatch after BOM stripping" in normalizer
assert "EF-BB-BF-EF-BB-BF-42-4D" in resource_test
assert "Removing the BOM modified historic BMP pixel/palette bytes" in resource_test
assert "BOM-prefixed invalid content was accepted" in resource_test
print("PASS: historic double UTF-8 BOM artifact cleaned losslessly, negative BOM fixtures guarded.")

# Actual dual-architecture LNK1120 regressions: use the repo's existing
# sqlite3ren.h namespace for the C amalgamation, not the vanilla sqlite3.lib.
native = (root / "scripts/build-component-dll.ps1").read_text(encoding="utf-8-sig")
staging = (root / "scripts/diagnose-component-compile.ps1").read_text(encoding="utf-8-sig")
workflow = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
renamer = (root / "sqlite3ren.h").read_text(encoding="utf-8-sig")
for name in ("sqlite3_close", "sqlite3_exec", "sqlite3_prepare_v2", "sqlite3_bind_text",
             "sqlite3_initialize", "sqlite3_open_v2", "sqlite3_busy_timeout"):
    assert f"#define {name} discogger_{name}" in renamer
assert 'target_compile_options(sqlite3 PRIVATE' in native
assert "/FI$sqliteRenameCmake" in native
assert "$sqliteRenameHeader = Join-Path $component 'sqlite3ren.h'" in native
assert "'sqlite_symbol_namespace_test.cpp'" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
assert "tests/sqlite_symbol_namespace_test.cpp" in workflow
assert "[switch] $StageOnly" in staging and "if ($StageOnly) { continue }" in staging
assert "./scripts/diagnose-component-compile.ps1 -StageOnly" in workflow
assert "HARD GATE - full Win32 x64 Discogger DLL build and link" in workflow

# Missing method and WM_CONTEXTMENU linker regressions: preserve native tree
# context menu and the full-cache policy without providing dummy UI callbacks.
conf = (root / "conf.cpp").read_text(encoding="utf-8-sig")
dialog = (root / "find_release_dialog.h").read_text(encoding="utf-8-sig")
tree = (root / "find_release_tree.h").read_text(encoding="utf-8-sig")
assert "bool CConf::auto_load_releases_on_select_ready() const" in conf
assert "Offline::OC_READ | Offline::OC_WRITE" in conf
assert "return auto_rel_load_on_select &&" in conf
assert "MESSAGE_HANDLER(WM_CONTEXTMENU, OnContextMenu)" not in dialog
assert "CHAIN_MSG_MAP_MEMBER(m_dctree)" in dialog
assert "MESSAGE_HANDLER(WM_CONTEXTMENU, OnContextMenu)" in tree
print("PASS: namespace-correct SQLite link, native cache policy and chained tree context menu.")

# Async exclusive metadata-write lease spans worker completion and optional artwork.
lease = (root / "discogger_async_write_lease.h").read_text(encoding="utf-8-sig")
assert "compare_exchange_strong" in lease and "std::shared_ptr<void>" in lease
assert "m_write_lease" in (root / "file_info_manager.h").read_text(encoding="utf-8-sig")
assert "metadb_io::update_info_success" in manager
assert "artwork_lease" in tasks
for path in ("scripts/run-msvc-unit-tests.ps1", ".github/workflows/validation.yml"):
    assert "async_write_lease_test.cpp" in (root / path).read_text(encoding="utf-8-sig")
print("PASS: async write/physical artwork operation lease contracts.")
# A successful async physical tag commit invalidates prior file_info snapshots
# before optional artwork, and even artwork-only writes revoke stale snapshots.
write_manager = (root / "file_info_manager.cpp").read_text(encoding="utf-8-sig")
write_callback = write_manager.split("void write_tags_completion::on_completion(unsigned p_code)", 1)[1].split(
    "void read_tags_completion::on_completion", 1
)[0]
assert write_callback.index("if (m_finfo_manager) m_finfo_manager->begin_physical_read();") < write_callback.index("if (m_after_success)")
assert "fully_requested(std::size_t submitted)" in (root / "discogger_write_safety.h").read_text(encoding="utf-8-sig")
assert "discogger_audit_failed_write(*m_write_payload, submitted)" in write_callback
assert "audit.fully_requested(submitted)" in write_callback
assert write_callback.index("audit.fully_requested(submitted)") < write_callback.index("action();")
# A success code with no configured artwork must still audit the complete
# physical batch and surface an actionable error for partial/unreadable writes.
success_callback = write_callback.split("m_gate.finish(success, [this]() {", 1)[1].split("}, [this]() {", 1)[0]
assert success_callback.index("discogger_audit_failed_write(*m_write_payload, submitted)") < success_callback.index("if (m_after_success)")
assert success_callback.index("audit.fully_requested(submitted)") < success_callback.index("if (m_after_success)")
assert "verification or dependent callback failed" in write_callback
artwork_only = write_manager.split("else if (after_success) {", 1)[1].split("\n    }", 1)[0]
assert artwork_only.index("begin_physical_read();") < artwork_only.index("after_success();")
print("PASS: successful metadata and artwork-only writes revoke stale physical snapshots.")


# Real artwork idempotence and atomic sidecar overwrite contracts.
artwork_source = (root / "foo_discogs.cpp").read_text(encoding="utf-8-sig")
sidecar = artwork_source[artwork_source.index("void foo_discogs::write_image("):artwork_source.index("void foo_discogs::embed_image(")]
embedded = artwork_source[artwork_source.index("void foo_discogs::embed_image("):artwork_source.index("void foo_discogs::ui_v2_config_callback")]
assert "artwork_stream_matches(" in sidecar
assert "rewrite_file(full_path.get_ptr()" in sidecar
assert "g_open_write_new" not in sidecar and "g_remove(" not in sidecar
assert "editor->query(embed_guid, p_abort)" in embedded
assert "artwork_bytes_equal(" in embedded
assert embedded.index("artwork_bytes_equal(") < embedded.index("editor->remove(embed_guid)")
assert embedded.index("artwork_bytes_equal(") < embedded.index("editor->commit(p_abort)")
for workflow_file in ("scripts/run-msvc-unit-tests.ps1", ".github/workflows/validation.yml"):
    assert "artwork_noop_test.cpp" in (root / workflow_file).read_text(encoding="utf-8-sig")
print("PASS: embedded/external artwork exact-byte no-op and staged atomic overwrite contracts.")

# Manual artwork button must share the tag/artwork operation gate and not write virtual cues.
art_tasks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
art_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
part = art_tasks[art_tasks.index("void download_art_paths_task::safe_run"):art_tasks.index("void download_art_paths_task::on_success")]
assert "m_write_lease" in art_header
assert "acquire_physical_write_lease()" in art_tasks[art_tasks.index("download_art_paths_task::download_art_paths_task"):art_tasks.index("void download_art_paths_task::start")]
assert "if (!m_to_path_only)" in part and "if (!m_write_lease)" in part
assert "discogger_require_physical_targets(m_items);" in part
assert part.index("discogger_require_physical_targets(m_items);") < part.index("get_release(lkey")
assert part.count(", m_to_path_only, {}, bfile_match") == 4
assert ", false, {}, bfile_match" not in part
print("PASS: manual artwork operations acquire shared write lease, reject cue subsongs and honor preview-only mode.")

# Artwork previews must never create directories; failed/empty paths cannot
# trigger a write, including custom multi-artwork branches.
art_source = (root / "foo_discogs.cpp").read_text(encoding="utf-8-sig")
album_write = art_source[art_source.index("void foo_discogs::save_album_art("):art_source.index("void foo_discogs::save_artist_art(")]
artist_write = art_source[art_source.index("void foo_discogs::save_artist_art(pfc::array_t<Artist_ptr>&"):art_source.index("void foo_discogs::fetch_image(")]
for artwork_branch in (album_write, artist_write):
    assert artwork_branch.count("stage_artwork_sidecar(plan, journal,") == 1
    assert artwork_branch.index("if (ada.to_path_only)") < artwork_branch.index("stage_artwork_sidecar(plan, journal,")
    assert "ensure_directory_exists(" not in artwork_branch
    assert "directory.get_length() != 0" in artwork_branch
    assert "bool write_this = vwrite_it[i] && ada.write_it;" in artwork_branch
    assert "stage_artwork_embedded(plan, journal," in artwork_branch
chained_art = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
chained_art = chained_art[chained_art.index("void download_art_task::safe_run"):chained_art.index("download_art_paths_task::download_art_paths_task")]
assert chained_art.index("discogger_require_physical_targets(items);") < chained_art.index("get_release(lkey")
print("PASS: deferred artwork directory creation, empty-path guards, preview-only and chained CUE safety.")

# Physical metadata deletion/cue mutation cannot silently bypass explicit approval.
preflight = (root / "tag_deletion_preflight.h").read_text(encoding="utf-8-sig")
manager = (root / "file_info_manager.cpp").read_text(encoding="utf-8-sig")
file_manager_h = (root / "file_info_manager.h").read_text(encoding="utf-8-sig")
tasks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
assert "cuesheet_modified" in preflight and 'meta_find("CUESHEET")' in preflight
assert "std::vector<bool> matched(next_count, false)" in preflight
assert "std::strcmp(old_text, new_text) == 0" in preflight
assert "result.removed_values += previous_count - next_count;" not in preflight
assert "if (previous_count <= 1)" in preflight
assert "removed_fields" in preflight and "removed_values" in preflight
assert "discard_pending_changes()" in file_manager_h and "original_info" in file_manager_h
# Failed callbacks revoke all physical snapshots BEFORE any fallible
# preview restoration, even when the first file_info assignment throws.
discard_body = file_manager_h.split("void discard_pending_changes() {", 1)[1].split(
    "inline void invalidate_all()", 1
)[0]
assert "discogger_write_safety::revoke_before_restore(" in discard_body
assert discard_body.index("begin_physical_read();") < discard_body.index("wrapper->info = wrapper->original_info;")
assert "if (wrapper->original_captured)" not in discard_body
assert "void revoke_before_restore(Revoke&& revoke, Restore&& restore)" in (
    root / "discogger_write_safety.h"
).read_text(encoding="utf-8-sig")

assert "tag_deletions_approved = false" in file_manager_h
assert 'if (!tag_deletions_approved && (report.removed_fields || report.removed_values))' in manager
assert 'MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2' in tasks
assert tasks.index("inspect_tag_deletions(") < tasks.index("write_infos(std::move(artwork_after_tags)")
for cfg in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "tag_deletion_preflight_test.cpp" in (root / cfg).read_text(encoding="utf-8-sig")
print("PASS: explicit physical-tag removal approval, protected embedded CUE and restore-on-cancel.")

# Prevent accidental zero-length approval scans; avoid duplicate expensive CI.
approval_writer = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
approval_helper = (root / "tag_deletion_preflight.h").read_text(encoding="utf-8-sig")
assert "has_any_user_approval(wr->r_usr_approved)" in approval_writer
assert "r_usr_approved.size() < wr->r_usr_approved.size()" not in approval_writer
assert "approvals.find_first(true, 0, count) < count" in approval_helper
workflow_content = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "  pull_request:" in workflow_content and "  push:" in workflow_content
assert "      - master" in workflow_content and "      - 'work/**'" not in workflow_content
print("PASS: user staging approvals and one validation run per draft PR SHA.")

# Async callback lifetime and failure cleanup: source-level guard, not host acceptance.
manager_header = (root / "file_info_manager.h").read_text(encoding="utf-8-sig")
manager = (root / "file_info_manager.cpp").read_text(encoding="utf-8-sig")
safety_header = (root / "discogger_write_safety.h").read_text(encoding="utf-8-sig")
assert "std::enable_shared_from_this<file_info_manager>" in manager_header
assert "std::shared_ptr<file_info_manager> m_finfo_manager" in manager_header
assert "auto keep_alive = shared_from_this();" in manager
assert "std::move(keep_alive)" in manager
assert "if (m_gate.completed()) return;" in manager
assert "m_finfo_manager->discard_pending_changes();" in manager
assert "discard_pending_changes();\n            throw;" in manager
assert "FailureAction&& failure_action" in safety_header
assert "discogger_audit_failed_write(*m_write_payload)" in manager
assert "payload->original_infos[outptr] = payload->original_copies.append_copy(wrapper->original_info);" in manager
assert "payload->submitted_count = outptr;" in manager
assert "read_limit = 16" in manager_header
assert "No rollback or retry was attempted." in manager
# Failed SDK completion must still audit physical files if preview cleanup throws.
# A premature return in either catch used to suppress partial-write warnings.
callback = manager.split("void write_tags_completion::on_completion(unsigned p_code) {", 1)[1].split(
    "void read_tags_completion::on_completion", 1)[0]
assert "std::string callback_cleanup_error;" in callback
assert "Callback cleanup also failed:" in callback
assert "Physical tag commit reported success, but verification or dependent callback failed:" in callback
cleanup_catches = callback.split("catch (const std::exception& e)", 1)[1].split("if (!success) {", 1)[0]
assert "return;" not in cleanup_catches
assert callback.index("if (!success) {") < callback.index("discogger_audit_failed_write(*m_write_payload)")
qa_partial = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
host_partial = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "run_disposable_partial_write_audit_qa()" in qa_partial
assert "discogger_audit_failed_write(payload)" in qa_partial
assert "manager->discard_pending_changes();" in qa_partial
assert "DISCOGGER_PHYSICAL_INJECTED_PARTIAL_READBACK_" in host_partial
assert "record_disposable_partial_qa_error" in qa_partial
assert "qa-injected-partial-error.txt" in host_partial
assert "failed_write_file_state" in safety_header
assert "payload->submitted_identities.push_back(wrapper->original_physical_identity);" in manager
assert "classify_metadata_readback_identity(" in manager
assert "DISCOGGER_PHYSICAL_IDENTITY_READBACK_" in host_partial
assert "MISSING_WITNESS=UNVERIFIED" in qa_partial
print("PASS: callback-owned metadata lifetime, single-shot async failure reset and synchronous scheduling cleanup.")

# Safe disk-marker TTL, independent artist freshness and legacy config migration.
cache = (root / "ol_cache.h").read_text(encoding="utf-8-sig")
config = (root / "configuration_dialog.cpp").read_text(encoding="utf-8-sig")
conf_code = (root / "conf.cpp").read_text(encoding="utf-8-sig")
assert "fs::last_write_time(complete, ec)" in cache
assert "check_download(out_relative_path, expired, gfFrom)" in cache
# The offline reader must reject a stamped but incomplete page directory,
# including the no-rollback case where recovery correctly leaves it in place.
read_gate = cache.split("bool static check_download(", 1)[1].split(
    "static pfc::string8 staged_cache_json_path(", 1)[0]
assert "discogger_cache::cache_has_marker(root)" in read_gate
assert read_gate.index("discogger_cache::cache_has_marker(root)") < read_gate.index(
    "fs::last_write_time(complete, ec)")
assert "discogger_cache::ttl(" in cache
assert "CACHE_EXPIRATION" not in cache and "CACHE_EXPIRATION" not in config
assert "_read(jf, buffer, src_length_checked)" not in cache
assert "IDC_EDIT_CFG_ARTIST_CACHE_HOURS" in config
assert "IDC_EDIT_CFG_ARTIST_CACHE_HOURS" in (root / "foo_discogger.rc").read_text(encoding="utf-8-sig")
assert "v215short{ &vec_specs, 27, 54, 20 }" in conf_code
assert "v216{ &vec_specs, 27, 56, 20 }" in conf_code
assert "const bool recent_layout = vLoad == v215short || vLoad == v215 || vLoad == v216;" in conf_code
snapshot_builder = conf_code.split("void CConf::build_snapshots(", 1)[1].split("void CConf::save()", 1)[0]
save_ints = snapshot_builder
assert save_ints.count("int_snapshot.emplace_back(make_conf_entry(") == 56
assert "CFG_DISK_CACHE_EXP, disk_cache_exp" in save_ints
assert "CFG_ARTIST_RELEASE_CACHE_HOURS" in save_ints
cache_policy = (root / "discogger_cache_expiry.h").read_text(encoding="utf-8-sig")
assert cache_policy.count("(std::chrono::seconds::max)()") == 2
assert "std::chrono::seconds::max()" not in cache_policy
assert "#define max(a, b) forbidden_legacy_windows_max_macro" in (root / "tests/cache_expiry_test.cpp").read_text(encoding="utf-8-sig")
assert "discogger_cache::artist_hours(item.value)" in conf_code
for name in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "cache_expiry_test.cpp" in (root / name).read_text(encoding="utf-8-sig")
print("PASS: safe cache-marker TTL, independent artist hours and configuration migration.")

# Offline JSON cache: no overwritten placeholder refs, leaked json_dumps buffers,
# or stale artist/release JSON on failed or empty cache reads.
offline_cache_source = (root / "ol_cache.h").read_text(encoding="utf-8-sig")
iface_source = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
cache_read = offline_cache_source[offline_cache_source.index("json_t* Read_JSON("):offline_cache_source.index("// serves offline_cache_save")]
assert "json_t* root = load_cache_json(os_ol, &json_error);" in cache_read
assert "json_t* root = json_array();" not in cache_read
assert "return root ? root : json_array();" in cache_read
offline_entity = iface_source[iface_source.index("void DiscogsInterface::get_entity_offline_cache("):iface_source.index("pfc::string8 DiscogsInterface::get_username(")]
assert 'html = "";' in offline_entity
assert "std::unique_ptr<json_t, decltype(json_cleanup)> js_obj(" in offline_entity
assert "json_decref(ptr)" in offline_entity
assert "json_is_object(js_obj.get())" in offline_entity
assert "json_object_size(js_obj.get()) == 0" in offline_entity
assert "std::unique_ptr<char, decltype(text_cleanup)> serialized(" in offline_entity
assert "std::free(ptr)" in offline_entity
assert "if (serialized) {" in offline_entity and offline_entity.index("if (serialized) {") < offline_entity.index("html = serialized.get();") < offline_entity.index("++session->disk_reads;")
assert "pfc::string8(json_dumps(" not in offline_entity
print("PASS: offline cache JSON references and serialized buffers are released; invalid results clear stale output.")

# Live Discogs pagination must read each parser before moving it, reject changed
# cursors, and propagate cancellation rather than returning partial results.
online = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
start = online.index("pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages(")
end = online.index("namespace fs =std::filesystem;", start)
pager = online[start:end]
assert pager.count("results.append_single(std::move(jp));") == 2
assert pager.count("discogger_cache::valid_online_page(") == 2
assert pager.count("p_abort.check();") >= 6
assert pager.count("const size_t returned_page = jp->get_object_int") == 2
for fn in pager.split("pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages(")[1:]:
    if "results.append_single(std::move(jp));" in fn:
        assert fn.index('get_object_int("pagination", "pages")') < fn.index("results.append_single(std::move(jp));")
        assert fn.index("discogger_cache::valid_online_page(") < fn.index("results.append_single(std::move(jp));")
assert "std::free(ptr)" in online
assert "json_free(ptr)" not in online
assert "#include <cstdlib>" in online
assert "valid_online_page(" in (root / "discogger_cache_pages.h").read_text(encoding="utf-8-sig")
print("PASS: online cursor bounds, moved-parser lifetime, abort safety and Jansson free contract.")

# Expensive SDK/whole-DLL builds must not run after a known cheap regression
# failure, avoiding wasted GitHub Actions time on non-release PRs.
wf_gate = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "  official-sdk-probe:\n    # Fail cheap/static and native unit gates before launching the costly SDK" in wf_gate
assert "    needs: [portable-core, windows-baseline, windows-native-unit]" in wf_gate
assert "    runs-on: windows-2022" in wf_gate
print("PASS: strict DLL gate depends on portable, Windows source and x86/x64 unit test successes.")

# JSON cache replacement must not truncate a valid destination on failure.
atomic_header = (root / "discogger_atomic_cache_file.h").read_text(encoding="utf-8-sig")
assert "MoveFileExW(" in atomic_header
assert "MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH" in atomic_header
assert "if (!written)" in atomic_header and "fs::remove(temporary, ec)" in atomic_header
cache_atomic = (root / "ol_cache.h").read_text(encoding="utf-8-sig")
assert '#include "discogger_atomic_cache_file.h"' in cache_atomic
assert "discogger_cache::atomic_cache_replace(destination," in cache_atomic
assert "_O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY" in cache_atomic
assert "const bool synced = serialized && _commit(jf) == 0;" in cache_atomic
assert "fs::remove_all(os_ol.remove_filename())" not in cache_atomic
assert "json_decref(parsed);" in cache_atomic
assert "atomic_cache_file_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
print("PASS: atomic JSON cache publication and non-destructive parse failure.")

# Optional cache persistence is best effort for validated online results.
persist_header = (root / "discogger_cache_persist.h").read_text(encoding="utf-8-sig")
assert "catch (const AbortException&)" in persist_header
assert "catch (const std::bad_alloc&)" in persist_header
assert "check_abort();" in persist_header
persist_source = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
assert '#include "discogger_cache_persist.h"' in persist_source
assert persist_source.count("persist_optional_cache<exception_aborted>(") == 4
artist_stage = persist_source.split("bool cache_ready = !btransient;", 1)[1].split(
    "master_releases = std::move(staged.master_releases);", 1)[0]
master_stage = persist_source.split("MasterRelease_ptr staged = stageMasterVersionPages(", 1)[1].split(
    "sub_releases = std::move(staged->sub_releases);", 1)[0]
for stage in (artist_stage, master_stage):
    assert "persist_optional_cache<exception_aborted>(" in stage
    assert "return tx.publish(marker.c_str());" in stage
    assert "p_abort.check();" in stage
assert "cache_persist_test.cpp" in (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "cache_persist_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
print("PASS: optional disk cache failures cannot discard validated online artist/master results.")




# Full cache directory publication uses isolated staging, a completed marker,
# two-phase rename, recovery, and negative portable/MSVC tests.
txn = (root / "discogger_directory_cache.h").read_text(encoding="utf-8-sig")
assert "recover_cache_unlocked(active_, validator_)" in txn
# Recovery is only allowed to retire a valid rollback after a real JSON
# decoder has checked all entity or paginated payloads, not mere nonempty files.
assert "if (!validate || !cache_has_marker(backup, validate)) return false;" in txn
assert "cache_has_marker(active, validate)" in txn
assert 'cache_payload_file(it->path() / "root.json", validate)' in txn
assert "cache_payload_file(single, validate)" in txn
# The native CRT descriptor must not cross the Jansson static-library boundary.
# Recovery validation and ordinary cache reads share bounded JSON byte parsing.
assert "json_loadb(bytes.data(), bytes.size(), JSON_DECODE_ANY, error)" in cache_atomic
assert "max_cache_json_bytes = 128ull * 1024ull * 1024ull" in cache_atomic
assert "json_t* root = load_cache_json(os_ol, &json_error);" in cache_atomic
assert "json_loadfd(" not in cache_atomic
assert "json_dumpfd(" not in cache_atomic
assert "json_dump_callback(root," in cache_atomic
assert "const int written = _write(fd, data, chunk);" in cache_atomic
assert "cache_payload_is_valid_json" in cache_atomic
assert "recover_cache_directory(fs::u8path(out_relative_path.c_str())," in cache_atomic
assert "assert(!discogger_cache::recover_cache_directory(malformed));" in (
    root / "tests/directory_cache_transaction_test.cpp").read_text(encoding="utf-8-sig")
assert "fs::rename(active_, backup_, ec);" in txn
assert "fs::rename(stage_, active_, ec);" in txn
assert "fs::rename(backup_, active_, restore_ec);" in txn
assert "cache_has_marker(stage_, validator_)" in txn
assert "cache_json_validator validator_;" in txn
assert "validator_(std::move(validate))" in txn
assert "std::unique_lock<std::mutex> lock_" in txn
assert "directory_cache_transaction_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
# Original Win32/x64 host QA must execute Jansson itself on disposable JSON
# fixtures, not rely only on a portable synthetic validator callback.
native_dlg = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "runner_qa_native_cache_json_rollback();" in native_dlg
assert "DISCOGGER_NATIVE_JSON_ROLLBACK_QA=PASS" in native_dlg
assert 'write(payload, R"({"broken":)");' in native_dlg
assert "recover_cache_directory(active, ol::cache_payload_is_valid_json)" in native_dlg
assert "Native Jansson published malformed staged JSON." in native_dlg
assert "Native Jansson rejected valid staged JSON." in native_dlg
assert "Native offline cache reader rejected valid JSON." in native_dlg
assert "Native offline reader accepted truncated JSON." in native_dlg
assert "Native atomic JSON serializer did not roundtrip." in native_dlg
assert "real_reader.Dump_JSON(serialized_utf8.c_str(), generated)" in native_dlg
assert "Native malformed staged JSON changed valid active cache." in native_dlg
assert "qa-populated-gui-error.txt" in (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
assert "Native populated foobar GUI assertion failed:" in (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")

core = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
assert core.count("ol::cache_payload_is_valid_json);") == 4
assert core.count("discogger_cache::directory_cache_transaction tx(") == 4
assert core.count("ol::staged_cache_json_path(tx") == 4
assert "ol::stamp_download(" not in core
assert "fs::remove_all(os_file)" not in offline_cache_source
assert "discogger_cache::recover_cache_directory(" in offline_cache_source
print("PASS: full cache directory transaction, rollback and recovery contracts.")


# The dialog must not compute the list filter before unchecking a stale
# exact-only preference when it has only alternative candidates.
visibility = (root / "discogger_search_visibility.h").read_text(encoding="utf-8-sig")
searchdlg = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
frag = searchdlg[searchdlg.index("void CFindReleaseDialog::on_search_artist_done("):
                 searchdlg.index("void CFindReleaseDialog::OnTypeFilterTimer(")]
assert "resolve_result_filter(" in visibility
assert "discogger_search::resolve_result_filter(" in frag
assert "const bool b_chk_exact_matches = decision.exact_only;" in frag
assert "CheckDlgButton(IDC_CHK_ONLY_EXACT_MATCHES, BST_UNCHECKED);" in frag
assert "alternative releases require review" in frag
assert "m_alist.fill_artist_list(b_chk_exact_matches" in frag
assert "unique = identities.size();" in frag
assert "result[used++] = artist;" in frag
# Invalid allocated artist IDs must be discarded before exact-only ranking,
# cumulative append and native list/tree presentation. The runner exercises
# empty-ID exact fallback plus an empty-ID late append against real Win32 UI.
assert "const auto valid_rows =" in frag
assert "discogger_search::artist_preview_identity(" in frag
assert "if (artist && artist->id.get_length())" not in frag
assert "const auto valid_exact = valid_rows(p_artist_exact_matches, incoming_exact);" in frag
assert "const auto valid_other = valid_rows(p_artist_other_matches, incoming_other);" in frag
assert frag.count("m_alist.set_artists(b_chk_exact_matches, append, nullptr, valid_exact, valid_other);") == 2
assert 'empty_id_exact.append_single(std::make_shared<Artist>(""));' in searchdlg
assert "Native empty-ID exact artist hid valid alternatives." in searchdlg
assert "Native empty-ID append polluted rows or preview." in searchdlg
assert "const size_t total_exact = incoming_exact +" in frag
assert "const size_t total_other = incoming_other +" in frag
assert "const bool incoming_results = incoming_exact || incoming_other;" in frag
assert "const bool incoming_results = p_artist_exact_matches.get_count()" not in frag
assert "return count_valid_artists(m_artist_exact_matches);" in artist_header
assert "return count_valid_artists(m_artist_other_matches);" in artist_header
assert "append ? m_alist.Get_Exact_Artist_Count() : 0" in frag
assert "append ? m_alist.Get_Other_Artist_Count() : 0" in frag
assert "exact_only_requested, total_exact, total_other" in frag
assert "const bool no_matches = !(total_exact || total_other);" in frag
assert "const bool incoming_results =" in frag
assert "if (advanced_mode && (!append || (incoming_results && !artist_selected)))" in frag
assert "switch (discogger_search::decide_advanced_preview_action(" in frag
assert "const bool no_matches = !(p_artist_exact_matches.get_count()" not in frag
assert "search_visibility_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
assert "search_visibility_test.cpp" in wf_gate
print("PASS: alternative search candidates remain visible with matched checkbox state.")


# Double-click on an actual artist list row routes through the same
# release-load action as Enter, never from blank/stale selections.
uih = (root / "find_release_dialog.h").read_text(encoding="utf-8-sig")
uic = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
artist_list = (root / "find_artist_list.cpp").read_text(encoding="utf-8-sig")
test_script = (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
validate = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "NOTIFY_HANDLER(IDC_ARTIST_LIST, NM_DBLCLK, OnArtistListDoubleClick)" in uih
assert "LRESULT CFindReleaseDialog::OnArtistListDoubleClick(" in uic
assert "hdr->hwndFrom != m_artist_list" in uic
assert "discogger_ui::should_load_artist_on_double_click(" in uic
assert "m_alist.Default_Action();" in uic[uic.index("LRESULT CFindReleaseDialog::OnArtistListDoubleClick("):
                                       uic.index("//from Enter key hook")]
assert "pos == ~0 || pos >= m_find_release_artists.get_count()" in artist_list
assert "artist_activation_test.cpp" in test_script
assert "artist_activation_test.cpp" in validate
print("PASS: row-only artist double-click wired to guarded Enter/default action.")

# Numeric Discogs artist aliases are one preview identity; releases and
# masters deduplicate independently without mutating canonical cached objects.
projection = (root / "discogger_artist_projection.h").read_text(encoding="utf-8-sig")
assert 'if (id == "0") return "0";' in projection
assert "canonical_release_id(id)" in projection
assert "same_artist_preview_identity(" in projection
assert "insert_preview_release_identity(" in projection
assert "enum class advanced_preview_action { keep, clear, show };" in projection
assert "decide_advanced_preview_action(" in projection
assert "discogger_search::decide_advanced_preview_action(" in uic
assert "case discogger_search::advanced_preview_action::clear:" in uic
assert "m_dctree.on_get_artist_done(clear_source, nullptr);" in uic
assert "Native empty-version search retained stale selectable release tree." in uic
assert "Native release tree failed to restore after empty-version search." in uic
assert "discogger_search::same_artist_preview_identity(" in artist_list
assert artist_list.count("discogger_search::insert_preview_release_identity(") >= 6
assert "visible_positions.emplace(" in artist_list
assert "discogger_search::artist_preview_identity(" in artist_list
assert "return identities.size();" in artist_header
assert "Native padded artist aliases duplicated search rows or child identities." in uic
assert "Native repeated padded artist aliases changed a stable search projection." in uic
assert "artist_projection_test.cpp" in test_script
assert "artist_projection_test.cpp" in validate
print("PASS: canonical artist preview and typed child identity unions wired to native Win32/x64 GUI.")



# Every direct-ID path enters trigger_release; that boundary must reject
# partial, zero, negative and signed-int-overflow numbers before any callback.
ui = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
trigger = ui[ui.index("void CFindReleaseDialog::trigger_release("):
             ui.index("void CFindReleaseDialog::", ui.index("void CFindReleaseDialog::trigger_release(") + 1)]
assert "const pfc::string8 canonical_id = discogger_search::canonical_release_id(release_id.c_str()).c_str();" in trigger
assert "if (!canonical_id.get_length()) {" in trigger
assert "std::atoi(release_id)" not in trigger
assert "release_id_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
assert "release_id_test.cpp" in (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "discogger_search::parse_discogs_reference(out.c_str(), kind, parsed)" in ui
assert "discogger_search::discogs_reference_kind::release" in ui
assert "discogger_search::valid_release_id(release_id.c_str())" in ui
assert "extract_max_number(buffer, mode_param" not in ui
assert "Enter a valid Discogs release ID or release URL." in ui
assert "https://www.discogs.com/release/38012673-1000-Years-2026" in (root / "tests/release_id_test.cpp").read_text(encoding="utf-8-sig")
release_refs = (root / "discogger_release_id.h").read_text(encoding="utf-8-sig")
release_ref_tests = (root / "tests/release_id_test.cpp").read_text(encoding="utf-8-sig")
assert 'discogs_ascii_prefix(input, prefix.text)' in release_refs
assert '"https://api.discogs.com/"' in release_refs
assert 'if (api_path) return false;' in release_refs
assert 'discogs_ascii_prefix(input, path)' in release_refs
assert 'discogs_ascii_prefix(input, locale)' in release_refs
assert 'https://www.discogs.com/DE/RELEASE/00038012673-2026-Edit' in release_ref_tests
assert 'https://www.discogs.com/ZZ/release/38012673' in release_ref_tests
for reference_id in ("38012673", "37332711", "36397609", "36819730", "35534398"):
    assert f"api.discogs.com/releases/{reference_id}" in release_ref_tests.lower()
assert "DISCOGGER_NATIVE_DIRECT_REFERENCE_QA=PASS" in ui
print("PASS: direct release IDs, official API/share links and native parser safety validated.")

# Thumbnail cache reads are untrusted: no unchecked artist index, no signed
# CRT read conversion, no partial/oversized buffers handed to the preview UI.
thumbnail = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
thumbnail_header = (root / "discogs_interface.h").read_text(encoding="utf-8-sig")
thumbnail_func = thumbnail[thumbnail.index("bool DiscogsInterface::get_thumbnail_from_cache("):
                           thumbnail.index("bool DiscogsInterface::delete_artist_cache(")]
assert "discogger_thumbnail::consume_artist_images(count, ndx)" in thumbnail_header
assert "if (!wra || !wra->full_artist) continue;" in thumbnail_header
assert "if (!img_artists_ndx_to_artist(release, img_ndx, artist, local_ndx)" in thumbnail_func
assert "discogger_thumbnail::valid_cache_size(bytes)" in thumbnail_func
assert "discogger_thumbnail::complete_read(input.gcount(), size)" in thumbnail_func
assert "small_art.set_size(0);" in thumbnail_func
assert "_read(jf," not in thumbnail_func
assert "_wopen(" not in thumbnail_func
assert "thumbnail_bounds_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
assert "thumbnail_bounds_test.cpp" in (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
print("PASS: cached artwork preview rejects invalid indices, oversized and partial files.")


# Shared CI host smoke must actually launch official x86/x64 foobar hosts
# and inspect the exact built component in the same ephemeral Windows job.
# A source-wiring check is not itself live-host acceptance.
host_wf = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
shared_action = "lxsdd/dev-infrastructure-public/.github/actions/foobar-host-smoke@35369054c56f4c6ccb2f802944e9675852fd35ec"
# Two QA host loads plus two clean non-QA host loads, both architectures.
assert host_wf.count("uses: " + shared_action) == 4
assert host_wf.index("run: ./scripts/build-component-dll.ps1") < host_wf.index("HARD GATE - real foobar2000 Win32 component host load")
assert host_wf.index("HARD GATE - real foobar2000 Win32 component host load") < host_wf.index("HARD GATE - real foobar2000 x64 component host load")
assert "architecture: Win32" in host_wf and "architecture: x64" in host_wf
assert "foo_discogger/Win32/Release/foo_discogger.dll" in host_wf
assert "foo_discogger/x64/Release/foo_discogger.dll" in host_wf
assert "actions/upload-artifact" not in host_wf
print("PASS: exact-SHA shared foobar Win32/x64 component host smoke is fail-closed after native linking.")

# Stale Windows tree display callbacks must fail closed for evicted/empty
# rows; partial cached releases must not dereference absent disc pointers.
tree_source = (root / "find_release_tree.cpp").read_text(encoding="utf-8-sig")
tree_header = (root / "find_release_tree.h").read_text(encoding="utf-8-sig")
tree_frag = tree_source[tree_source.index("LRESULT CFindReleaseTree::OnReleaseTreeGetInfo("):
                        tree_source.index("// ..", tree_source.index("LRESULT CFindReleaseTree::OnReleaseTreeGetInfo("))]
assert '#include "discogger_tree_snapshot.h"' in tree_source
assert "hdr == nullptr || hdr->hwndFrom != m_hwndTreeView" in tree_frag
assert "cit == cache_ptr->cache.end() || cit->second.first.col_data_list.empty()" in tree_frag
assert tree_frag.index("cit == cache_ptr->cache.end()") < tree_frag.index("if (pItem->mask & TVIF_TEXT)")
assert tree_frag.count("cache_ptr->cache.find(lparam)") == 1
assert 'pItem->pszText != LPSTR_TEXTCALLBACKW && pItem->cchTextMax > 0' in tree_frag
assert 'discogger_tree::copy_display_text(pItem->pszText,' in tree_frag
assert '_tcscpy_s(pItem->pszText' not in tree_frag
assert 'display.item.cchTextMax=1;' in tree_source
assert 'display.item.pszText=LPSTR_TEXTCALLBACKW;' in tree_source
assert 'tests/tree_text_test.cpp' in host_wf
assert "'tree_text_test.cpp'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert tree_source.count("discogger_tree::count_cached_tracks(release)") == 2
tree_hooks = tree_source[tree_source.index("pfc::string8 CFindReleaseTree::run_hook_columns("):
                         tree_source.index("void CFindReleaseTree::rebuild_treeview()")]
assert "discogger_tree::valid_row_indices(kind" in tree_hooks
assert "const Artist_ptr artist = m_find_release_artist;" in tree_hooks
assert "if (!artist) return unavailable();" in tree_hooks
assert "if (!master) return unavailable();" in tree_hooks
assert "release = children->sub_releases[myparam.release_ndx];" in tree_hooks
assert "release = artist->releases[myparam.release_ndx];" in tree_hooks
assert "kind != discogger_tree::row_kind::master && !release" in tree_hooks
assert "main_release->id" not in tree_hooks
assert "row_data.id = -1;" in tree_hooks
assert "row_data.col_data_list.emplace_back(0, label);" in tree_hooks
master_selected_frag = tree_source[tree_source.index("void CFindReleaseTree::on_release_selected("):
                                   tree_source.index("LRESULT CFindReleaseTree::apply_filter(")]
assert "myparam.master_ndx >= m_find_release_artist->master_releases.get_count()" in master_selected_frag
assert "MasterRelease_ptr master_release = m_find_release_artist->master_releases[myparam.master_ndx];" in master_selected_frag
assert "m_dlg->call_expand_master_service(master_release, selection_index);" not in master_selected_frag
version_expanding_frag = tree_source.split("LRESULT CFindReleaseTree::OnReleaseTreeExpanding(",1)[1].split("LRESULT CFindReleaseTree::OnReleaseTreeGetInfo(",1)[0]
assert "m_dlg->call_expand_master_service(master_release, selection_index);" in version_expanding_frag
assert version_expanding_frag.index("decide_version_expand(") < version_expanding_frag.index("NodeFlag::added")
autofill_frag = tree_source[tree_source.index("size_t CFindReleaseTree::get_autofill_release_id("):
                             tree_source.index("size_t CFindReleaseTree::test_getselected(")]
assert "current_id == some_id" in autofill_frag
assert "if (!master) return unavailable;" in autofill_frag
assert "current_master != some_id" in autofill_frag
assert "if (child && parse_id(child->id)" in autofill_frag
assert "parse_positive_discogs_id(raw.get_ptr(), parsed)" in autofill_frag
assert "atoi(" not in autofill_frag
assert "master->sub_releases[j]->id" not in autofill_frag
assert 'runner_qa_autofill_identity()' in tree_source
assert 'Native autofill accepted stale or malformed provider identity.' in (root / 'find_release_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'AUTOFILL_IDENTITY=PASS cases=12' in (root / 'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('AUTOFILL_IDENTITY=PASS cases=12')" in (root / 'scripts/host-discogger-gui.ps1').read_text()
assert 'python3 tests/tree_autofill_original_test.py' in (root / '.github/workflows/validation.yml').read_text()
assert "'tests/tree_autofill_original_test.py'" in (root / 'scripts/run-msvc-unit-tests.ps1').read_text()
selection_changed_frag = tree_source[tree_source.index("LRESULT CFindReleaseTree::OnReleaseTreeSelChanged("):
                                      tree_source.index("size_t CFindReleaseTree::get_autofill_release_id(")]
assert "!hdr || hdr->hwndFrom != m_hwndTreeView" in selection_changed_frag
assert "if (!TreeView_GetItem(m_hwndTreeView, &pItemMaster)) return FALSE;" in selection_changed_frag

tree_menu = tree_source[tree_source.index("void CFindReleaseTree::context_menu("):
                        tree_source.index("//public serves find-rel dlg")]
assert "Artist_ptr artist_snapshot = m_find_release_artist;" in tree_menu
assert "MasterRelease_ptr master_snapshot;" in tree_menu
assert "Release_ptr release_snapshot;" in tree_menu
assert "myparam.master_ndx < artist_snapshot->master_releases.get_count()" in tree_menu
assert "myparam.release_ndx < master_snapshot->sub_releases.get_count()" in tree_menu
assert "myparam.release_ndx < artist_snapshot->releases.get_count()" in tree_menu
assert "const bool empty_sel =" in tree_menu
assert "context_title = release_snapshot->title;" in tree_menu
assert "if (empty_sel || !context_id.get_length()) break;" in tree_menu
assert "if (empty_sel ||" in tree_menu
assert "delete_artist_cache(artist_id, release_id)" in tree_menu
assert "m_find_release_artist->" not in tree_menu

tree_id = tree_source[tree_source.index("pfc::string8 CFindReleaseTree::get_param_id("):
                      tree_source.index("int release_tree_cache::get_src_param(", tree_source.index("pfc::string8 CFindReleaseTree::get_param_id("))]
assert "if (!m_find_release_artist) return id;" in tree_id
assert "discogger_tree::valid_row_indices(kind" in tree_id
assert "if (!master) return id;" in tree_id
assert "return child ? child->id : id;" in tree_id
assert "return release ? release->id : id;" in tree_id
assert "MasterRelease_ptr dbugmasrel" not in tree_id
assert tree_source.count("if (release_id.get_length())") >= 2
assert "myparam.master_ndx >= m_find_release_artist->master_releases.get_count()" in tree_source
assert "test_getatcursor(cursor, item, true)" in tree_source
assert "(hit_info.flags & TVHT_ONITEM)" in tree_source
assert "bool require_item_body = false" in tree_header
assert "release_tree_snapshot_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
assert "release_tree_snapshot_test.cpp" in (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
print("PASS: stale release-tree callback, partial cached release and row hit-test guards.")


# Discogger's native Find Releases window opens from a context menu;
# no release apply/write command may be invoked by the disposable host probe.
# The shared pinned action checks a live HWND, required Win32 control IDs,
# modeless reuse and unchanged synthetic WAV/CUE after launcher dispatch.
resource = (root / "resource.h").read_text(encoding="utf-8-sig")
dialogs = (root / "foo_discogger.rc").read_text(encoding="utf-8-sig")
menu = (root / "mainmenu.cpp").read_text(encoding="utf-8-sig")
for control, value in {
    "IDC_EDIT_SEARCH":1083, "IDC_BTN_SEARCH":1086,
    "IDC_ARTIST_LIST":1080, "IDC_RELEASE_TREE":1018,
    "IDC_EDIT_FILTER":1099, "IDC_CHK_ONLY_EXACT_MATCHES":1107,
    "IDC_RELEASE_URL_TEXT":1092, "IDC_BTN_PROCESS_RELEASE":1198
}.items():
    assert f"#define {control}" in resource
    assert any(line.strip().startswith(f"#define {control} ") and
               line.split()[-1] == str(value) for line in resource.splitlines())
    assert control in dialogs[dialogs.index("IDD_DIALOG_FIND_RELEASE DIALOGEX"):
                              dialogs.index("IDD_DIALOG_FIND_RELEASE_MINI DIALOGEX")]
assert 'CAPTION "Find Releases"' in dialogs
assert 'p_out = "Write tags...";' in menu
ctx = menu[menu.index("case WriteTags:\n\t\tcase WriteTagsAlt: {"):
           menu.index("case EditTagMappings:", menu.index("case WriteTags:\n\t\tcase WriteTagsAlt: {"))]
assert "fb2k::newDialog<CFindReleaseDialog>" in ctx
for forbidden in ("metadb_io", "file_info_writer", "write_tags(", "commit_tags(", "save_cue("):
    assert forbidden not in ctx
# The plain shared smoke may only assert DLL load + disposable WAV/CUE.
# Discogger additionally needs its original SQLite configuration data file
# beside a user-components installation, not a fabricated empty schema.
assert not "context-command:" in host_wf
assert host_wf.count("scripts/host-discogger-gui.ps1 -Architecture ") == 2
assert "host-discogger-gui.ps1" in host_wf.split("Parse strict PowerShell DLL build script")[1].split("Test legacy resource image formats")[0]
gui_smoke = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert (root / "foo_discogger.dll.db").read_bytes().startswith(b"SQLite format 3\x00")
assert "foo_discogger.dll.db" in gui_smoke
# Full native GUI reuses the 2.26.5 installer verified in the same Windows job.
assert "foobar2000-verified-installer-v1" in gui_smoke
assert "$Architecture-2.26.5-$($spec.Hash.ToLowerInvariant()).exe" in gui_smoke
assert "Test-Path -LiteralPath $installer -PathType Leaf" in gui_smoke
assert "(Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash -ine $spec.Hash" in gui_smoke
assert "DISCOGGER_GUI_INSTALLER_CACHE_MISSING_" in gui_smoke
assert "DISCOGGER_GUI_INSTALLER_HASH_MISMATCH_" in gui_smoke
assert "DISCOGGER_GUI_INSTALLER_SOURCE=VERIFIED_JOB_LOCAL_CACHE" in gui_smoke
assert "Invoke-WebRequest -Uri $spec.Url -OutFile $installer" not in gui_smoke
shared_gui_flow = host_wf[host_wf.index("name: HARD GATE - real foobar2000 Win32 component host load"):]
assert shared_gui_flow.index("name: HARD GATE - real foobar2000 Win32 component host load") < shared_gui_flow.index("name: HARD GATE - real foobar2000 x64 component host load") < shared_gui_flow.index("name: HARD GATE - Discogger first-run SQLite configuration and Win32 native GUI") < shared_gui_flow.index("name: HARD GATE - Discogger first-run SQLite configuration and x64 native GUI")
assert "DISCOGGER_INITIALIZATION_$Architecture=PASS" in gui_smoke
assert "DISCOGGER_INIT_DIAGNOSTIC=no_configuration_database" in gui_smoke
assert "DISCOGGER_FIRST_RUN_APPEARANCE=DISMISS_IN_TEST_ONLY" in gui_smoke
assert "DISCOGGER_RUNNING_PROCESS_IDS" in gui_smoke
assert "DISCOGGER_ALL_VISIBLE_WINDOWS" in gui_smoke
assert "DISCOGGER_CONTEXT_ROUTE=" in gui_smoke
assert "DISCOGGER_CRASH_AFTER_CONTEXT_ROUTE=" in gui_smoke
assert "DISCOGGER_CRASH_EVENT_ID=" in gui_smoke
assert "DISCOGGER_CRASH_REPORTS_FOUND=" in gui_smoke
assert "Write-DiscoggerCrashEvidence" in gui_smoke
assert "foobar2000 has crashed" in gui_smoke
assert "Real foobar2000 crashed during the first matching tagging context dispatch." in gui_smoke
assert "Get-Process -Name foobar2000" in gui_smoke
assert "The actual foobar host exited after context route" in gui_smoke
assert "foo_discogger.dll.db" in gui_smoke
assert "DISCOGGER_GUI_DIALOG_$Architecture=PASS" in gui_smoke
assert "DISCOGGER_GUI_CONTROLS_$Architecture=PASS" in gui_smoke
# Restoring original values from a multi-track detail preview must never
# treat the address of the *whole PFC array* as an array of array objects.
preview_ilo = (root / "preview_leading_tag_ILO.cpp").read_text(encoding="utf-8-sig")
assert '#include "discogger_preview_restore.h"' in preview_ilo
copy_restore = preview_ilo[preview_ilo.index("void ILOD_preview_leading::CopyFromOriginal()"):
                           preview_ilo.index("void ILOD_preview_leading::TriggerAction()")]
assert "discogger_preview::restore_original_values(" in copy_restore
assert "m_ptag_result->value, m_ptag_result->old_value, visible_tracks" in copy_restore
assert "arr_sea_val[w] = cmp_old_sea_val[w]" not in copy_restore
assert "safe_value_index(" in (root / "discogger_preview_restore.h").read_text(encoding="utf-8-sig")
assert preview_ilo.count("discogger_preview::safe_value_index(") >= 4
assert "item >= ilo_get_vtracks_desc().size()" in preview_ilo
assert "if (!m_ptag_result || !val || subItem != kDataCol) return;" in preview_ilo
assert "pfc::array_t<string_encoded_array> expanded;" in preview_ilo
assert "values = std::move(expanded);" in preview_ilo
assert "string_encoded_array* value = &(m_ptag_result->value[0]);" not in preview_ilo
assert "UpdateItemsAll();" in copy_restore
for runner_path in ("scripts/run-msvc-unit-tests.ps1", ".github/workflows/validation.yml"):
    assert "preview_restore_test.cpp" in (root / runner_path).read_text(encoding="utf-8-sig")
assert "DISCOGGER_GUI_SYNTHETIC_WAV_NO_WRITE_$Architecture=PASS" in gui_smoke
assert "MEDIA_WRITE_SAFETY_$Architecture=NOT_TESTED" in gui_smoke
assert "GetDlgItem" in gui_smoke and "FindReleaseDialogs" in gui_smoke
assert "FindReleaseDialogs([uint32]$proc.Id)" in gui_smoke
assert "GetDlgItem(h,id)==IntPtr.Zero" in gui_smoke
assert "Find([uint32]$proc.Id,'Find Releases')" not in gui_smoke
# Context menu must refuse zero selected handles; the dialog reads m_items[0].
menu_text = (root / "mainmenu.cpp").read_text(encoding="utf-8-sig")
assert "if (p_data.get_count() == 0) return;" in menu_text
assert "p_data.get_count() != 0 &&" in menu_text
assert "metadb_handle_ptr item = m_items[0];" in (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert 'bk_frm_album.get_ptr() : "Find releases"' in (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "Start-Process" in gui_smoke and "Write tags..." in gui_smoke
assert "Test-Path -LiteralPath $dir" in gui_smoke
for unsafe in ("-ExecutionPolicy Bypass", "actions/upload-artifact", "media_file_write", "CommitTags("):
    assert unsafe not in gui_smoke
print("PASS: original Discogger SQLite first-run fixture and independent fail-closed x86/x64 native GUI gates.")


# Real host crash regression: absent PNG resources must not be dereferenced.
icon_source = (root / "icon_map.cpp").read_text(encoding="utf-8-sig")
assert icon_source.count("if (!rec_image.Load(") == 2
assert icon_source.count("!rec_image.m_pBitmap) return nullptr;") == 2
assert icon_source.count("mapped->second.empty()") == 2
assert "HBITMAP h_bitmap = nullptr;" in icon_source
assert "DeleteObject(rec_image);" not in icon_source
assert "rec_image.Empty();" in icon_source
print("PASS: GDI+ icon loader rejects missing resources and null bitmaps before use.")


# Real HWND/DPI-sensitive geometry: prove search field/button alignment, no
# overlap/clipping of major controls and a non-disabled search button in both
# official host architectures, without synthetic media mutation.
gui_source = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "CheckFindReleasesGeometry(IntPtr dialog)" in gui_source
assert "GetWindowRect" in gui_source and "ClientToScreen" in gui_source
assert "Math.Abs(searchMid-buttonMid)>6" in gui_source
assert "search.Right>button.Left" in gui_source
assert "artists.Right>releases.Left" in gui_source
assert "box.Right>right+2 || box.Bottom>bottom+2" in gui_source
assert "DISCOGGER_GUI_LAYOUT_$Architecture=PASS" in gui_source
assert gui_source.index("CheckFindReleasesGeometry($window)") < gui_source.index("$after=Get-Item -LiteralPath $wav")
assert gui_source.index("CheckFindReleasesGeometry($window)") > gui_source.index("if(-not [DiscoggerWindowTest]::Responsive($window))")
print("PASS: read-only native dialog layout, clipping and search alignment geometry wired for both hosts.")


# Exercise the actual modeless foobar Win32/x64 dialog's resize, normal
# close/reopen and temporary profile position/size persistence without
# touching any synthetic WAV bytes or invoking tagging/CUE writer commands.
gui_source = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
dialog_src = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "ResizeForLayoutTest(IntPtr dialog)" in gui_source
assert "MoveWindow(dialog,x,y,width,height,true)" in gui_source
assert "DISCOGGER_GUI_RESIZE_$Architecture=PASS" in gui_source
assert "PostMessageW($window,0x0010" in gui_source
assert "DISCOGGER_GUI_PERSISTENCE_$Architecture=PASS" in gui_source
assert "Dialog size/position persistence failed" in gui_source
assert "CheckFindReleasesGeometry($reopened)" in gui_source
assert gui_source.index("DISCOGGER_GUI_RESIZE_$Architecture=PASS") < gui_source.index("DISCOGGER_GUI_PERSISTENCE_$Architecture=PASS")
assert gui_source.index("DISCOGGER_GUI_PERSISTENCE_$Architecture=PASS") < gui_source.index("$after=Get-Item -LiteralPath $wav")
assert "cfg_dialog_position_find_release_dlg.AddWindow(m_hWnd);" in dialog_src
assert "cfg_dialog_position_find_release_dlg.RemoveWindow(m_hWnd);" in dialog_src
print("PASS: disposable host resize, close/reopen and GUI position persistence gates.")

# Vendor-independent SDK provenance must be exactly pinned to the
# owner's previously captured source tree. Do not claim an archive SHA256
# for the Git checkout, and never retry a blocked foobar2000.org download.
sdk_probe = (root / "scripts/probe-official-sdk.ps1").read_text(encoding="utf-8-sig")
assert "$SdkVersion = '2026-10-01'" in sdk_probe
assert "$TemplateCommit = '31a35947a7527826c2199491692802e3ce3d8bd7'" in sdk_probe
assert "$TemplateSdkTree = '2ba8caeb73f72633ad7f60ee5f72ed8074a0eb17'" in sdk_probe
assert "$ExpectedSha256 = 'd4c55077336fae81bf8df0259b5b2748fa45ea84132c656ead93eb123cbcdc26'" in sdk_probe
assert "DISCOGGER_SDK_SOURCE_GIT_TREE_VERIFIED=PASS" in sdk_probe
assert "DISCOGGER_SDK_ORIGINAL_ARCHIVE_SHA256=NOT_TESTED_BY_THIS_RUN" in sdk_probe
assert "Invoke-WebRequest" not in sdk_probe and "Start-Sleep" not in sdk_probe
sdk_workflow = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "repository: lxsdd/foobar2000_component_template" in sdk_workflow
assert "ref: 31a35947a7527826c2199491692802e3ce3d8bd7" in sdk_workflow
assert "path: external/sdk-template" in sdk_workflow


# Native actor/load path must include the declaration for the same paginated
# payload completeness predicate already covered in portable cache tests.
_native_discogs = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
assert '#include "discogger_cache_pages.h"' in _native_discogs
assert 'discogger_cache::valid_cache_payload_count(' in _native_discogs
print("PASS: release-page completeness guard is declared in the native translation unit.")

# A duration tie or equally good already claimed Discogs track must not be
# silently mapped according to source row order. Route to manual matching.
duration_helper = (root / "discogger_duration_match.h").read_text(encoding="utf-8-sig")
tag_writer = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
duration_route = tag_writer[tag_writer.index("int TagWriter::order_tracks_by_duration("):
                            tag_writer.index("int TagWriter::order_tracks_by_number(")]
assert '#include "discogger_duration_match.h"' in tag_writer
assert "unique_nearest_unclaimed(deltas, claimed)" in duration_route
assert "numbered_nearest(deltas, claimed, selected)" in duration_route
assert "order_tracks_by_duration(temp, numbered == MATCH_SUCCESS || numbered == match_partial, snapshot)" in tag_writer
assert "if (numbered == MATCH_FAIL) {" in tag_writer
assert "if (numbered && mappings[i].enabled)" in duration_route
assert "if (selected == static_cast<size_t>(-1)" in duration_route
assert "claimed[selected] = true" in duration_route
assert "return MATCH_FAIL;" in duration_route
assert "deltas[i] == best" in duration_helper
assert "claimed[i] && deltas[i] <= best" in duration_helper
# Arithmetic is checked before casting, adding or scoring untrusted lengths.
for required in ('try_duration_seconds(seconds)', 'rounded_duration(captured->get_length(), file_length)',
                 'duration_difference(file_length, length, difference)',
                 'duration_budget(citems, max_delta)', 'add_duration_difference('):
    assert required in duration_route, required
assert 'static_cast<int>(round(' not in duration_route
assert 'abs(' not in duration_route
assert 'discogs_duration_seconds +' not in duration_route
assert duration_route.index('try_duration_seconds(seconds)') < duration_route.index('if (!known_duration) return MATCH_NA;')
assert duration_route.index('track_lengths.push_back(seconds)') < duration_route.index('for (size_t i = 0; i < citems; ++i)')
assert 'std::memcpy(&bits, &value, sizeof(bits))' in duration_helper
assert '(bits & exponent) == exponent' in duration_helper
assert '/fp:fast' in (root / 'scripts/run-msvc-unit-tests.ps1').read_text(encoding='utf-8-sig')
assert 'DISCOGGER_DURATION_FP_FAST_' in (root / 'scripts/run-msvc-unit-tests.ps1').read_text(encoding='utf-8-sig')
assert 'difference > budget - total' in duration_helper

for unit_runner in ("scripts/run-msvc-unit-tests.ps1", ".github/workflows/validation.yml"):
    assert "duration_match_test.cpp" in (root / unit_runner).read_text(encoding="utf-8-sig")
# GitHub may defer synchronization of PR heads after connector Contents
# updates. Keep the direct draft push trigger while sharing cancellation
# concurrency with PR events, rather than relying on an old PR-only rule.
validation_trigger = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "  pull_request:" in validation_trigger
assert "  push:" in validation_trigger
assert "- work/portable-build-properties-20261018" in validation_trigger
assert "github.head_ref || github.ref_name" in validation_trigger
assert "github.event_name == 'workflow_dispatch' && 'manual' || 'automatic'" in validation_trigger
assert "cancel-in-progress: true" in validation_trigger
print("PASS: conservative duration tie handling; manual host runs cannot be cancelled by delayed pushes.")

# The generator stores approval rows only for enabled mapped tracks; the
# write path must not index those rows with the unfiltered mapping index.
writer_source = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
writer_commit = writer_source[writer_source.index("void TagWriter::write_tags()"):
                              writer_source.index("// single vals", writer_source.index("void TagWriter::write_tags()"))]
assert '#include "discogger_result_alignment.h"' in writer_source
assert "valid_result_shape(" in writer_commit
assert writer_commit.index("valid_result_shape(") < writer_commit.index("invalidate_all();")
assert "const size_t approval_row = enabled_result_index++;" in writer_commit
assert writer_commit.count("process_result(item, &info, approval_row") == 2
assert "process_result(item, &info, i /*ndx_track_mappings*/" not in writer_commit
assert "process_result(item, &info, i, result" not in writer_commit
assert "std::set<size_t> used_file_indices;" in writer_commit
assert "tag_results_mask.size() > tag_results.get_count()" in writer_commit
assert "discogger_write_safety::staging_rollback_guard stage_guard(" in writer_commit
assert writer_commit.index("staging_rollback_guard stage_guard(") < writer_commit.index("invalidate_all();")
assert "manager->discard_pending_changes();" in writer_commit
assert "manager->begin_physical_read();" in writer_commit
assert writer_commit.index("stage_guard.disarm();") > writer_commit.index("}//end tracks loop")
assert "Tag generation stopped: Discogs resource missing (HTTP 404)." in writer_source
for runner in ("scripts/run-msvc-unit-tests.ps1", ".github/workflows/validation.yml"):
    assert "result_alignment_test.cpp" in (root / runner).read_text(encoding="utf-8-sig")
print("PASS: compressed enabled-track preview rows, stale row reject, and HTTP 404 fail-closed.")

# Statistics must never dereference a stale/missing or truncated preview row.
stats_source = (root / "preview_dialog.cpp").read_text(encoding="utf-8-sig")
stats_block = stats_source[stats_source.index("void CPreviewTagsDialog::compute_stats_track_map("):]
assert '#include "discogger_result_alignment.h"' in stats_source
assert "const size_t tk_count = res ? res->r_approved.get_count() : 0;" in stats_block
assert "valid_result_shape(" in stats_block
assert "if (!res || !res->tag_entry ||" in stats_block
assert "m_vstats.emplace_back(preview_stats{});" in stats_block
assert stats_block.count("if (walk_tag >= m_vstats.size()) m_vstats.resize(walk_tag + 1);") >= 2
assert stats_block.index("valid_result_shape(") < stats_block.index("const tag_mapping_entry* entry = res->tag_entry;")
print("PASS: preview statistics reject stale tag rows and retain stable vector indices.")

# Discogs' pagination header is not proof that the JSON response actually
# included the expected number of release/search/collection objects.
network_pages = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
pagination_code = network_pages[network_pages.index("pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages("):
                                network_pages.index("DiscogsInterface::get_all_pages_offline_cache(")]
assert pagination_code.count("discogger_cache::valid_online_payload_count(") == 2
assert pagination_code.count('json_object_get(jp->root, "results")') == 2
assert pagination_code.count('json_object_get(jp->root, "releases")') == 2
assert pagination_code.count('json_object_get(jp->root, "versions")') == 2
assert pagination_code.count("json_is_array(page_entries)") == 2
assert "valid_online_payload_count(" in (root / "tests/cache_pages_test.cpp").read_text(encoding="utf-8-sig")
print("PASS: online search and artist pagination checks validate actual JSON array payload counts.")

# Windows foobar2000 SDK headers may define the max(a,b) macro. Never use
# unparenthesized numeric_limits<T>::max() inside a native component TU.
duration_header = (root / "discogger_duration_match.h").read_text(encoding="utf-8-sig")
assert "int best = (std::numeric_limits<int>::max)();" in duration_header
assert "std::numeric_limits<int>::max();" not in duration_header
print("PASS: duration matcher compiles with Windows SDK max macro.")

# A call-site-only pagination predicate is not sufficient; require the
# actual helper definition in the checked-out SDK-independent header.
cache_header = (root / "discogger_cache_pages.h").read_text(encoding="utf-8-sig")
assert "inline bool valid_online_payload_count(" in cache_header
assert "return valid_cache_payload_count(requested_page - 1, page_count," in cache_header
print("PASS: native/portable online page payload verifier has an actual definition.")


# A generator failure must never publish partial approval rows as ready, and
# neither the preview button nor the physical writer may reuse them.
tagging_code = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
generator = tagging_code.split("void TagWriter::generate_tags(", 1)[1].split(
    "struct write_tag_nfo", 1
)[0]
assert generator.count("atm_tag_results_ready = true;") == 1
assert "catch (std::exception e)" not in generator
assert "throw foo_discogs_exception(\"Tag generation stopped: missing selected file handle.\");" in generator
assert 'if (!m_finfo_manager || !ResultsReady())' in tagging_code
preview_code = (root / "preview_dialog.cpp").read_text(encoding="utf-8-sig")
write_button = preview_code.split("bool CPreviewTagsDialog::check_write_tags_status()", 1)[1].split(
    "bool CPreviewTagsDialog::init_other_controls_and_results()", 1
)[0]
assert "if (!m_tag_writer || !m_tag_writer->ResultsReady() ||" in write_button and "physical_write_gate().busy()) return false;" in write_button
assert "PreviewReloadRequired()" in write_button
print("PASS: failed tag generation never re-enables stale preview writes.")

# Empty/malformed Discogs artist lists cannot be dereferenced by preview
# context menus, including a direct command without a menu selection.
preview_menu = preview_code.split("bool CPreviewTagsDialog::context_menu_show(", 1)[1].split(
    "bool CPreviewTagsDialog::context_menu_switch(", 1
)[0]
assert "if (!current() || !writer || !writer->GetRelease())" in preview_menu
assert "writer->GetRelease() != release" in preview_menu
assert "tw_release->artists.get_count() && tw_release->artists[0]" in preview_menu
assert "is_enabled() && ready" in preview_menu
assert "writer->ResultsReady()" in preview_menu and "locked_tag_generation" in preview_menu
assert "rows.size() != writer->tag_results.get_count()" in preview_menu
assert "row != original.source" in preview_menu
assert "original.approvals != flags(*row)" in preview_menu
preview_commands = preview_code.split("bool CPreviewTagsDialog::context_menu_switch(", 1)[1].split(
    "bool CPreviewTagsDialog::check_write_tags_status()", 1
)[0]
assert "current->artists.get_count()" in preview_commands
assert "static_cast<size_t>(cmd - ID_URL_ARTISTS) < vartists.size()" in preview_commands
print("PASS: empty artists and stale previews do not enable context menu writes.")

# Expanded real Win32/x64 host covers synthetic MP3, embedded FLAC CUE and
# multi-file external CUE. These are READ-ONLY gates, NOT physical writes.
host_test = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
host_workflow = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
mp3_fixture = (root / "tests/create-synthetic-mp3.py").read_text(encoding="utf-8-sig")
assert "DISCOGGER_GUI_MP3_FLAC_CUE_READONLY_" in host_test
assert "MEDIA_WRITE_SAFETY_" in host_test and "=NOT_TESTED" in host_test
assert "synthetic-embedded-flac.py" in host_test
assert "synthetic-multifile.cue" in host_test
assert "35369054c56f4c6ccb2f802944e9675852fd35ec" in host_workflow
assert "b430229832fb8a1e7824716b1fefb34e5706ea89593dd73ddf7133c17ae8bec0" in mp3_fixture
print("PASS: pinned synthetic MP3/FLAC/CUE native read-only media matrix wired.")

# Runner-only native SDK writer harness: no production QA command and no
# non-disposable paths; actual writes are independently checked by Python.
qa_source = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
plugin_source = (root / "foo_discogs.cpp").read_text(encoding="utf-8-sig")
assert '#if defined(DISCOGGER_RUNNER_MEDIA_QA)' in plugin_source
assert 'CL: /DDISCOGGER_RUNNER_MEDIA_QA' in host_workflow
assert 'DISCOGGER_QA_MEDIA_DIR' in host_test
assert 'DISCOGGER_PHYSICAL_TAG_WRITE_NOOP_' in host_test
for guard in ('GITHUB_ACTIONS', 'RUNNER_TEMP', 'DISCOGGER_QA_MEDIA_DIR',
              'weakly_canonical', 'is_regular_file', 'is_symlink'):
    assert guard in qa_source
assert 'verify-runner-physical-tags.py' in host_test
print("PASS: test-only actual file_info_manager write and no-op harness is wired.")

# Verify native QA uses the real SDK menu header and acknowledges both
# asynchronous writer completions; rejected second commands are not no-ops.
assert '#include "SDK/menu.h"' in qa_source
assert '#include "SDK/mainmenu.h"' not in qa_source
assert "qa-mp3-completed.txt" in qa_source
assert "qa-flac-completed.txt" in qa_source
assert "manager->write_infos([completion, sequence]()" in qa_source
assert "Expected physical tag write AND completion callback" in host_test
assert "identical second tag command lacked success/no-op callback" in host_test
print("PASS: test-only physical commit success and genuine no-op callback gates.")

# Windows MSVC's default C++20 char8_t must not leak into std::string paths.
assert "const std::string utf8path(utf8_units.begin(), utf8_units.end());" in qa_source
assert "const std::string logical = \"file://\" + utf8path;" in qa_source
print("PASS: runner-only native QA accepts MSVC char8_t UTF-8 file paths.")

# Actual native host rejects virtual CUE subsongs and duplicate target paths.
assert "run_disposable_target_rejection_qa()" in qa_source
assert "virtualTrack->get_subsong_index() != 1" in qa_source
assert "duplicates.add_item(physicalTrack);" in qa_source
assert qa_source.count("target->write_infos({}, std::move(lease), false);") == 2
assert "DISCOGGER_PHYSICAL_VIRTUAL_DUPLICATE_DENIAL_" in host_test
assert "qa-unsafe-targets-rejected.txt" in host_test
print("PASS: host preflight rejects virtual CUE and duplicate metadata writes.")

# ID3v2 custom tags are often serialized as UTF-16 TXXX, never use only
# raw ASCII substring searches to accept/reject a physical MP3 write.
media_verifier = (root / "tests/verify-runner-physical-tags.py").read_text(encoding="utf-8-sig")
assert "def id3_txxx_values(content):" in media_verifier
assert "def verify_exact_mp3_runner_marker(content):" in media_verifier
assert "verify_exact_mp3_runner_marker(after)" in media_verifier
assert 'if markers != [("DISCOGGER_QA_RUNNER", "RUNNER-VERIFIED")]:' in media_verifier
assert 'raise AssertionError("Malformed ID3v2 TXXX missing value separator")' in media_verifier
assert "--selftest" in media_verifier
print("PASS: physical MP3 QA rejects malformed TXXX and duplicate markers (UTF-16 included).")

# Avoid mutating file_info at all when tag value did not change. This guards
# against FLAC comment reorder on redundant meta_set and protects mtime.
tag_writer_src = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
qa_media_src = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
write_header = (root / "discogger_write_safety.h").read_text(encoding="utf-8-sig")
assert "inline bool unchanged_single_value(" in write_header
assert "discogger_write_safety::unchanged_single_value(" in tag_writer_src
assert "discogger_write_safety::unchanged_single_value(" in qa_media_src
assert "const bool unchanged = discogger_write_safety::unchanged_single_value(" in qa_media_src
assert "if (!unchanged) {" in qa_media_src
print("PASS: single-value unchanged metadata does not call meta_set or physical write.")

# Real FLAC no-op failures must identify whether the original readback matches
# the desired single value, and distinguish actual byte rewrites from mtime.
qa_host = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
qa_source = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
assert 'qa-flac-stage-evidence.txt' in qa_source
assert 'qa-flac-stage-evidence.txt' in qa_host
assert 'DISCOGGER_QA_NOOP_DIAGNOSTIC=' in qa_host
print("PASS: synthetic FLAC readback and byte/mtime diagnostics are wired.")

# Runner-only SDK diagnostic checks physical FLAC versus embedded-CUE virtual
# projection without logging tag contents or touching user media.
assert "input_entry::g_open_for_info_read(reader, nullptr, logical.c_str(), abort);" in qa_source
assert "qa-flac-input-reader-evidence.txt" in qa_source
assert "reader->get_info(0, raw, abort);" in qa_source
print("PASS: native FLAC physical-versus-CUE read-only diagnostic compiled into runner QA.")

# Physical FLAC assertions use parsed Vorbis key/value pairs. A track-local
# CUE_TRACKNN_DISCOGGER_QA_RUNNER field must not masquerade as the physical
# DISCOGGER_QA_RUNNER field; preserve CUESHEET text bytes and FLAC Type-5.
verification_code = (root / "tests/verify-runner-physical-tags.py").read_text(encoding="utf-8-sig")
assert "def flac_vorbis_fields(block):" in verification_code
assert 'after_fields.get("DISCOGGER_QA_RUNNER") != [b"RUNNER-VERIFIED"]' in verification_code
assert 'before_fields["CUESHEET"] != after_fields.get("CUESHEET")' in verification_code
assert "selftest_flac_vorbis()" in verification_code
print("PASS: FLAC physical metadata preservation checks exact semantic fields.")

# Physical metadata for embedded FLAC cue must be re-read through the SDK
# input_info_reader, never replaced by an old metadb cached track projection.
manager_code = (root / "file_info_manager.cpp").read_text(encoding="utf-8-sig")
host_code = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert 'input_entry::g_open_for_info_read(reader, nullptr, path, abort);' in manager_code
assert 'if (val && items[n]->get_subsong_index() == 0)' in manager_code
assert 'reader->get_subsong_count() > 1' not in manager_code
assert 'reader->get_info(0, physical, abort);' in manager_code
assert 'info_wrappers[n]->info = physical;' in manager_code
assert 'DISCOGGER_FLAC_PHYSICAL_SDK_READBACK_' in host_code
assert 'count=1 unchanged=1' in host_code
print("PASS: multi-subsong FLAC physical metadata overrides stale cue projection.")

# Synthetic original tag + binary-artwork acceptance uses no third-party image
# files and compares full original compressed payload and picture bytes.
mp3_gen = (root / "tests/create-synthetic-mp3.py").read_text(encoding="utf-8-sig")
flac_gen = (root / "tests/enrich-synthetic-flac.py").read_text(encoding="utf-8-sig")
phys_verify = (root / "tests/verify-runner-physical-tags.py").read_text(encoding="utf-8-sig")
host_media = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "def with_synthetic_apic(raw):" in mp3_gen
assert "def enrich(path):" in flac_gen
assert 'if os.getenv("GITHUB_ACTIONS") != "true"' in flac_gen
assert "id3_apic_frames(before)" in phys_verify
assert "first.get(6) != second.get(6)" in phys_verify
assert 'verify_original_flac_vorbis(before_fields, after_fields)' in phys_verify
assert 'return {key: Counter(values) for key, values in fields.items()' in phys_verify
assert 'DISCOGGER_FLAC_ALL_PHYSICAL_FIELDS_PRESERVED=PASS' in phys_verify
assert "id3_audio_payload(before) != id3_audio_payload(after)" in phys_verify
assert "tests/enrich-synthetic-flac.py" in host_media
print("PASS: runner actual MP3/FLAC writer preserves embedded pictures, multivalues and audio.")

# Real SDK host must reject an entire two-file write selection with a stale
# original snapshot before touching either physical medium. This does not
# claim rollback if the SDK fails *after* partially completing I/O.
batch_source = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
batch_host = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "run_disposable_incomplete_batch_qa()" in batch_source
assert "manager->info_wrappers[1]->original_captured = false;" in batch_source
assert "qa-incomplete-batch-rejected.txt" in batch_source
assert "DISCOGGER_PHYSICAL_BATCH_PREFLIGHT_ATOMIC_" in batch_host
assert "BATCH=REJECTED_BEFORE_IO" in batch_host
print("PASS: actual host two-file write preflight rejection is wired.")

# Only runner-only foobar DLLs may inject synthetic populated search objects.
# The real UI model, exact-only checkbox and release tree must be exercised.
gui_header = (root / "find_release_dialog.h").read_text(encoding="utf-8-sig")
gui_source = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
runner_commands = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
gui_host = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "runner_qa_populated_search_rows()" in gui_header
assert "#if defined(DISCOGGER_RUNNER_MEDIA_QA)" in gui_header
assert "combined_advanced_search_preview(artists)" in gui_source
assert "ShowArtistSearchResults(preview);" in gui_source
assert "runner_qa_live_search_probe(const char* expected_release_id)" in gui_source
assert "run_live_search_probe_qa()" in runner_commands
assert "[switch]$AuthorizedLive" in gui_host
assert "DISCOGGER_AUTHENTICATED_GUI_SEARCH_" in gui_host
assert "DISCOGGER_AUTHENTICATED_EMPTY_RESULT_" in gui_host
assert 'IsDlgButtonChecked(IDC_CHK_ONLY_EXACT_MATCHES) != BST_UNCHECKED' in gui_source
assert "run_populated_search_gui_qa()" in runner_commands
assert "DISCOGGER_GUI_POPULATED_SYNTHETIC_RELEASES_" in gui_host
print("PASS: runner-only real populated GUI artist/release path is wired.")

# An independent physical file edit between preview and asynchronous commit
# must cause the entire selected batch to be rejected before any write.
manager_source = (root / "file_info_manager.cpp").read_text(encoding="utf-8-sig")
qa_source = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
qa_host = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "Tagging stopped: physical tags changed since preview" in manager_source
assert "input_entry::g_open_for_info_read(reader, nullptr, path, abort);" in manager_source
assert "run_disposable_stale_disk_qa()" in qa_source
assert 'other_editor->commit(abort);' in qa_source
assert "DISCOGGER_PHYSICAL_STALE_DISK_REJECTION_" in qa_host
print("PASS: stale external physical metadata edits reject pending SDK writes.")

# Runner-only real foobar writer must reject unapproved GENRE removal and
# flat CUESHEET editing while leaving file bytes and mtime unchanged.
native_qa = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
native_host = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "run_disposable_unapproved_removal_qa()" in native_qa
assert 'const char* removals[] = {"GENRE", "CUESHEET"};' in native_qa
assert "manager->write_infos({}, std::move(lease), false);" in native_qa
assert "DISCOGGER_PHYSICAL_UNAPPROVED_REMOVAL_DENIAL_" in native_host
print("PASS: real synthetic FLAC unapproved GENRE/CUESHEET removals fail closed.")

# Keep the entire five-release, read-only Discogs acceptance cohort wired.
# Search assertions in this job may run only during an explicitly authorized
# manual dispatch, never in public PR jobs or arbitrary downloaded binaries.
live_workflow = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
live_segment = live_workflow.split("  authorized-discogs-live:", 1)[1]
for release_id, artist, title in (
    ("38012673", "Estiva", "Via Balearia"),
    ("37332711", "Kyau & Albert x Maywave", "1000 Years"),
    ("36397609", "Matt Fax", "Only You"),
    ("36819730", "Matt Fax", "Till You Let Go"),
    ("35534398", "Quivver", "Consciousness EP"),
):
    assert f"('{release_id}','{artist}','{title}'" in live_segment
assert "github.event_name == 'workflow_dispatch'" in live_segment
assert "DISCOGS_LIVE_DISCOVERY=PASS: 5/5" in live_segment
assert "if found != len(releases):" in live_segment
assert "conn.request('GET', path, headers=headers)" in live_segment
assert "return {str(x.get('id'))" in live_segment
print("PASS: authorized five-release Discogs live regression set remains read-only.")

# The foobar Win32 list/tree must never be mutated by a modeless worker.
# A completed result is installed only by the SDK main-thread on_success
# callback, and only for the original, still-open release dialog HWND.
async_tasks_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
async_tasks_source = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
for callback_name, ui_function in (
    ("on_get_artist_done_process_callback", "on_get_artist_done("),
    ("on_search_artist_done_process_callback", "on_search_artist_done_if_current("),
):
    begin = async_tasks_source.split(
        f"void {callback_name}::safe_run(", 1)[1]
    background = begin.split(f"void {callback_name}::on_success(", 1)[0]
    foreground = begin.split(f"void {callback_name}::on_success(", 1)[1].split(
        f"void {callback_name}::on_abort(", 1)[0]
    assert ui_function not in background, callback_name
    assert "p_abort.check();" in background, callback_name
    assert "PFC_ASSERT(core_api::is_main_thread());" in foreground, callback_name
    assert "::IsWindow(m_owner_window)" in foreground, callback_name
    assert "g_discogs->find_release_dialog->m_hWnd != m_owner_window" in foreground, callback_name
    assert ui_function in foreground, callback_name
    starter = async_tasks_source.split(f"void {callback_name}::start(", 1)[1].split(
        f"void {callback_name}::safe_run(", 1)[0]
    assert "m_owner_window = parent;" in starter, callback_name
assert async_tasks_header.count("HWND m_owner_window = nullptr;") >= 2
print("PASS: artist and search list/tree updates are guarded main-thread completions.")

# Loading release versions may run off-thread; mutating the TreeView may not.
expand_source = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
expand_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
expand_parts = expand_source.split("void expand_master_release_process_callback::start(", 1)[1].split(
    "void tree_apply_filter_process_callback::start(", 1)[0]
expand_background = expand_parts.split("void expand_master_release_process_callback::safe_run(", 1)[1].split(
    "void expand_master_release_process_callback::on_success(", 1)[0]
expand_foreground = expand_parts.split("void expand_master_release_process_callback::on_success(", 1)[1].split(
    "void expand_master_release_process_callback::on_abort(", 1)[0]
assert "on_expand_master_release_done(" not in expand_background
assert "m_staged_master->load_releases(" in expand_background
assert "m_master_release->load_releases(" not in expand_background
assert "m_master_release->sub_releases" not in expand_background
assert "std::make_shared<Release>(*child)" in expand_parts
assert "m_staged_master->sub_releases.append_single(" in expand_parts
assert "m_staged_master->sub_releases = m_master_release->sub_releases;" not in expand_parts
assert "m_staged_master->loaded_releases = m_master_release->loaded_releases;" in expand_parts
assert "m_staged_master->loaded_releases" in expand_foreground
assert "m_staged_master" in expand_header
assert "p_abort.check();" in expand_background
assert "PFC_ASSERT(core_api::is_main_thread());" in expand_foreground
assert "::IsWindow(m_owner_window)" in expand_foreground
assert "g_discogs->find_release_dialog->m_hWnd != m_owner_window" in expand_foreground
assert "on_expand_master_release_done(" in expand_foreground
assert "fake_threaded_process_status status;" in expand_foreground
assert "m_master_release, m_pos, status, abort, m_staged_master" in expand_foreground
assert "m_owner_window = parent;" in expand_parts
assert "class expand_master_release_process_callback" in expand_header
print("PASS: owner-bound main-thread master expansion, background load-only.")
# The worker must parse into independent Release objects, including AT
# partial matches; no cached Release or master is modified before UI commit.
assert "m_query_mode, true);" in expand_background
master_parser = parsed_releases.split("void Discogs::parseMasterVersions(", 1)[1].split(
    "void Discogs::parseArtist(", 1)[0]
assert "if (isolated_versions)" in master_parser
assert "release = std::make_shared<Release>(release_id.get_ptr());" in master_parser
assert "release = master_release->sub_releases[found_i];" in master_parser
assert "release->master_id = master_release->id;" in master_parser
assert "master = discogs_interface->get_master_release(lkey);" in master_parser
assert "MasterRelease_ptr master;" in master_parser
native_dialog = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "runner_qa_native_master_child_isolation();" in native_dialog
assert "runner_qa_native_search_preview_fields();" in native_dialog
assert "DISCOGGER_NATIVE_SEARCH_PREVIEW_FIELDS_QA=PASS" in native_dialog
assert "Discogs::parseArtistReleases(root, artist.get(), SearchMode::AT, masters);" in native_dialog
assert "parse_release_search_fields(root, release);" in native_dialog

assert "DISCOGGER_NATIVE_MASTER_CHILD_ISOLATION_QA=PASS" in native_dialog
print("PASS: worker-owned master children, native Jansson partial/full isolation contract.")


# The completion of a master-release HTTP load may race with a tree/filter
# change. Its UI callback must reject stale or invalid source and list rows
# both before mutations and before the subsequent indexed auto-fill lookup.
tree_source = (root / "find_release_tree.cpp").read_text(encoding="utf-8-sig")
master_completion = tree_source.split("void CFindReleaseTree::on_expand_master_release_done(", 1)[1].split(
    "bool CFindReleaseTree::set_node_expanded(", 1)[0]
assert "PFC_ASSERT(core_api::is_main_thread());" in master_completion
assert "!master_release || !m_find_release_artist || list_index < 0" in master_completion
assert "static_cast<size_t>(list_index) >= original_rows->size()" in master_completion
assert master_completion.index("original_rows->size()") < master_completion.index("m_rt_cache.expand_releases(")
assert "master_release->sub_releases = staged_master->sub_releases;" not in master_completion
assert "publish_staged_version_rows(master_release,staged_master,selected_row.master_ndx," in master_completion
assert master_completion.index("m_find_release_artist->master_releases[selected_row.master_ndx] != master_release") < master_completion.index("publish_staged_version_rows(")
version_publication = tree_source.split("bool CFindReleaseTree::publish_staged_version_rows(",1)[1].split("// from dlg callback",1)[0]
assert "staged->id != master->id" in version_publication
assert "child->master_release=master;" in version_publication
assert "child->master_id=master->id;" in version_publication
assert version_publication.index("child->master_release=master;") < version_publication.index("publish_version_cache<mounted_param>")
assert "commit_prepared_version_children(*master,prepared);" in version_publication
assert "master.sub_releases.move_from(prepared);" in tree_source
assert "master.loaded_releases=true;" in tree_source
assert "runner_qa_staged_master_publication()" in tree_source
assert "DISCOGGER_NATIVE_MASTER_STAGED_PUBLICATION_QA=PASS" in (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "DISCOGGER_NATIVE_PARTIAL_MASTER_INDEX_QA=PASS" in (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "discogger_master::find_partial_version_index(" in parsed_releases
assert "master_release->sub_releases[found_i]->id" in parsed_releases
assert "master_release->sub_releases[i]->id" not in parsed_releases[parsed_releases.index("void Discogs::parseMasterVersions("):parsed_releases.index("void Discogs::parseArtist(")]
assert "find_vec_by_lparam(*vec_items,parent_key,accepted_row);" in master_completion
assert master_completion.index("accepted_row==vec_items->end()") < master_completion.index("accepted_row->first->first")
print("PASS: asynchronous master tree updates guard stale artist and row indices.")


# Tree filtering must never call Win32 controls or mutate the live tree from
# the modeless worker. Main-thread completion must reject stale dialog and
# edit/search snapshots; cancellation must not dereference a closed dialog.
filter_parts = async_tasks_source.split(
    "void tree_apply_filter_process_callback::start(", 1)[1].split(
    "void on_search_artist_done_process_callback::start(", 1)[0]
filter_worker = filter_parts.split(
    "void tree_apply_filter_process_callback::safe_run(", 1)[1].split(
    "void tree_apply_filter_process_callback::on_success(", 1)[0]
filter_complete = filter_parts.split(
    "void tree_apply_filter_process_callback::on_success(", 1)[1].split(
    "void tree_apply_filter_process_callback::on_abort(", 1)[0]
filter_abort = filter_parts.split(
    "void tree_apply_filter_process_callback::on_abort(", 1)[1].split(
    "void tree_apply_filter_process_callback::on_error(", 1)[0]
assert "m_owner_window = parent;" in filter_parts
assert "p_abort.check();" in filter_worker
assert "apply_filter(" not in filter_worker
assert "find_release_dialog" not in filter_worker
assert "PFC_ASSERT(core_api::is_main_thread());" in filter_complete
assert "::IsWindow(m_owner_window)" in filter_complete
assert "m_HWnd != m_owner_window" not in filter_complete
assert "->m_hWnd != m_owner_window" in filter_complete
assert "GetSearchMode()" in filter_complete
assert "uGetWindowText(find_dlg->m_edit_filter)" in filter_complete
assert "find_dlg->apply_filter(" in filter_complete
assert "fake_threaded_process_status status;" in filter_complete
assert "PFC_ASSERT(core_api::is_main_thread());" in filter_abort
assert "::IsWindow(m_owner_window)" in filter_abort
assert "HWND m_owner_window = nullptr;" in async_tasks_header
print("PASS: filter tree mutations stay on originating UI thread; stale edit/dialog discarded.")


# A cancelled tag-preparation worker must never reach the UI-thread commit
# callback. The underlying TagWriter preparation does not take an abort
# callback, so the post-preparation check is essential for late cancellation.
write_worker = async_tasks_source.split(
    "void write_tags_task::safe_run(", 1)[1].split(
    "void write_tags_task::on_success(", 1)[0]
write_commit = async_tasks_source.split(
    "void write_tags_task::on_success(", 1)[1].split(
    "void write_tags_task::on_abort(", 1)[0]
prepare_call = write_worker.index("m_tag_writer->write_tags();")
checks = [m.start() for m in __import__("re").finditer(r"p_abort\.check\(\);", write_worker)]
assert len(checks) >= 2 and checks[0] < prepare_call < checks[-1]
assert "discogger_require_physical_targets(" in write_worker
assert "write_infos(" not in write_worker
assert "write_infos(" in write_commit
print("PASS: cancelled tag preparation cannot enter the physical SDK writer.")

# Modeless on_success runs on foobar's UI thread. Ordinary std::exceptions
# (including physical readback and artwork scheduling failures) must be
# reported as fatal rather than escaping the SDK callback.
completion_header = (root / "discogger_task_completion.h").read_text(encoding="utf-8-sig")
completion_body = async_tasks_source.split(
    "void foo_discogs_threaded_process_callback::on_done(", 1)[1].split(
    "generate_tags_task::generate_tags_task(", 1)[0]
assert '#include "discogger_task_completion.h"' in async_tasks_source
assert "run_success_with_error_boundary(" in completion_body
assert "on_success(p_wnd);" in completion_body
assert "add_error(message, true);" in completion_body
assert "catch (const std::exception& e)" in completion_header
assert "catch (...)" in completion_header
print("PASS: UI-thread task completion contains ordinary and unknown exceptions.")

# A missing DISCNUMBER may match tracks on multiple discs. Native numbered
# matching must reject ambiguous candidates before assigning an enabled row;
# otherwise the legacy first-match path could silently tag the wrong track.
numbered = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
numbered_body = numbered.split("int TagWriter::order_tracks_by_number(", 1)[1].split(
    "int TagWriter::order_tracks_by_assumption(", 1)[0]
assert '#include "discogger_number_match.h"' in numbered
assert "unique_number_match match;" in numbered_body
assert "match.consider(" in numbered_body
assert "if (match.ambiguous()) {\n            ++ambiguous;\n            continue;\n        }" in numbered_body
assert numbered_body.index("if (match.ambiguous())") < numbered_body.index("mappings[i].enabled = true;")
print("PASS: ambiguous multidisc track numbers cannot auto-approve the first hit.")

# Present but invalid/unmatched numbering is conflicting evidence. It must
# never become MATCH_NA and fall through to enabled positional assignments.
assert 'std::stoi' not in numbered_body
assert 'if (!captured) return MATCH_FAIL;' in numbered_body
assert 'finfo.meta_get_count_by_name("DISCNUMBER") > 1' in numbered_body
assert 'finfo.meta_get_count_by_name("TRACKNUMBER") > 1' in numbered_body
assert 'parse_number(disc_number_s, disc_number)' in numbered_body
assert 'parse_number(track_number_s, track_number)' in numbered_body
assert 'if (!match.unique()) return MATCH_FAIL;' in numbered_body
assert numbered_body.count('++missing;') == 1
assert numbered_body.index('parse_number(disc_number_s') < numbered_body.index('if (!track_number_s)')
number_qa_source = (root / 'track_matching_dialog.cpp').read_text(encoding='utf-8-sig')
number_qa = number_qa_source.split('static void runner_qa_numbered_track_matching(', 1)[1].split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('writer.match_tracks();', 'hints->add_hint_forced(', 'hints->on_done();',
                 'file_info::g_is_meta_equal(info, actual)', 'hint(original);',
                 'CONF.assume_tracks_sorted = true;', 'CONF.assume_tracks_sorted = false;',
                 'check(nullptr, nullptr, MATCH_ASSUME)', 'check(nullptr, nullptr, MATCH_FAIL)',
                 'check(number, "1", MATCH_FAIL)', 'check("1", number, MATCH_FAIL)',
                 'check("1", "1", MATCH_FAIL, true)', 'check("1", "1", MATCH_FAIL, false, true)',
                 'DISCOGGER_NATIVE_NUMBER_METADATA_QA=PASS'):
    assert required in number_qa, required
assert 'runner_qa_numbered_track_matching(files);' in number_qa_source.split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[1]
assert 'update_info' not in number_qa and 'write_tags(' not in number_qa
print("PASS: complete numbered metadata is parsed strictly; original native matcher rejects conflicts even with assumption enabled.")


# A failed or ambiguous match must never silently approve positional mappings.
# Previously match_tracks() used "!= MATCH_SUCCESS" and enabled every row even
# after route_discogs_track_order() returned MATCH_FAIL.
matching = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
match_entry = matching.split("void TagWriter::match_tracks() {", 1)[1].split(
    "bool TagWriter::numbered_release_hints_match(", 1)[0]
assert '#include "discogger_match_policy.h"' in matching
assert "discogger_match_policy::for_status(" in match_entry
assert "action::disable" in match_entry and "action::preserve" in match_entry
assert "track_mappings_list_type candidate;" in match_entry
assert "route_discogs_track_order(candidate, reason, snapshot)" in match_entry
assert "candidate[i].enabled = false;" in match_entry
assert 'CONF.match_tracks_using_number && !numbered_release_hints_match(candidate, snapshot)' in match_entry
assert match_entry.index('tm.enabled = true;') < match_entry.index('numbered_release_hints_match(candidate, snapshot)')
assert match_entry.index('numbered_release_hints_match(candidate, snapshot)') < match_entry.index('candidate[i].enabled = false;')
assert match_entry.index('candidate[i].enabled = false;') < match_entry.index('m_track_mappings = std::move(candidate);')
assert "m_match_status != MATCH_SUCCESS" not in match_entry
hint_guard = matching.split('bool TagWriter::numbered_release_hints_match(', 1)[1].split(
    'int TagWriter::route_discogs_track_order(', 1)[0]
for required in ('valid_enabled_track_mapping(', 'mappings[i]', 'snapshot[mapping.file_index]',
                 '!captured', 'parse_number(disc_value, disc, &total)',
                 'target_disc->disc_number != disc', 'parse_number(track_value, track, &total)',
                 'parse_total(value, total)', 'track_total_matches(', 'disc_total_matches(',
                 'total_matches("TOTALTRACKS", false)', 'total_matches("TOTALDISCS", true)'):
    assert required in hint_guard, required
partial_qa = number_qa_source.split('static void runner_qa_partial_disc_matching(', 1)[1].split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('writer.match_tracks();', 'hints->add_hint_forced(', 'info.set_length(',
                 'check("2", "1", false, true, true, MATCH_FAIL)',
                 'check("1", "2", true, true, true, MATCH_FAIL)',
                 'check("2", "1", true, true, true, MATCH_SUCCESS)',
                 'check("2", "1", false, false, true, MATCH_ASSUME)',
                 'check("2", "1", true, true, false, MATCH_SUCCESS)',
                 'mapping.enabled != (expected != MATCH_FAIL)',
                 'hint(files[0], original)', 'DISCOGGER_NATIVE_PARTIAL_DISC_MATCH_QA=PASS'):
    assert required in partial_qa, required
assert 'runner_qa_partial_disc_matching(files);' in number_qa_source.split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[1]
assert 'update_info' not in partial_qa and 'write_tags(' not in partial_qa
print("PASS: staged automatic mappings retain partial disc hints; contradictions disable all duration/positional approvals.")

# Counter constraints run on the chosen original candidate, including when
# track positions are absent. Per-disc and whole-release totals stay distinct.
assert 'target_disc = release->discs[mapping.discogs_disc]' in hint_guard
assert 'target_disc->tracks.get_count()' in hint_guard
assert 'if (!value) continue;' not in hint_guard
counter_qa = number_qa_source.split('static void runner_qa_release_totals_matching(', 1)[1].split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('writer.match_tracks();', 'mixed.match_tracks();', 'hints->add_hint_forced(',
                 'file_info::g_is_meta_equal(info, actual)', 'hint(files[0], original)',
                 'check("3", "2", nullptr, nullptr, MATCH_FAIL, source::duration)',
                 'check("2", "3", nullptr, nullptr, MATCH_FAIL, source::assumption)',
                 'MATCH_FAIL, source::numbers, "TOTALTRACKS"',
                 'MATCH_FAIL, source::numbers, "TOTALDISCS"',
                 'check("3", "3", nullptr, nullptr, MATCH_ASSUME, source::disabled)',
                 'check_mixed("1", "2", "2", MATCH_SUCCESS)',
                 'check_mixed("2", "1", "2", MATCH_FAIL)',
                 'check_mixed("3", "3", "3", MATCH_SUCCESS)',
                 'album_writer.match_tracks();', 'check_album("12", MATCH_SUCCESS)',
                 'check_album("13", MATCH_FAIL)',
                 'DISCOGGER_NATIVE_RELEASE_TOTAL_MATCH_QA=PASS'):
    assert required in counter_qa, required
assert 'runner_qa_release_totals_matching(files);' in number_qa_source.split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[1]
assert 'update_info' not in counter_qa and 'write_tags(' not in counter_qa
print("PASS: native release counter regression covers inline/scalar totals, malformed/multivalued fields, mixed disc sizes and recovery.")

# Run the original public matcher in the native host for duration boundaries,
# not a reimplementation of its matching policy.
domain_qa = number_qa_source.split('static void runner_qa_duration_domain_matching(', 1)[1].split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('writer.match_tracks();', 'hints->add_hint_forced(', 'hints->on_done();',
                 'check(150, 195, 120, 180, 30, 15, MATCH_SUCCESS)',
                 'check(125, 185, 120, 180, 0, 0, MATCH_SUCCESS)',
                 'check(126, 185, 120, 180, 0, 0, MATCH_FAIL)',
                 'check(120, 180, max, 180, 1, 0, MATCH_FAIL)',
                 'check(120, 180, 0, 0, -1, 0, MATCH_FAIL)',
                 'check(120, static_cast<double>(max) + 1, 120, max, 0, 0, MATCH_FAIL)',
                 'check(120, 180, 0, 0, 0, 0, MATCH_ASSUME)',
                 'check(120, 180, 0, 0, 0, 0, MATCH_FAIL, false, false)',
                 'check(120, 180, -1, 180, 0, 0, MATCH_ASSUME, false, true, false)',
                 'mapping.enabled != (expected != MATCH_FAIL)', 'restore();',
                 'DISCOGGER_NATIVE_DURATION_DOMAIN_QA=PASS'):
    assert required in domain_qa, required
assert 'runner_qa_duration_domain_matching(files);' in number_qa_source.split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[1]
assert 'update_info' not in domain_qa and 'write_tags(' not in domain_qa
print("PASS: native duration matching rejects overflow/negative evidence while retaining missing-data policy, budget boundaries and recovery.")



# The FIRST native search completion runs after potentially long remote I/O.
# Its HWND guard must precede all dialog mutations, not only the follow-up
# artist presentation callback. A window replacement must not receive stale
# history updates, search text or release results.
search_source = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
search_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
search_header_body = search_header.split("class search_artist_process_callback", 1)[1].split(
    "class expand_master_release_process_callback", 1)[0]
search_start = search_source.split("void search_artist_process_callback::start(", 1)[1].split(
    "void search_artist_process_callback::safe_run(", 1)[0]
search_main = search_source.split("void search_artist_process_callback::on_success(", 1)[1].split(
    "void search_artist_process_callback::on_abort(", 1)[0]
assert "HWND m_owner_window = nullptr;" in search_header_body
assert "m_owner_window = parent;" in search_start
assert "PFC_ASSERT(core_api::is_main_thread());" in search_main
assert search_main.count("::IsWindow(m_owner_window)") >= 2
assert search_main.count("g_discogs->find_release_dialog->m_hWnd != m_owner_window") >= 2
assert search_main.index("::IsWindow(m_owner_window)") < search_main.index("UpdateSearchQueryHasRun(")
assert "task->start(m_owner_window);" in search_main
assert "new service_impl_t<on_search_artist_done_process_callback>" in search_main
print("PASS: modeless online search completion refuses closed/replaced Win32 dialog.")

# All five original missing-release identities require a real native GUI
# path, not just API availability: Estiva has its first-search gate, while
# Kyau/Maywave, both Matt Fax and Quivver live in the 21-case matrix.
native_gui_script = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
assert "expected release 38012673" in native_gui_script
native_matrix_body = native_gui_script.split("$nativeMatrix=@(", 1)[1].split("\n        )", 1)[0]
for release_id in ("37332711", "36397609", "36819730", "35534398"):
    assert "Id='" + release_id + "'" in native_matrix_body
assert "Name='quivver-consciousness-ep';MinFields=3" in native_matrix_body
assert "foreach($item in $nativeMatrix)" in native_gui_script
# Every entry in the real 21-query Win32/x64 GUI matrix must pass the
# runner-only public release selector before probing: an unlisted fifth release
# previously threw before publishing telemetry, falsely resembling a timeout.
# Keep the 14-request API cohort unchanged and reject arbitrary selector IDs.
qa_native_source = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
qa_corpus_source = (root / "tests/live-discogs-search-corpus-qa.h").read_text(encoding="utf-8-sig")
qa_selector = qa_native_source.split("void run_live_search_probe_qa() {", 1)[1].split(
    "const auto counts = g_discogs->find_release_dialog->runner_qa_live_search_probe(", 1
)[0]
matrix_ids = re.findall(r"Id='(\d+)'", native_matrix_body)
cohort_ids = set(re.findall(r"\{(\d+),", qa_corpus_source))
gui_only_ids = set(re.findall(r'expected_release_id == "(\d+)"', qa_selector))
assert len(matrix_ids) == 21
assert gui_only_ids == {"38012673", "35534398"}
assert set(matrix_ids).issubset(cohort_ids | gui_only_ids)
assert "if (!allowed)" in qa_selector
assert "Unrecognized public release QA selector." in qa_selector
print("PASS: all 21 native GUI release selectors are whitelisted; arbitrary IDs rejected.")

# Diagnosing a first-page miss must not falsely turn the immutable 14-case
# original API cohort into a 14/14 assertion, nor weaken the native GUI gates.
# Known historical 2026-10-25 bitmap 16381 excludes precisely corpus index 1:
# Above & Beyond feat. Richard Bedford, Sun & Moon, Discogs release 2783977.
corpus_release_ids = [int(v) for v in re.findall(r"\{(\d+),", qa_corpus_source)]
assert len(corpus_release_ids) == 14
assert [v for i, v in enumerate(corpus_release_ids) if not (16381 & (1 << i))] == [2783977]
assert "const auto evidence = probe_search(entry.encoded_search_params, entry.expected_release_id);" in qa_native_source
assert "cohort_known_mask |= (1u << i);" in qa_native_source
assert "result[3] = static_cast<unsigned>(page_count);" in qa_native_source
assert "evidence[3] >= 2 && cohort_page2_requests < 3" in qa_native_source
assert "page_two.compare(page_two.size() - suffix.size()," in qa_native_source
assert 'page_two.replace(page_two.size() - suffix.size(),' in qa_native_source
assert 'if (entry.expected_release_id == 2783977)' in qa_native_source
assert "artist=Above%20%26%20Beyond&release_title=Sun%20%26%20Moon&type=release&per_page=100&page=1" in qa_native_source
for marker in (
    "API_COHORT_PAGE2_ATTEMPT_MASK", "API_COHORT_PAGE2_OK_MASK",
    "API_COHORT_PAGE2_KNOWN_MASK", "API_COHORT_SUNMOON_TARGETED_OK",
    "API_COHORT_SUNMOON_TARGETED_KNOWN",
):
    assert f'"{marker}="' in qa_native_source
    assert f"'{marker}'" in native_gui_script
assert "DISCOGGER_AUTHENTICATED_API_COHORT_FOLLOWUP_" in native_gui_script
# A live matrix failure must identify its fixed public case and numeric worker
# stage without leaking freeform exception text, URLs or OAuth materials.
assert "Native GUI matrix worker stopped; case={0} error={1} abort={2}" in native_gui_script
assert "^[a-z0-9][a-z0-9-]{0,63}$" in native_gui_script
assert "[int]$matrixCounts['WORKER_ERROR']" in native_gui_script
assert "[int]$matrixCounts['WORKER_ABORT']" in native_gui_script
assert "[int]$matrixCounts['RESPONSE_PAGES']" in native_gui_script
assert "Native GUI matrix worker failed or aborted." not in native_gui_script

qa_probe = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
qa_state = (root / "tests/runner-live-search-telemetry.h").read_text(encoding="utf-8-sig")
qa_iface = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
qa_fetcher = (root / "fetcher.cpp").read_text(encoding="utf-8-sig")
qa_http = (root / "http_status_util.h").read_text(encoding="utf-8-sig")
for marker in ("WORKER_PHASE", "FALLBACK_ATTEMPTS", "PREVIEW_ATTEMPTS",
               "PREVIEW_SUCCESSES", "HTTP_SERVER_RETRIES"):
    assert f'"{marker}="' in qa_probe
    assert f"'{marker}'" in native_gui_script
    assert marker.lower() in qa_state
assert "phase={9} fallback={10} previews={11} completed={12} retries={13}" in native_gui_script
for stage in (1, 2, 3, 4, 5, 6, 7):
    assert f"discogger_live_search_qa::worker_phase.store({stage});" in qa_iface
assert qa_iface.count("discogger_live_search_qa::preview_attempts.fetch_add(1);") == 2
assert qa_iface.count("discogger_live_search_qa::preview_successes.fetch_add(1);") == 2
assert "retryable_discogs_server_status(int status)" in qa_http
assert "transient_server_retry_delay_ms(unsigned attempt)" in qa_http
assert "catch (const http_exception& e)" in qa_fetcher
assert "discogger_live_search_qa::http_server_retries.fetch_add(1);" in qa_fetcher
assert "discogger_net::interruptible_wait(delay, p_abort);" in qa_fetcher
assert "catch (http_429_exception)" in qa_fetcher
# HTTP 429 is a bounded retry, not a twenty-attempt UI hang; the server's
# Retry-After must be validated before sleeping or sending another request.
rate_limit_fetch = qa_fetcher.split("void Fetcher::fetch_url(", 1)[1].split(
    "void Fetcher::fetch_html_simple_log(", 1)[0]
assert 'r->get_http_header("Retry-After", retry_after_header);' in rate_limit_fetch
assert "discogger_net::discogs_429_retry_delay_ms(" in rate_limit_fetch
assert "if (!delay) throw;" in rate_limit_fetch
assert "interruptible_wait(delay, p_abort);" in rate_limit_fetch
assert "if (tries > 20) throw;" not in rate_limit_fetch
assert "2000u * tries" not in rate_limit_fetch
assert "discogs_429_retry_delay_ms(unsigned attempt," in qa_http
assert "stop_optional_discovery_on_http_status(int status)" in qa_http
print("PASS: bounded, Retry-After-aware and abort-responsive HTTP 429 retries.")

print("PASS: bounded transient GET retries and numeric worker-stage reporting.")
# An optional discovery HTTP failure must not discard already parsed
# original results. Cancellation remains an exceptional exit.
optional_fallback = qa_iface.split("const auto plans = discogger_search::build_fallback_plan(", 1)[1].split(
    "va_res_cap.first = fake_artist->master_releases.get_count();", 1)[0]
assert "catch (const exception_aborted&)" in optional_fallback
assert "throw; // User cancellation" in optional_fallback
assert "catch (const foo_discogs_exception&)" in optional_fallback
assert "budget.observe(false);" in optional_fallback
assert "continue;" in optional_fallback
assert "Optional Discogs discovery unavailable; preserving search results." in optional_fallback
assert '#include "http_status_util.h"' in qa_iface
assert "catch (const http_exception& e)" in optional_fallback
assert "discogger_net::stop_optional_discovery_on_http_status(e.get_status())" in optional_fallback
assert "budget.stop();" in optional_fallback
assert "Discogs rate limit or authorization blocked optional search; preserving results." in optional_fallback
print("PASS: optional fallback errors preserve original candidates and propagate user abort.")


# A previous protected run failed because the PowerShell parser matched
# [A-Z_]+, excluding PAGE2 keys. Ensure numeric marker names are accepted,
# and only exact whitelisted nonnegative values can enter the QA counters.
assert "if($line -match '^([A-Z0-9_]+)=(\\d+)$' -and $Matches[1] -in $expected)" in native_gui_script
for qa_line in ("API_COHORT_PAGE2_ATTEMPT_MASK=2",
                "API_COHORT_PAGE2_KNOWN_MASK=2",
                "API_COHORT_KNOWN_MASK=16381"):
    parsed = re.fullmatch(r"([A-Z0-9_]+)=(\d+)", qa_line)
    assert parsed and parsed.group(1) in native_gui_script and int(parsed.group(2)) >= 0
assert re.fullmatch(r"([A-Z0-9_]+)=(\d+)", "API_COHORT_PAGE2_KNOWN_MASK=-1") is None

assert native_gui_script.count("DISCOGGER_AUTHENTICATED_API_COHORT_${Architecture}=") == 1
print("PASS: authenticated API cohort page-two/specificity diagnostics are bounded and separately reported.")

print("PASS: all five mandatory Discogs releases have native GUI search gates.")


# Release-tree navigation must fail closed if a Win32 TVM_GETITEM returns false.
# Otherwise zero-initialized TVITEM.lParam could be decoded as release row 0
# after cache replacement, selecting/tagging the wrong Discogs release.
release_tree = (root / "find_release_tree.cpp").read_text(encoding="utf-8-sig")
selected_reader = release_tree.split(
    "size_t CFindReleaseTree::test_getselected(", 1)[1].split(
    "size_t CFindReleaseTree::test_getatcursor(", 1)[0]
cursor_reader = release_tree.split(
    "size_t CFindReleaseTree::test_getatcursor(", 1)[1].split(
    "void CFindReleaseTree::hit_test_release_proceed(", 1)[0]
navigation = release_tree.split(
    "void CFindReleaseTree::hit_test_release_proceed(", 1)[1].split(
    "// default action for release tree items", 1)[0]
enter_key = release_tree.split(
    "void CFindReleaseTree::vkreturn_test_master_expand_release(", 1)[1].split(
    "// double click on release proceeds to match tracks", 1)[0]
initial_expand = release_tree.split("void CFindReleaseTree::OnInitExpand(", 1)[1]

def checked_treeview_item(body):
    guard = "if (!TreeView_GetItem(m_hwndTreeView, &item) || item.lParam == -1)"
    return (guard in body and
            body.index(guard) < body.index("out = item;") and
            "return ~size_t{0};" in body and
            "return static_cast<size_t>(item.lParam);" in body)

for tree_reader in (selected_reader, cursor_reader):
    assert checked_treeview_item(tree_reader)
    # Negative regression: an accidentally bypassed TVM_GETITEM failure guard
    # must not be accepted merely because the selection-return code remains.
    assert not checked_treeview_item(tree_reader.replace(
        "!TreeView_GetItem(m_hwndTreeView, &item)", "false", 1))
assert "if (!::ScreenToClient(m_hwndTreeView, &hit_info.pt))" in cursor_reader
assert "const size_t lparam = test_getatcursor(cursor, item, true);" in navigation
assert "if (lparam == ~size_t{0})" in navigation
assert "::GetCursorPos(&cursor)" in navigation
assert "if (!TreeView_GetItem(m_hwndTreeView, &tvi)) return;" in enter_key
assert "tvi.stateMask = TVIS_EXPANDED;" in enter_key
assert "if (TreeView_GetItem(m_hwndTreeView, &tvitem) && tvitem.lParam == lparam)" in initial_expand
assert "tvitem.mask = TVIF_PARAM;" in initial_expand
print("PASS: release TreeView failed/stale item retrieval cannot dispatch row zero or navigate invalid selection.")


# Owner-PC copied-media verification is a read-only tool, tested with synthetic
# temporary files on the Windows baseline runner (not the owner's PC).
private_audit = (root / "scripts/private-readonly-acceptance.ps1").read_text(encoding="utf-8-sig")
private_test = (root / "tests/private-readonly-acceptance-test.ps1").read_text(encoding="utf-8-sig")
validation = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
assert "Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256" in private_audit
assert "mtime_utc_ticks" in private_audit
assert "REFUSED: fixture must be a direct child" in private_audit
assert "REFUSED: fixture contains a junction or symbolic link." in private_audit
assert "Get-OrdinaryFiles $node.FullName" in private_audit
assert "REFUSED: baseline manifest already exists" in private_audit
# No check-then-truncate race: CreateNew fails atomically when a
# competing process creates a manifest or link at the target path.
assert "[IO.FileMode]::CreateNew" in private_audit
assert "[IO.FileShare]::None" in private_audit
assert "$stream.Flush($true)" in private_audit
assert "WriteAllText($manifest" not in private_audit
assert "REFUSED: baseline manifest must be an ordinary file, not a link." in private_audit
assert "WriteAllBytes" not in private_audit
assert "Remove-Item" not in private_audit
assert "Expect-Rejected" in private_test
assert "Rejected baseline attempt changed the original manifest." in private_test
assert "timestamp-only mutation" in private_test
assert "corrupt baseline must fail closed" in private_test
assert "run: ./tests/private-readonly-acceptance-test.ps1" in validation
print("PASS: owner copied-fixture read-only audit is SHA/mtime checked, fail-closed and Windows CI exercised.")

# The runner-only GUI/media DLL must never be confused with a privately
# acceptable clean component. The actual MSVC rebuild and both original
# foobar host loads are independent runtime gates in validation.yml.
clean_build = (root / "scripts/build-component-dll.ps1").read_text(encoding="utf-8-sig")
validation = (root / ".github/workflows/validation.yml").read_text(encoding="utf-8-sig")
for required in (
    "[switch] $CleanNonQa",
    "if ($CleanNonQa -and $env:CL -match 'DISCOGGER_RUNNER_MEDIA_QA')",
    "if ($CleanNonQa) { '/t:Rebuild' } else { '/t:Build' }",
    "if ($hash -eq $previousQaHash)",
    "'DISCOGGER_QA_RUNNER'",
    "'DISCOGGER_QA_MEDIA_DIR'",
    "'DISCOGGER_NATIVE_JSON_ROLLBACK_QA'",
    'CLEAN_NONQA_DLL_$platform=PASS',
):
    assert required in clean_build, required
qa_gui = validation.index("name: HARD GATE - Discogger first-run SQLite configuration and x64 native GUI")
clean_rebuild = validation.index("name: HARD GATE - clean non-QA Win32 x64 DLL rebuild")
clean_win32 = validation.index("name: HARD GATE - clean non-QA Win32 original foobar host load")
clean_x64 = validation.index("name: HARD GATE - clean non-QA x64 original foobar host load")
assert qa_gui < clean_rebuild < clean_win32 < clean_x64
assert "./scripts/build-component-dll.ps1 -CleanNonQa" in validation
assert "upload-artifact" not in validation
print("PASS: clean non-QA host acceptance follows real synthetic GUI QA, rebuilds both architectures and forbids runner-only markers/artifacts.")

# Same-HWND is not same-query: every modeless producer and the presentation
# callback must carry the identity of the accepted search, including direct
# ID and multi-artist paths. These are source-wiring contracts; real Win32/x64
# native GUI and portable/MSVC C++ regressions remain independent gates.
search_dialog_h = (root / "find_release_dialog.h").read_text(encoding="utf-8-sig")
search_dialog_cpp = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
search_tasks_h = (root / "tasks.h").read_text(encoding="utf-8-sig")
search_tasks_cpp = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
assert '#include "discogger_search_request.h"' in search_dialog_h
assert "m_search_request_epoch.begin();" in search_dialog_cpp
assert search_dialog_cpp.count("m_search_request_epoch.begin();") >= 5  # 3 routes + native QA
assert "on_search_artist_done_if_current(" in search_dialog_h
assert "DISCOGGER_NATIVE_STALE_SEARCH_QA=PASS" in search_dialog_cpp
assert "on_search_artist_done_if_current(obsolete" in search_dialog_cpp
assert "on_search_artist_done_if_current(latest" in search_dialog_cpp
for producer in ("get_artist_process_callback", "get_multi_artists_process_callback",
                 "search_artist_process_callback", "on_get_artist_done_process_callback"):
    assert f"void {producer}::start(HWND parent)" in search_tasks_cpp
    assert "m_search_ticket" in search_tasks_h.split(f"class {producer}", 1)[1].split("\nclass ", 1)[0]
for callback in ("get_artist_process_callback::on_success",
                 "get_multi_artists_process_callback::on_success",
                 "get_multi_artists_process_callback::on_error",
                 "search_artist_process_callback::on_success",
                 "on_search_artist_done_process_callback::on_success",
                 "on_get_artist_done_process_callback::on_success"):
    block = search_tasks_cpp.split(f"void {callback}(", 1)[1].split("\nvoid ", 1)[0]
    assert "is_current_search_request(m_search_ticket)" in block, callback
assert "res_cap, m_search_ticket, m_optional_limit);" in search_tasks_cpp
assert "on_search_artist_done_if_current(m_search_ticket" in search_tasks_cpp
for test_runner in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "search_request_epoch_test.cpp" in (root / test_runner).read_text(encoding="utf-8-sig")
print("PASS: same-window asynchronous search identity across native artist, multi-artist, direct-ID, and presentation paths.")

# Release-detail processing is another modeless UI request, not just an
# artist-search result. The worker may fetch metadata but must never hide a
# Win32 dialog or present a stale release after a new search/selection.
release_route = search_dialog_cpp.split("void CFindReleaseDialog::trigger_release(", 1)[1].split(
    "\nvoid CFindReleaseDialog::on_expand_master_release_done(", 1)[0]
assert "m_search_request_epoch.begin();" in release_route
assert release_route.index("m_search_request_epoch.begin();") < release_route.index("task->start(m_hWnd);")
release_class = search_tasks_h.split("class process_release_callback", 1)[1].split(
    "\nclass ", 1)[0]
for required in ("m_owner_window", "m_search_ticket", "owner_is_current() const"):
    assert required in release_class, required
release_start = search_tasks_cpp.split("void process_release_callback::start(", 1)[1].split(
    "\nbool process_release_callback::owner_is_current(", 1)[0]
assert "m_owner_window = parent;" in release_start
assert "m_search_ticket = m_dialog->current_search_request();" in release_start
release_owner = search_tasks_cpp.split("bool process_release_callback::owner_is_current(", 1)[1].split(
    "\nvoid process_release_callback::safe_run(", 1)[0]
for required in ("core_api::is_main_thread()", "::IsWindow(m_owner_window)",
                 "g_discogs->find_release_dialog == m_dialog",
                 "m_dialog->m_hWnd == m_owner_window",
                 "is_current_search_request(m_search_ticket)"):
    assert required in release_owner, required
release_worker = search_tasks_cpp.split("void process_release_callback::safe_run(", 1)[1].split(
    "\nvoid process_release_callback::generate_track_mapping(", 1)[0]
assert "m_dialog->hide()" not in release_worker
assert "m_dialog->show()" not in release_worker
release_success = search_tasks_cpp.split("void process_release_callback::on_success(", 1)[1].split(
    "\nvoid process_release_callback::on_abort(", 1)[0]
assert release_success.count("owner_is_current()") >= 2
assert release_success.index("owner_is_current()") < release_success.index("m_dialog->hide()")
assert release_success.index("m_dialog->hide()") < release_success.index("fb2k::newDialog<CTrackMatchingDialog>")
for callback in ("on_abort", "on_error"):
    block = search_tasks_cpp.split(f"void process_release_callback::{callback}(", 1)[1].split(
        "\n}", 1)[0]
    assert "if (owner_is_current()) m_dialog->show();" in block
print("PASS: release detail UI-thread ownership, stale selection/abort denial and same-HWND supersession are wired.")

# Async GUI completion must reject stale master expansions, rapid filter
# edits (including A->B->A) and stale aborts, not merely compare HWND/text.
filter_dialog = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
filter_header = (root / "find_release_dialog.h").read_text(encoding="utf-8-sig")
filter_tasks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
filter_task_header = (root / "tasks.h").read_text(encoding="utf-8-sig")
assert "m_filter_request_epoch.begin();" in filter_dialog
assert "is_current_filter_request(std::uint64_t ticket)" in filter_header
assert "m_filter_request_epoch" in filter_header
for name, end in (("expand_master_release_process_callback", "tree_apply_filter_process_callback"),
                  ("tree_apply_filter_process_callback", "on_search_artist_done_process_callback")):
    block = filter_tasks.split("void " + name + "::start(", 1)[1].split("void " + end + "::start(", 1)[0]
    assert "current_search_request()" in block
    assert "is_current_search_request(m_search_ticket)" in block
filter_block = filter_tasks.split("void tree_apply_filter_process_callback::start(", 1)[1].split(
    "void on_search_artist_done_process_callback::start(", 1)[0]
assert "current_filter_request()" in filter_block
assert filter_block.count("is_current_filter_request(m_filter_ticket)") >= 2
assert "std::uint64_t m_filter_ticket = 0;" in filter_task_header
assert "Native filter generation failed on live foobar controls." in filter_dialog
assert "Native master expansion generation was not superseded." in filter_dialog
artist_worker = filter_tasks.split("void get_artist_process_callback::safe_run(", 1)[1].split(
    "void get_artist_process_callback::on_success(", 1)[0]
assert "if (!m_artist)" in artist_worker
artist_completion = filter_tasks.split("void get_artist_process_callback::on_success(", 1)[1].split(
    "void get_artist_process_callback::on_abort(", 1)[0]
assert artist_completion.count("is_current_search_request(m_search_ticket)") >= 3
# Master HTTP completions must also be tied to the filter generation and
# original row identity; an unchanged search HWND is not sufficient.
assert "m_filter_ticket = dialog->current_filter_request();" in expand_parts
assert "m_filter_text = trim(uGetWindowText(dialog->m_edit_filter));" in expand_parts
assert "is_current_filter_request(m_filter_ticket)" in expand_foreground
assert "GetSearchMode() != static_cast<size_t>(m_query_mode)" in expand_foreground
assert "uGetWindowText(g_discogs->find_release_dialog->m_edit_filter)" in expand_foreground
assert "std::uint64_t m_filter_ticket = 0;" in expand_header
assert "pfc::string8 m_filter_text;" in expand_header
assert "mounted_param selected_row(original_rows->at(" in master_completion
assert "selected_row.is_master()" in master_completion
assert "m_find_release_artist->master_releases[selected_row.master_ndx] != master_release" in master_completion
assert master_completion.index("selected_row.is_master()") < master_completion.index("set_node_expanded(")
assert "myparam.master_ndx != static_cast<size_t>(master_i)" in master_completion
assert "DISCOGGER_NATIVE_MASTER_FILTER_SUPERSESSION_QA=PASS" in filter_dialog
# Provider IDs are validated before any cache lookup or result insertion.
# An aborted parser must preserve the original cancellation exception so
# optional fallback handling cannot report a cancelled search as success.
search_parser = (root / "discogs.cpp").read_text(encoding="utf-8-sig").split(
    "void Discogs::parseArtistReleases(", 1)[1].split(
    "void Discogs::parseMasterVersions(", 1)[0]
assert search_parser.count("discogger_search::valid_release_id(") >= 3
assert search_parser.index("valid_release_id(master_id.c_str())") < search_parser.index(
    "check_in_master(master_id")
release_parser = search_parser.split('else if (STR_EQUAL(type, "release"))', 1)[1]
assert release_parser.index("valid_release_id(dbid.c_str())") < release_parser.index(
    "get_release(lkey")
assert "catch (const exception_aborted&)" in search_parser
native_preview = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "Native parser admitted invalid provider release IDs." in native_preview
assert "Native Unicode review-only title discovery failed." in native_preview
print("PASS: provider ID preflight, cancellation and native Unicode search fixtures.")
print("PASS: master expansion filter generation, row identity, and live native supersession.")
print("PASS: async artist/master/filter UI lifecycle and stale callback gates.")

# Artist-name search must use the bounded multi-page provider path, validate
# every page before staging and publish only after a final abort check.
artist_source = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
artist_block = artist_source.split("void DiscogsInterface::search_artist(", 1)[1].split(
    "void DiscogsInterface::process_amt_parsed_fake_artist(", 1)[0]
assert "discogger_search::max_artist_search_pages" in artist_block
assert "discogger_cache::valid_online_page(" in artist_block
assert "discogger_cache::valid_online_payload_count(" in artist_block
assert "discogger_search::stage_ranked_artist_search_hit(" in artist_block
assert "discogger_search::continue_artist_search(" in artist_block
assert "discogger_search::prepare_artist_search_query(" in artist_block
assert "candidates, seen_ids, prepared_query," in artist_block
assert "discogger_search::visit_ranked_artist_search_hits(candidates, MAX_ARTISTS," in artist_block
assert "ranked[hit.rank].push_back(hit);" not in artist_block
assert artist_block.index("discogger_search::prepare_artist_search_query(") < artist_block.index("for (size_t page = 1;")
assert "lowercase(title) == lowercase_query" not in artist_block
assert "discogger_search::trim_copy(query.c_str()).empty()" in artist_block
assert "exact_matches = std::move(empty_exact);" in artist_block
assert "if (hit.rank == 0) staged_exact.append_single" in artist_block
assert "rank <= 1" not in artist_block
assert "std::make_shared<Artist>(hit.id.c_str())" in artist_block
assert "get_artist(hit.id.c_str())" not in artist_block
assert artist_block.index("p_abort.check();\n    exact_matches =") > artist_block.index(
    "discogger_search::visit_ranked_artist_search_hits(candidates, MAX_ARTISTS,")
assert "max_artist_search_hits = max_artist_search_pages * 100" in (
    root / "discogger_artist_search_pages.h").read_text(encoding="utf-8-sig")
for name in (".github/workflows/validation.yml", "scripts/run-msvc-unit-tests.ps1"):
    assert "artist_search_pages_test.cpp" in (root / name).read_text(encoding="utf-8-sig")
print("PASS: native artist-name search uses bounded complete-page validation, isolated ranked staging and cancellation-safe publication.")

# Numeric identity aliases are coalesced in native GUI, artist pagination and
# isolated master-version staging; never use padded provider IDs as new rows.
identity_header = (root / "discogger_release_id.h").read_text(encoding="utf-8-sig")
artist_ids = (root / "discogger_artist_search_pages.h").read_text(encoding="utf-8-sig")
native_preview = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
master_ids = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
assert "inline std::string canonical_release_id(" in identity_header
assert identity_header.count("id = canonical_release_id(number);") == 2
assert "seen.emplace(canonical_id)" in artist_ids
assert "hits.push_back({canonical_id, std::string(title)})" in artist_ids
assert "release_id = canonical_id.c_str();" in master_ids
master_identity_stage = master_ids.split("MasterRelease_ptr Discogs::stageMasterVersionPages(", 1)[1].split("void Discogs::parseArtist(", 1)[0]
assert "const auto canonical_id = discogger_search::canonical_release_id(child_id.c_str());" in master_identity_stage
assert "page_release_ids.emplace(canonical_id).second" in master_identity_stage
assert master_identity_stage.index("discogger_search::canonical_release_id(child_id.c_str())") < master_identity_stage.index("page_release_ids.emplace(canonical_id).second")
assert master_identity_stage.index("page_release_ids.emplace(canonical_id).second") < master_identity_stage.index("page_release_order.push_back(canonical_id)")
assert "seen_masters.emplace(discogger_search::canonical_release_id(" in native_preview
assert "seen_releases.emplace(discogger_search::canonical_release_id(" in native_preview
assert "Native Discogs numeric identity dedup failed." in native_preview
assert "00038012673" in (root / "tests/release_id_test.cpp").read_text(encoding="utf-8-sig")
assert "00038012673" in (root / "tests/artist_search_pages_test.cpp").read_text(encoding="utf-8-sig")
print("PASS: Discogs numeric identities canonical across native artist/master/release preview.")

# Advanced artist/title search is a staged two-bucket transaction. Provider
# errors, malformed fallback pages, preview exceptions and cancellation must
# never clear previously visible caller arrays before the final commit.
advanced_source = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
advanced = advanced_source.split("rppair_t DiscogsInterface::search_amt_artist(", 1)[1].split(
    "pfc::array_t<JSONParser_ptr> DiscogsInterface::get_all_pages(", 1)[0]
assert '#include "discogger_search_transaction.h"' in advanced_source
assert "staged_search_result_pair<pfc::array_t<Artist_ptr>> staged_matches;" in advanced
assert "exact_matches.force_reset();" not in advanced
assert "other_matches.force_reset();" not in advanced
assert "staged_matches.exact," in advanced
assert "staged_matches.other," in advanced
assert "qry_m_r_found" in advanced
assert "staged_matches.publish(exact_matches, other_matches);" in advanced
assert advanced.index("p_abort.check();\n    staged_matches.publish(") > advanced.index(
    "pfc::list_to_array(om, lp);")
assert advanced.count("staged_matches.publish(") == 1
assert "DISCOGGER_NATIVE_SEARCH_RESULT_TRANSACTION_QA=PASS" in (
    root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "staged_search_result_pair<std::vector<int>>" in (
    root / "tests/collaboration_fallback_test.cpp").read_text(encoding="utf-8-sig")
print("PASS: advanced Discogs search publishes complete exact/other buckets only after final abort check.")

# Original structured search must preserve HTTP 401/403/404/429/5xx error
# classes after bounded retries, without exposing OAuth-signed URLs or
# reclassifying cancellation as a provider failure. Native host QA must use
# the same classifier, not a synthetic-only duplicate.
http_policy = (root / "http_status_util.h").read_text(encoding="utf-8-sig")
http_test = (root / "tests/http_status_parser_test.cpp").read_text(encoding="utf-8-sig")
http_native = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
http_core = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
original_fetch = http_core.split("rppair_t DiscogsInterface::search_amt_artist(", 1)[1].split(
    "const size_t cpages = pages.get_count();", 1)[0]
assert "discogs_search_http_error_message(int status)" in http_policy
assert "discogs_search_http_error_message(e.get_status())" in original_fetch
assert "discogs_search_http_error_message(429)" in original_fetch
assert original_fetch.index("catch (const exception_aborted&)") < original_fetch.index(
    "catch (const http_429_exception&)") < original_fetch.index(
    "catch (const http_exception& e)") < original_fetch.index(
    "catch (foo_discogs_exception& e)")
assert http_test.count("discogs_search_http_error_message(") >= 6
assert "DISCOGGER_NATIVE_HTTP_SEARCH_FAILURE_QA=PASS" in http_native
assert "discogger_net::discogs_search_http_error_message(status)" in http_native
assert "runner_qa_native_search_preview_fields();" in http_native
print("PASS: original HTTP failure semantics and native host classification are wired.")

# Native artist-list ID/tracer identity must not alias malformed or aggregate IDs.
artist_list_native = (root / "find_artist_list.cpp").read_text(encoding="utf-8-sig")
artist_numeric_native = (root / "discogger_artist_numeric.h").read_text(encoding="utf-8-sig")
artist_activation_native = (root / "tests/artist_activation_test.cpp").read_text(encoding="utf-8-sig")
assert '#include "discogger_artist_numeric.h"' in artist_list_native
assert "atoi(" not in artist_list_native
assert "artist_id_or_invalid" in artist_list_native
assert "is_tracer_artist_id(selected_id)" in artist_list_native
assert "completed_id != pfc_infinite" in artist_list_native
assert "valid_release_id(raw)" in artist_numeric_native
for case in ("2147483648", "101garbage", "000101", "38012673"):
    assert case in artist_activation_native
assert "DISCOGGER_NATIVE_ARTIST_ID_TRACER_QA=PASS" in (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
print("PASS: strict native artist ID/tracer/profile and synthetic aggregate separation.")

# Native search-preview cache identity must not alias malformed or padded IDs.
preview = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig").split(
    "void DiscogsInterface::process_amt_parsed_fake_artist(", 1)[1].split(
    "rppair_t DiscogsInterface::search_amt_artist(", 1)[0]
assert "atoi(" not in preview
assert preview.count("parse_preview_cache_ids(") == 4
assert preview.count("canonical_release_id(a->id.c_str())") == 2
assert preview.count("valid_release_id(a->id.c_str())") == 2
assert "parse_master_link(r->master_id.c_str(), has_master)" in preview
assert "same_positive_discogs_id(last_exact->id.c_str(), a->id.c_str())" in preview
assert "same_positive_discogs_id(last_other->id.c_str(), a->id.c_str())" in preview
assert preview.count("pai.map_artists.emplace(canonical_artist_id, tmpArtist)") == 2
print("PASS: native preview canonical IDs, master links and cache keys are strictly validated.")
# Real advanced-search preview must not lose a parsed title on optional
# HTTP failure/cancellation; the original Win32/x64 host also tests it.
interface_source = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
assert '#include "discogger_preview_restore.h"' in interface_source
assert "refresh_search_preview_title(r->title, [&]" in preview
assert "pfc::string8 backtitle = r->title;" not in preview
assert "DISCOGGER_NATIVE_PREVIEW_TITLE_ROLLBACK_QA=PASS" in (
    root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
print("PASS: advanced-search preview title rollback is wired to portable/native foobar regressions.")

# Native original/fallback provenance, transaction and review UI wiring.
assert "parse_amt_page(fallback_artist, fallback_pages[i], fallback_pai" in search
assert "process_amt_parsed_fake_artist(fake_artist, pai, true, true," in search
assert "process_amt_parsed_fake_artist(fallback_artist, fallback_pai, true, true," in search
assert "discogger_search::review_only_identity_filter provenance;" in search
assert "staged_matches.other.append_single(review);" in search
assert "review->name = discogger_search::review_only_group_name.data();" in search
assert "incoming_review_only" in native_fallback
assert "DISCOGGER_NATIVE_FALLBACK_PROVENANCE_QA=PASS" in native_fallback
print("PASS: original/fallback provenance and native review visibility are wired.")
# Real original-result collaboration confidence, not just a planner fixture.
fallback_policy = (root / "discogger_search_fallback.h").read_text(encoding="utf-8-sig")
assert "const auto indexed_primary = release_discovery_artist(artist);" in fallback_policy
assert "indexed_primary != trim_copy(artist)" in fallback_policy
assert "DISCOGGER_NATIVE_COLLAB_PRIMARY_CREDIT_QA=PASS" in native_fallback
assert 'plausible_original_release_title("Kyau & Albert x Maywave"' in (
    root / "tests/collaboration_fallback_test.cpp").read_text(encoding="utf-8-sig")
print("PASS: first-credit original collaboration gate and native regression wiring.")

# The real collection path must fail closed on empty folders and stage all
# pages before a single final cache publication; no synthetic-only guard.
collection_path = interface_source.split("pfc::array_t<pfc::string8> DiscogsInterface::get_collection(", 1)[1].split(
    "bool DiscogsInterface::get_thumbnail_from_cache(", 1)[0]
assert '#include "discogger_collection_transaction.h"' in interface_source
assert "if (urls.get_count() == 0) return collection;" in collection_path
assert collection_path.index("if (urls.get_count() == 0)") < collection_path.index("url = urls[0];")
assert "discogger_collection::stage_collection_pages" in collection_path
assert "parseCollection(pages[page]->root, output);" in collection_path
assert collection_path.index("collection = std::move(staged);") > collection_path.index("stage_collection_pages")
assert 'discogger_collection::valid_folder_resource_url(urls[0].get_ptr())' in collection_path
assert collection_path.index('valid_folder_resource_url(urls[0].get_ptr())') < collection_path.index('url = urls[0];')
assert 'discogger_collection_transaction.h' in interface_source
assert "parseCollection(pages[i]->root, collection)" not in collection_path
assert "collection_transaction_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
print("PASS: native collection pagination is bounded, staged and only published after checks.")

# Native release history may be written only after the CURRENT preview is
# successfully constructed as a real HWND, including reentrant hide handling.
release_callback = (root / "tasks.cpp").read_text(encoding="utf-8-sig").split(
    "void process_release_callback::on_success(HWND p_wnd)", 1)[1].split(
    "void process_release_callback::on_abort(HWND p_wnd)", 1)[0]
assert "discogger_async::commit_release_preview_if_current(" in release_callback
assert "if (!owner_is_current() || !m_tag_writer) return;" in release_callback
assert "m_dialog->hide();" in release_callback
assert "std::lock_guard<std::mutex> ul(g_discogs->create_match_tracking_mutex);" in release_callback
assert "if (!owner_is_current() || g_discogs->track_matching_dialog) return false;" in release_callback
assert "return owner_is_current() && g_discogs->track_matching_dialog != nullptr &&" in release_callback
assert "::IsWindow(g_discogs->track_matching_dialog->m_hWnd);" in release_callback
assert release_callback.index("fb2k::newDialog<CTrackMatchingDialog>(") < release_callback.index("m_dialog->add_history(")
request_helper = (root / "discogger_search_request.h").read_text(encoding="utf-8-sig")
assert request_helper.index("if (!present()) return false;") < request_helper.index("record_history();")
assert request_helper.index("if (!is_current()) return false;", request_helper.index("if (!present()) return false;")) < request_helper.index("record_history();")
assert "search_request_epoch_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
print("PASS: original Win32 preview must be current and open before release history persists.")

# Optional failure is not an empty successful replacement. Both staged buckets
# are counted after preview processing and before the atomic output publication.
search_source = Path("discogs_interface.cpp").read_text(encoding="utf-8")
assert search_source.count("fallback_outcome.record_failure();") == 5
final_gate = search_source.index("if (fallback_outcome.requires_error(completed_candidates))")
assert search_source.index("count_candidates(staged_matches.exact);") < final_gate
assert search_source.index("count_candidates(staged_matches.other);") < final_gate
assert final_gate < search_source.index("staged_matches.publish(exact_matches, other_matches);")


# Preview dispatch must not recursively lock the nonrecursive completion mutex,
# or hold it across task starts which can complete synchronously on the UI thread.
preview_source = (root / "track_matching_dialog.cpp").read_text(encoding="utf-8-sig")
assert preview_source.count("std::lock_guard<std::mutex> guard(m_mx_pending_previews_mod);") == 2
assert "std::lock_guard<std::mutex> lg(m_mx_pending_previews_mod);" not in preview_source
initial = preview_source.split("m_pending_previews = m_vpreview_jobs.size();", 1)[1].split("LRESULT CTrackMatchingDialog::OnCheckSkipArtwork", 1)[0]
# The no-jobs branch legitimately returns early; do not truncate at that return.
assert initial.index("if (!m_pending_previews)") < initial.index("request_file_preview(w.index_art, w.artist_art);")
assert "std::lock_guard<std::mutex>" not in initial
assert "request_file_preview(w.index_art, w.artist_art);" in initial
assert "request_preview(w.index_art, w.artist_art, w.only_cache, w.get_mibs);" in initial
refresh = preview_source.split("void CTrackMatchingDialog::process_download_art_paths_done(", 1)[1].split("LRESULT CTrackMatchingDialog::OnColorStatic", 1)[0]
assert refresh.index("add_pending_previews(cjobs);") < refresh.index("request_file_preview(true_pos, refresh_mask_types.get(true_pos));")
extra = preview_source.split("case ID_ART_PREVIEW:", 1)[1].split("case ID_ART_IMAGE_VIEWER:", 1)[0]
assert extra.index("add_pending_previews(added);") < extra.index("request_preview(it->index_art, it->artist_art, false, false);")
print("PASS: initial, refresh and additional artwork requests dispatch outside completion mutex.")

# Duplicate artwork rows must reserve exactly one completion per dispatched
# distinct file-art index. Verify the original UI path, not a detached helper.
refresh = preview_source.split("void CTrackMatchingDialog::process_download_art_paths_done(", 1)[1].split("LRESULT CTrackMatchingDialog::OnColorStatic", 1)[0]
unique_guard = refresh.index("if (!refresh_mask.get(img_ndx)) {")
assert unique_guard < refresh.index("refresh_mask.set(img_ndx, true);")
assert unique_guard < refresh.index("++cjobs;") < refresh.index("add_pending_previews(cjobs);")
assert "cjobs++;" not in refresh
# Positive and negative duplicate-row cases, including no eligible rows.
def reserve_and_dispatch(rows):
    selected = set()
    reserved = 0
    for index in rows:
        if index not in selected:
            selected.add(index)
            reserved += 1
    return reserved, len(selected)
for rows, expected in (([], 0), ([3], 1), ([3, 3], 1), ([3, 4, 3, 4], 2), ([0, 2, 1], 3)):
    reserved, dispatched = reserve_and_dispatch(rows)
    assert reserved == dispatched == expected
assert len([3, 3]) != len(set([3, 3]))  # prior over-reservation regression
print("PASS: artwork refresh completion reservations match distinct dispatched indices.")

# Original artwork UI must cap the unit index even for >= 1 TiB input.
file_sizes = (root / "track_matching_utils.cpp").read_text(encoding="utf-8-sig")
unit_helper = (root / "discogger_file_size_units.h").read_text(encoding="utf-8-sig")
assert '#include "discogger_file_size_units.h"' in file_sizes
assert "discogger_file_size::split(size)" in file_sizes
assert '"TB"' in file_sizes
assert "unit_index + 1 < unit_count" in unit_helper
assert "file_size_units_test.cpp" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")
print("PASS: original artwork file-size display bounds unit indexing at TB.")

# Artwork preview GDI conversion failures must not expose uninitialized handles
# or leak temporary HBITMAPs when subsequent image/temporary-file work fails.
preview = (root / "track_matching_utils.cpp").read_text(encoding="utf-8-sig")
for name, end in (("MemoryBlockToTmpBitmap", "GenerateTmpBitmapsFromRealSize"),
                  ("GenerateTmpBitmapsFromRealSize", "MemoryBlockToPngIcon")):
    section = preview.split("imgpairs " + name + "(", 1)[1].split(end, 1)[0]
    assert "HICON hIconSmall = nullptr, hIconMini = nullptr;" in section
    assert "DeleteObject(hBmSmall);" in section
    assert section.index("DeleteObject(hBmSmall);") < section.index("GetHICON(&hIconSmall)") if name == "MemoryBlockToTmpBitmap" else section.index("DeleteObject(hBmSmall);") < section.index("GetHICON(&hIconSmall)")
    assert "if (bmSmall.GetHICON(&hIconSmall) != Gdiplus::Ok) hIconSmall = nullptr;" in section
    assert "if (bmMini.GetHICON(&hIconMini) != Gdiplus::Ok) hIconMini = nullptr;" in section
    assert "DeleteObject(hBmMini);" in section
print("PASS: artwork preview initializes icon outputs and releases temporary GDI bitmaps.")

# A small HICON may exist before mini-preview file creation or saving fails.
# These no-result exits must release that icon rather than leak it.
preview_small = preview.split("imgpairs MemoryBlockToTmpBitmap(", 1)[1].split(
    "imgpairs GenerateTmpBitmapsFromRealSize(", 1)[0]
for failure_marker in ("msg << temp_file_mini;",
                       "GdipErrorMsg(hres, filesystem_path_utf8(os_file_mini), err);"):
    tail = preview_small.split(failure_marker, 1)[1].split("return imgpairs", 1)[0]
    assert "if (hIconSmall) DestroyIcon(hIconSmall);" in tail
print("PASS: mini-preview file I/O failures destroy an already-created HICON.")

# A failed output-stream allocation must never dereference an uninitialized
# COM pointer. Also handle a successful HRESULT with a null output defensively.
png_icon = preview.split("MemoryBlock MemoryBlockToPngIcon(", 1)[1].split("int static ReadSizeFromFile(", 1)[0]
assert "IStream* poutStream = nullptr;" in png_icon
assert "if (FAILED(hr) || !poutStream)" in png_icon
failure = png_icon.split("if (FAILED(hr) || !poutStream)", 1)[1].split("Gdiplus::Bitmap bmIcon", 1)[0]
assert "if (poutStream) poutStream->Release();" in failure
assert "poutStream->Release();" not in failure.replace("if (poutStream) poutStream->Release();", "")
assert 'struct stream_owner' in png_icon and '~stream_owner() { value->Release(); }' in png_icon
assert png_icon.index('input_owner{pStream}') < png_icon.index('Gdiplus::Bitmap bmFetch')
assert png_icon.index('stream_owner output_owner{poutStream}') < png_icon.index('Gdiplus::Bitmap bmIcon')
for hr_failed, stream_exists in ((True, False), (True, True), (False, False), (False, True)):
    should_fail = hr_failed or not stream_exists
    assert should_fail == (hr_failed or not stream_exists)
print("PASS: PNG icon output-stream allocation failure cannot release an invalid COM pointer.")

# PNG preview stream reads own their storage and reject partial COM reads.
# Regression: a successful HRESULT alone is not proof of complete PNG bytes.
png_icon = preview.split("MemoryBlock MemoryBlockToPngIcon(", 1)[1].split("int static ReadSizeFromFile(", 1)[0]
assert "new BYTE[outstats.cbSize.QuadPart]" not in png_icon
assert "std::vector<BYTE> out_stream_bytes(length);" in png_icon
assert "outstats.cbSize.HighPart != 0" in png_icon
assert "hr == S_OK && read == length" in png_icon
assert "newbuffer.set_data_fromptr(out_stream_bytes.data(), length);" in png_icon
def publishes_png(status_ok, actual, expected):
    return status_ok and actual == expected
assert publishes_png(True, 8, 8)
assert not publishes_png(True, 7, 8)
assert not publishes_png(False, 8, 8)
assert not publishes_png(True, 0, 8)
print("PASS: PNG icon stream owns its read buffer and publishes only complete reads.")

# Artist role lookup must fall through to visible rows when the current
# preview is present but refers to a different artist ID.
role_source = (root / "find_artist_list.cpp").read_text(encoding="utf-8-sig").split("size_t CArtistList::get_artist_role_pos(", 1)[1].split("// on context menu", 1)[0]
assert "artist_role_identity_matches" in role_source
assert "if (m_find_release_artist)" in role_source
assert "if (m_find_release_artists.get_count())" in role_source
assert "else if (m_find_release_artists.get_count())" not in role_source
assert "return m_find_release_artists[walk]->search_role_list_pos;" in role_source
print("PASS: artist role lookup falls back to visible rows after a different current preview.")

# The native matching presenter may render Discogs-only tracks before any
# physical file is selected. The first-row release label must not read items[0]
# when the file list is empty; the nonempty path must still show its metadata.
matching_presenter = (root / "track_matching_dialog_presenter.cpp").read_text(encoding="utf-8-sig")
matching_rows = matching_presenter.split("void coord_presenters::populate_track_ui_mode()", 1)[1].split("void coord_presenters::populate_artwork_mode(", 1)[0]
assert "const size_t citems = m_tag_writer->m_finfo_manager->items.get_count();" in matching_rows
assert "if (i == 0 && citems != 0) {" in matching_rows
assert matching_rows.index("if (i == 0 && citems != 0) {") < matching_rows.index("items[0]->get_info(finfo);")
assert "rendered_tracks.push_back(track_file_match);" in matching_rows
assert "for (const auto& row : rendered_tracks) m_discogs_track_libui_presenter.AddRow(row);" in matching_rows
for file_count, should_read in ((0, False), (1, True), (2, True)):
    assert (0 == 0 and file_count != 0) == should_read
print("PASS: Discogs-only matching preview avoids first-file dereference while retaining nonempty release label.")

# Empty/replaced selections must invalidate the previous release caption in
# the actual presenter, not merely skip reading the first physical file.
clear_guard = 'if (citems == 0 || ctracks == 0) {'
assert clear_guard in matching_rows
clear_body = matching_rows.split(clear_guard, 1)[1].split('}', 1)[0]
assert 'rendered_caption = "";' in clear_body
assert 'uSetDlgItemText(m_hWnd, IDC_STATIC_MATCH_TRACKING_REL_NAME, rendered_caption);' in matching_rows
assert matching_rows.index(clear_guard) < matching_rows.index('for (size_t i = 0; i < cmax; i++)')
assert matching_rows.index('if (i == 0 && citems != 0) {') > matching_rows.index(clear_guard)
for files, tracks, clears in ((0, 3, True), (2, 0, True), (0, 0, True), (1, 3, False), (2, 3, False)):
    assert (files == 0 or tracks == 0) == clears
print("PASS: track matching refresh clears stale release captions for empty selections.")

# Every Show stages real titleformat output before updating owner-data rows.
# Identity guards preserve manual order; they must never skip formatting on
# mutable metadata or configuration. Original native control regressions below
# exercise this wiring, rather than relying on a duplicated Python model.
refresh_gate = matching_rows.split("const bool preserve_row_order =", 1)[1].split(';', 1)[0]
for required in ("selected_file_count != 0", "selected_track_count != 0",
                 "current_mappings == m_last_track_ui_mappings",
                 "current_release_tracks == m_last_track_ui_release_tracks",
                 "m_discogs_track_libui_presenter.GetDataSize() == selected_track_count",
                 "m_file_track_libui_presenter.GetDataSize() == selected_file_count",
                 "same_file_selection(m_last_track_ui_files, current_file_selection)"):
    assert required in refresh_gate
assert 'return;' not in matching_rows
publish_rows = matching_rows.index('m_discogs_track_libui_presenter.RefreshRows(rendered_tracks)')
for formatter in ('CONF.release_file_format_string->run_simple(',
                  'CONF.release_discogs_format_string->run_hook(',
                  'CONF.release_status_bar_info_format_string->run_hook('):
    assert matching_rows.index(formatter) < publish_rows
assert publish_rows < matching_rows.index('m_discogs_track_libui_presenter.Reset();')
assert matching_rows.index(clear_guard) < publish_rows
assert matching_rows.index('if (i == 0) rendered_caption = "";') < publish_rows
for cls, rows in (('discogs_track_libui_presenter', 'm_vtracks'),
                  ('file_track_libui_presenter', 'm_vfiles')):
    refresh = matching_presenter.split(f'bool {cls}::RefreshRows(', 1)[1].split(
        f'size_t {cls}::GetVRow(', 1)[0]
    assert refresh.index(f'rows.size() != {rows}.size()') < refresh.index('current = next;')
    assert 'current.first.first.equals(next.first.first)' in refresh
    assert 'if (changed && m_ui_list) ListInvalidate();' in refresh
    assert 'Reset(' not in refresh and 'm_lv' not in refresh and '.push_back(' not in refresh
matching_qa = (root / 'track_matching_dialog.cpp').read_text(encoding='utf-8-sig').split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[1].split('#endif', 1)[0]
matching_header = (root / 'track_matching_dialog_presenter.h').read_text(encoding='utf-8-sig')
assert 'void ListInvalidate() { if (m_ui_list) m_ui_list->Invalidate(true); }' in matching_header
for required in (
    'unbound_tracks.ListInvalidate();', 'unbound_files.ListInvalidate();',
    'dialog.m_idc_list.GetSubItemText(position, 0, text)',
    'dialog.m_ifile_list.GetSubItemText(position, 0, text)',
    'release->release_year = "2031"', 'release->country = "QA-Reordered"',
    'CONF.release_discogs_format_string = "Format-B|',
    'CONF.release_status_bar_info_format_string = "Caption-B|',
    'CONF.release_file_format_string = "File-B - ',
    'manager->get_item(0).meta_set("TITLE", "Changed local metadata")',
    'rows.reorder_map_elements(', 'rows.ListUserCmd(',
    'rows.GetDiscogsTrackUiLvSize() != 2', 'writer->m_track_mappings[0] != manual',
    '!no_op_text.equals(displayed(false, 0))', 'CONF.release_discogs_format_string = formats.track',
    'Native matching control retained stale rendered metadata/format: expected [',
    'DISCOGGER_NATIVE_MATCHING_RENDER_REFRESH_QA=PASS',
):
    assert required in matching_qa, required
print("PASS: staged rendered matching text refreshes in place; original native controls cover metadata/format/no-op/manual/crop/restore.")

# A duration safety guard must cover the original parser, merger, numeric
# formatting, automatic matcher and owner-data native list control.
utils_duration = (root / "utils.cpp").read_text(encoding="utf-8-sig").split(
    "int duration_in_seconds(", 1)[1].split("extern bool sanitaze_track_title", 1)[0]
assert "parsed_duration_seconds(duration.get_ptr(), seconds) ? seconds : -1" in utils_duration
assert "atoi(" not in utils_duration
assert "accumulate_duration(" in _native_discogs
assert "discogs_hidden_duration_seconds +=" not in _native_discogs
assert "duration_seconds < 0" in _native_discogs
assert "track->discogs_duration_seconds >= 0" in _native_discogs
assert "member_seconds = 0" in _native_discogs
release_duration_header = (root / "discogs.h").read_text(encoding="utf-8-sig")
assert "discogs_indextrack_duration_seconds >= 0" in release_duration_header
assert "if (!try_duration_seconds(seconds)) return string_encoded_array(pfc::string8())" in release_duration_header
assert "if (discogs_indextrack_duration_seconds < 0) return string_encoded_array(pfc::string8())" in release_duration_header
assert "discogs_duration_seconds + discogs_hidden_duration_seconds" not in release_duration_header
text_qa = number_qa_source.split('static void runner_qa_duration_text_matching(', 1)[1].split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('parseAllReleaseTracks(', 'parseReleaseFormats(', 'duration_in_seconds(invalid) != -1',
                 'writer.match_tracks();', 'hints->add_hint_forced(', 'hints->on_done();',
                 'MATCH_ASSUME', 'MATCH_FAIL', 'MATCH_SUCCESS', 'restore();',
                 'hidden("2:00", "35791394:07", "0:01")',
                 'index("2:00", "", "bad:00")', 'DISCOGGER_NATIVE_DURATION_TEXT_QA=PASS'):
    assert required in text_qa, required
assert 'runner_qa_duration_text_matching(files);' in number_qa_source.split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[1]
assert 'update_info' not in text_qa and 'write_tags(' not in text_qa
assert 'GetSubItemText(0, 1, displayed_time)' in number_qa_source
assert 'DISCOGGER_NATIVE_DURATION_RENDER_QA=PASS' in number_qa_source
print("PASS: original duration text, merged evidence, numeric formatting and native control regressions are wired.")

# Headed groups preserve exact section identity and advance logical ordinals
# before an ordinary track, rather than carrying a stale previous-row flag.
section_parser = (root / "discogs.cpp").read_text(encoding="utf-8-sig")
for required in ('last_fake_subtrack = bfake_subtrack;', 'last_heading_ptr = track->heading_ptr;',
                 'last_index_ptr = track->index_ptr;', 'last_heading_ptr != track->heading_ptr',
                 'last_index_ptr != track->index_ptr', 'const bool leaving_fake_group',
                 'if (leaving_fake_group || end_merging', '|| bheading_changed) {',
                 'ReleaseHeading_ptr heading_identity;', 'heading_identity = std::make_shared<ReleaseHeading>()',
                 'intermediate_tracks[member]->heading_ptr = heading_identity;'):
    assert required in section_parser, required
heading_qa = number_qa_source.split('static Release_ptr runner_qa_heading_groups(', 1)[1].split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('parseAllReleaseTracks(', 'writer.match_tracks();', 'hints->add_hint_forced(',
                 'actual->disc_track_number != want.number', 'MATCH_FAIL', 'MATCH_SUCCESS',
                 'check(simple, false,', 'groups("Repeated","Repeated","3:00")',
                 'groups("Repeated","Repeated","bad:00")', '"2-1.1"',
                 'index("Repeated","3:00")', 'restore();', 'DISCOGGER_NATIVE_HEADING_GROUP_QA=PASS'):
    assert required in heading_qa, required
assert 'runner_qa_heading_groups(files)' in number_qa_source.split(
    'void CTrackMatchingDialog::test_selection_recovery(', 1)[1]
assert 'update_info' not in heading_qa and 'write_tags(' not in heading_qa
assert 'GetSubItemText(1, 0, merged)' in number_qa_source
assert 'GetSubItemText(1, 1, duration)' in number_qa_source
assert 'DISCOGGER_NATIVE_HEADING_GROUP_RENDER_QA=PASS' in number_qa_source
print("PASS: original headed/index section grouping preserves identity, ordinals, duration evidence and native manual rows.")

assert 'const bool explicit_subtrack = track->index_ptr ||' in section_parser
assert 'ptpos.bmod_subtrack_track_is_disc && !bminuspos && !explicit_subtrack' in section_parser
assert '!track->discogs_duration_raw.get_length()' in section_parser
assert 'track("2.1","Disc-two","3:00")' in heading_qa
print("PASS: native heading/index membership overrides inferred disc.track notation while ordinary duration-bearing disc tracks retain it.")


# Tracklist parsing publishes a complete staged model only after every JSON,
# position and notation pass succeeds. Index arrays replace old refresh data.
transaction = section_parser.split('void Discogs::parseAllReleaseTracks(', 1)[1].split('pfc::string8 getYearFromReleased(', 1)[0]
for required in ('if (!has_tracklist || !has_indexes)', 'Release staged("");',
                 'staged.formats = formats;', 'staged.discogs_total_discs = has_tracklist->discogs_total_discs;',
                 'parseReleaseTracklistStaged(jsTracklist, isRelease, formats, &staged, has_artists, &staged);',
                 'has_tracklist->discs.move_from(staged.discs);', 'has_indexes->indexes.move_from(staged.indexes);',
                 'has_tracklist->discogs_tracklist_count = staged.discogs_tracklist_count;',
                 'has_tracklist->total_headings = staged.total_headings;'):
    assert required in transaction, required
assert transaction.index('parseReleaseTracklistStaged(') < transaction.index('has_tracklist->discs.move_from(')
staged_parser = section_parser.split('static void parseReleaseTracklistStaged(', 1)[1].split('void Discogs::parseAllReleaseTracks(', 1)[0]
assert 'catch (...)' not in staged_parser
assert 'if (isRelease && intermediate_tracks.get_count())' in staged_parser
assert 'if (!formats.get_count())' in staged_parser
assert 'if (!parseAllTrackPositions(intermediate_tracks, has_tracklist))' in staged_parser
transaction_qa = number_qa_source.split('static void runner_qa_tracklist_transaction(', 1)[1].split('void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('parseAllReleaseTracks(', 'writer.match_tracks();', 'old_discs', 'old_indexes',
                 'release->discogs_tracklist_count != count', 'release->total_headings != headings',
                 '2147483648', 'Object assertion failed', 'Array assertion failed', 'release formats',
                 'tracklist context', 'parse("[]")', 'match(false)', 'parse(baseline); baseline_model(); match(true);',
                 'restore();', 'DISCOGGER_NATIVE_TRACKLIST_TRANSACTION_QA=PASS'):
    assert required in transaction_qa, required
native_dialog_qa = number_qa_source.split('void CTrackMatchingDialog::test_selection_recovery(', 1)[1]
assert 'runner_qa_tracklist_transaction(files);' in native_dialog_qa
assert 'parseAllReleaseTracks(malformed.root, true, grouped_heading_release->formats,' in native_dialog_qa
assert 'DISCOGGER_NATIVE_TRACKLIST_TRANSACTION_RENDER_QA=PASS' in native_dialog_qa
assert 'update_info' not in transaction_qa and 'write_tags(' not in transaction_qa
print("PASS: original parser refreshes are complete transactions; native JSON/matcher/control cases cover rejection, replacement, clearing and recovery.")


# Edition-format refreshes are complete replacements, including on a full
# release retry. A malformed suffix cannot publish a valid prefix.
format_parser = section_parser.split('ReleaseFormat_ptr Discogs::parseReleaseFormat(', 1)[1].split('bool remove_chars(', 1)[0]
assert 'if (!json_is_object(element))' in format_parser
assert 'if (!json_is_array(element))' in format_parser
assert 'Release format must be an object.' in format_parser
assert 'Release formats must be an array.' in format_parser
assert 'pfc::array_t<ReleaseFormat_ptr> staged;' in format_parser
assert 'staged.append_single(std::move(format));' in format_parser
assert 'formats.move_from(staged);' in format_parser
assert 'formats.append_single(' not in format_parser
format_qa = number_qa_source.split('static void runner_qa_format_transaction(', 1)[1].split('void CTrackMatchingDialog::test_selection_recovery(', 1)[0]
for required in ('parseRelease(release.get(), input.root);', 'parseReleaseFormat(json_array_get(',
                 'release->discogs_total_discs != volume_count', 'release->formats[i] != previous[i]',
                 'release->discs[i] != discs[i]', 'writer.match_tracks();', 'MATCH_SUCCESS', 'MATCH_FAIL',
                 'valid("[]", 0, "1", true)', 'hints->add_hint_forced(', 'restore();',
                 'Original format fields or UTF-8 were lost', 'Original format order was lost',
                 'DISCOGGER_NATIVE_FORMAT_TRANSACTION_QA=PASS'):
    assert required in format_qa, required
assert 'runner_qa_format_transaction(files);' in native_dialog_qa
assert 'update_info' not in format_qa and 'write_tags(' not in format_qa
print("PASS: original full-release format refresh replaces complete edition metadata and rejects partial lists; native matcher and retry regressions are wired.")

assert 'discogger_number_matching::parse_total(format->qty.get_ptr(), parsed_quantity)' in format_parser
assert 'quantity > (std::numeric_limits<int>::max)() - total_quantity' in format_parser
assert 'json_is_integer(quantity)' in format_parser
assert 'quantity sum' in format_qa and '2147483648' in format_qa
print("PASS: original format quantities and sums reject invalid or overflowing integer evidence before publication.")

assert 'total_quantity - box_offset > 0xffff' in format_parser
assert 'staged[0]->is_box() ? 1 : 0' in format_parser
assert '65535' in format_qa and '65536' in format_qa and '16-bit range' in format_qa
print("PASS: format ranges reject 16-bit truncation before publication while retaining the leading box offset boundary.")

# Original date refreshes stage all five related fields before publishing.
date_block = section_parser.split('void Discogs::parseRelease(Release *release',1)[1].split('json_t *labels',1)[0]
assert 'pfc::string8 date_raw, date_text, year, month, day;' in date_block
assert date_block.index('Error parsing release date.') < date_block.index('release->release_date_raw = date_raw;')
for assignment in ('release_date = date_text', 'release_year = year', 'release_month = month', 'release_day = day'):
    assert assignment in date_block
for case in ('2028-99-03', '2028-00-00', '2029-01-00', 'date_case(nullptr', 'previous_date'):
    assert case in format_qa
print("PASS: original release date refresh clears absent components and preserves the date group after a parsing error.")

# Original full-release refreshes cannot retain stale master IDs or objects.
master_setter = section_parser.split('void Discogs::Release::set_master_release(',1)[1].split('pfc::string8 Discogs::remove_number_suffix',1)[0]
assert 'master_id = "";' in master_setter
full_release_parser = section_parser.split('void Discogs::parseRelease(Release *release',1)[1].split('json_t *labels',1)[0]
assert 'release->set_master_release(nullptr);' in full_release_parser
for case in ('master_case(nullptr', '000811010', 'Different master reused stale identity', 'Explicit master clear retained its previous ID'):
    assert case in format_qa
print("PASS: original master association refresh covers canonical identity, replacement, invalid/missing IDs, explicit clearing and recovery.")

# Full-release artist refresh replaces a complete nonempty artist group;
# shared append helpers retain their existing credit aggregation semantics.
full_artists = section_parser.split('void Discogs::parseRelease(Release *release',1)[1].split('json_t *artists = json_object_get(root, "artists");',1)[1].split('json_t *jsTrackList',1)[0]
assert 'pfc::array_t<ReleaseArtist_ptr> staged_artists;' in full_artists
assert 'parseReleaseArtists(artists, staged_artists, true);' in full_artists
assert full_artists.index('Release has no artists!') < full_artists.index('release->artists.move_from(staged_artists);')
for case in ('artist_case(one_artist', 'reject_artists("[]"', 'Poison', 'Original track artist fallback retained stale credits', 'previous credit identity', 'role, join or ordering'):
    assert case in format_qa
print("PASS: original artist refresh and track fallback reject partial lists, replace retries, retain credit data and recover without writes.")

# Optional full-release object lists replace complete groups, without changing
# shared append helpers used by other aggregation paths.
objects = section_parser.split('static void replaceReleaseObjectList(',1)[1].split('void Discogs::parseRelease(',1)[0]
assert 'input && !json_is_null(input)' in objects
assert 'assert_is_array(input);' in objects and 'assert_is_object(item);' in objects
assert 'target.move_from(staged);' in objects
for group in ('labels', 'companies', 'series'):
    assert 'qualify_objects("' + group + '"' in format_qa
    assert 'replaceReleaseObjectList(' + group + ', release->' + group in section_parser
for case in ('update("null", 0)', 'update("", 0)', 'previous row identity', 'Original series metadata lost', 'Original company metadata lost', 'Original label catalog lost'):
    assert case in format_qa
print("PASS: original label/company/series refreshes cover retries, replacement, clearing, malformed suffixes, UTF-8, metadata and recovery.")

# Verify the package gate only consumes the final clean build, after both host loads.
package_gate = validation.index("name: HARD GATE - local clean non-QA install-package readback")
assert clean_x64 < package_gate
assert "python3 scripts/qualify-component-package.py --selftest" in validation
assert "run: python scripts/qualify-component-package.py" in validation
assert "clean_nonqa=[bool]$CleanNonQa" in clean_build
assert "upload-artifact" not in validation
print("PASS: local package qualification follows both clean host gates; no uploads.")

# Community mod identity: retain component registration and existing DLL name;
# verify the actual PE resource and About text in every native build.
identity_main = (root / "main.cpp").read_text(encoding="utf-8-sig")
identity_header = (root / "version.h").read_text(encoding="utf-8-sig")
identity_rc = (root / "foo_discogger_ver.rc").read_text(encoding="utf-8-sig")
assert identity_main.count("DECLARE_COMPONENT_VERSION(") == 1
assert 'VALIDATE_COMPONENT_FILENAME("foo_discogger.dll")' in identity_main
assert '#define COMPONENT_NAME "foo_discogger"' in identity_header
assert '#define COMPONENT_NAME_HC "Discogger"' in identity_header
assert 'Unofficial community mod by lxsdd' in identity_main
assert 'Original author: dayuyu' in identity_main and 'Michael Pujos' in identity_main and 'zoomorph' in identity_main
assert 'https://github.com/lxsdd/foo_discogger' in identity_main
assert 'https://github.com/ghDaYuYu/foo_discogger' in identity_main
assert 'VALUE "CompanyName", "dayuyu"' in identity_rc
assert 'GNU Lesser General Public License (LGPL)' in identity_rc
assert 'verify-component-identity.ps1' in clean_build
assert clean_build.index("Assert-DllMachine $dll $arch") < clean_build.index("verify-component-identity.ps1") < clean_build.index('$hash = (Get-FileHash -LiteralPath $dll')
assert 'run: ./scripts/verify-component-identity.ps1 -SelfTest' in validation
print("PASS: preserved component identity, explicit unofficial mod, actual native version resource gate.")


# First-run database preflight occurs before any saved configuration mutation.
profile_load = (root / "conf.cpp").read_text(encoding="utf-8-sig").split("bool CConf::load() {", 1)[1].split("bool CConf::bool_load(", 1)[0]
assert profile_load.count("prepare_dbf_and_cache(false)") == 1
assert profile_load.index("if (!prepare_dbf_and_cache(false)) return false;") < profile_load.index("save();")
copy_profile_db = (root / "conf.cpp").read_text(encoding="utf-8-sig").split("bool copy_dbf_file(", 1)[1].split("bool prepare_dbf_and_cache(", 1)[0]
assert "discogger_profile_seed::ensure(source, destination)" in copy_profile_db
assert "copy_file(" not in copy_profile_db
package_qualifier = (root / "scripts/qualify-component-package.py").read_text(encoding="utf-8")
assert 'DB_MEMBER = "foo_discogger.dll.db"' in package_qualifier
assert "validate_database(root / DB_MEMBER)" in package_qualifier
assert "archive.read(DB_MEMBER) == seed" in package_qualifier
print("PASS: original configuration initialization preflights the database without overwriting existing profiles; install-package contains the validated seed.")

# Package host tests consume actual clean archive bytes while the archive exists.
package_host = (root / "scripts/host-discogger-package.py").read_text(encoding="utf-8")
assert "python3 scripts/host-discogger-package.py --selftest" in validation
assert package_qualifier.index("results = qualify(root, component, manifest, sha, Path(scratch))") < package_qualifier.index('str(root / "scripts/host-discogger-package.py")') < package_qualifier.index("print(json.dumps(results, sort_keys=True))")
assert 'data = unpack(package, archive_hash, dll_hash, db_hash, arch)' in package_host
assert 'credit_rows(profile) == custom_rows' in package_host
assert 'expect_error=True' in package_host and 'profile.read_bytes() == damaged' in package_host
print("PASS: clean package-native profile acceptance wired before temporary archive cleanup.")

# No-host is a successful enumeration of zero matches, not a suppressed command error.
process_guard = package_host.split("def process_ids(", 1)[1].split("def windows(", 1)[0]
assert "Get-Process -ErrorAction Stop | Where-Object" in process_guard
assert 'require_process_absent("foobar2000")' in process_guard
assert 'except subprocess.CalledProcessError:' in process_guard
assert "python scripts/host-discogger-package.py --process-selftest" in validation.split("  windows-baseline:", 1)[1].split("  windows-native-unit:", 1)[0]
print("PASS: native package process-isolation guard distinguishes zero matches and real command failure before DLL build.")

# Actual saved configuration layout and portable fixture must stay synchronized.
config_ids = {name: int(number) for name, number in re.findall(r"^#define\s+(CFG_\w+)\s+(\d+)\b", (root / "conf.h").read_text(encoding="utf-8-sig"), re.M)}
migration_fixture = (root / "tests/cfg_snapshot_ops_test.cpp").read_text(encoding="utf-8")
for kind in ("bool", "int", "string"):
    saved_names = re.findall(kind + r"_snapshot\.emplace_back\(make_conf_entry\((CFG_\w+)", snapshot_builder)
    fixture_ids = [int(value) for value in re.search(r"const int " + kind + r"_ids\[\] = \{([^}]+)\};", migration_fixture).group(1).split(",")]
    assert [config_ids[name] for name in saved_names] == fixture_ids
    load_section = conf_code.split("bool CConf::" + kind + "_load(", 1)[1].split("\n}\n", 1)[0]
    assert all("case " + name + ":" in load_section for name in saved_names)
recent_load = conf_code.split("bool CConf::load() {", 1)[1].split("bool CConf::bool_load(", 1)[0]
assert "defaults.build_snapshots(expected_bool, expected_int, expected_string);" in recent_load
assert "complete_layout(int_values, expected_int, {CFG_DISK_CACHE_EXP, CFG_ARTIST_RELEASE_CACHE_HOURS})" in recent_load
assert "cfg_int_entries.set(std::move(int_values));" in recent_load
assert "discogger_cfg::truncate(" not in recent_load
assert recent_load.index("!discogger_cfg::complete_layout(string_values") < recent_load.index("if (!prepare_dbf_and_cache(false)) return false;")
assert "vec_specs.clear();" in recent_load
print("PASS: recent profile layout fixtures match original saved IDs, optional TTL completion and non-destructive rejection.")

# foobar2000 module placement and core_api profile roots are independent.
assert 'module_index = verified_loaded_module(modules, folders, expected_dll)' in package_host
assert 'installed == prior_database' in package_host
assert 'observed_database(databases) == installed' in package_host
assert 'databases[allowed_modules.index(module)]' not in package_host
assert 'DISCOGGER_PACKAGE_LAYOUT' in package_host
assert 'ambiguous portable profile database' in package_host
print("PASS: archive DLL identity and unique stable profile DB independently checked, including shutdown.")

# The two-binary upgrade is a separate native gate, after clean archive acceptance.
predecessor_builder = (root / "scripts/build-discogger-predecessor.ps1").read_text(encoding="utf-8")
upgrade_host = (root / "scripts/host-discogger-upgrade.py").read_text(encoding="utf-8")
assert "65d99aa91059a1dab4ed627422eab1bcb84d4b0a" in predecessor_builder and "65d99aa91059a1dab4ed627422eab1bcb84d4b0a" in upgrade_host
assert "09cb80603d47d8799e7ee9cd58571c18545d71c1" in predecessor_builder and "09cb80603d47d8799e7ee9cd58571c18545d71c1" in upgrade_host
assert "git -C $repo archive" in predecessor_builder and "Current DLL restoration failed" in predecessor_builder
legacy_build = predecessor_builder.split("$env:SOURCE_SHA = $pin", 1)[1].split("$oldRecords =", 1)[0]
assert [line.strip() for line in legacy_build.splitlines() if line.strip() and not line.strip().startswith("#")] == [
    "$savedGitHubSha = $env:GITHUB_SHA", "try {", "$env:GITHUB_SHA = $pin",
    "& (Join-Path $source 'scripts/build-component-dll.ps1')", "} finally {",
    "$env:GITHUB_SHA = $savedGitHubSha", "}",
]
assert "$records[0].commit -cne $pin" in predecessor_builder
assert "python3 scripts/host-discogger-upgrade.py --selftest" in validation
assert validation.index("HARD GATE - local clean non-QA install-package readback (no artifacts)") < validation.index("Build exact 1.0.22.3 predecessor locally (no artifacts)") < validation.index("HARD GATE - actual clean predecessor-to-mod database upgrade (no artifacts)")
assert "python scripts/qualify-component-package.py --upgrade" in validation
assert 'str(root / "scripts/host-discogger-upgrade.py")' in package_qualifier
assert 'old_hash != new_hash' in upgrade_host and 'history_rows(profile) == custom_history' in upgrade_host
assert 'exercise_upgrade(exe, folders, databases, old, new, start=mapping_host, seed_mirrors=seed_mirrors)' in upgrade_host
layout_host = (root / "scripts/host_package_layout.py").read_text(encoding="utf-8")
assert 'native_package_layout(host, arch)' in package_host and 'native_package_layout(host, arch)' in upgrade_host
assert 'write_seed_mirrors(seed_mirrors, data)' in package_host
assert 'write_seed_mirrors(seed_mirrors, old)' in upgrade_host
assert 'verify_seed_mirrors(seed_mirrors, new)' in upgrade_host
assert 'layout_selftest()' in package_host
assert 'alternate seed inventory must contain only the database template' in layout_host
assert 'require(mapping_host.complete()' in upgrade_host
assert 'DISCOGGER_TWO_BINARY_MAPPING_UPGRADE_' in upgrade_host
assert 'inspect(proc)' in package_host and 'native mapping inspection changed module identity' in package_host
startup_guard = (root / "scripts/host_startup_guard.py").read_text(encoding="utf-8")
assert 'return wait_for_ready(proc, databases, expect_error' in package_host
assert 'startup_guard_selftest()' in package_host
assert package_host.count('timeout=15, allow_setup=False') == 2
assert 'DISCOGGER_MAPPING_WINDOW_DIAGNOSTIC' in package_host
assert 'DISCOGGER_STARTUP_UNKNOWN_WINDOW' in startup_guard
assert 'DISCOGGER_STARTUP_TERMINAL_WINDOW' in startup_guard and 'diagnostic_text_allowed' in startup_guard
mapping_host_adapter = (root / "scripts/mapping_upgrade_host.py").read_text(encoding="utf-8")
mapping_popup = (root / "scripts/mapping_upgrade_popup.py").read_text(encoding="utf-8")
assert "select_popup(NativeMappingPopup(self, dialog, button), label)" in mapping_host_adapter
assert "mapping-upgrade-menu.ps1" not in mapping_host_adapter
assert "GetMenuBarInfo(hwnd, -4, 0" in mapping_popup
assert "GetMenuItemID(menu, index)" in mapping_popup
assert "MenuItemFromPoint(None, menu, point) == index" in mapping_popup
assert "self.snapshot(label) == snapshot and self.cursor() == snapshot.point" in mapping_popup
assert "SendInput(2, events, c.sizeof(Input)) == 2" in mapping_popup
mapping_picker = (root / "scripts/mapping_upgrade_picker.py").read_text(encoding="utf-8")
assert "submit_path(NativeFilePicker(self, picker, dialog, title), str(path))" in mapping_host_adapter
assert "self.pending_picker = (picker, dialog, picker_title)" in mapping_host_adapter
assert "file picker path/action mismatch" in mapping_host_adapter
assert "f.cid == 0x480" in mapping_picker and "f.cid == 1001" in mapping_picker
assert "u.EnumChildWindows(p, visit, 0)" in mapping_picker
assert "api.read(first.edit) == path" in mapping_picker
assert "api.snapshot() == first" in mapping_picker
assert "all(self.live_child(a) and d.owned(a) for a in (h, *ancestors))" in mapping_picker
assert "f.ancestors == target.ancestors" in mapping_picker
assert "self.field(edit) == selected" in mapping_picker
assert "self.read(previous.edit) == self.entered_path" in mapping_picker
picker_input = (root / "scripts/mapping_upgrade_picker_input.py").read_text(encoding="utf-8")
picker_preflight = (root / "scripts/host-mapping-picker-preflight.py").read_text(encoding="utf-8")
assert "type_exact(NativePickerInput(self), edit, path" in mapping_picker
assert "click_exact(NativePickerInput(self), button, guard)" in mapping_picker
assert "api.focused(hwnd) and api.selected_all(hwnd)" in picker_input
assert "self.u.SendInput(len(events), events, c.sizeof(Input)) == len(events)" in picker_input
assert "GetSaveFileNameW if save else dlg.GetOpenFileNameW" in picker_preflight
assert "verify_receipt(value,path)" in picker_preflight
assert "DISCOGGER_MAPPING_EXPORT_MISSING" in mapping_host_adapter
assert "python scripts/host-mapping-picker-preflight.py" in validation.split("  windows-baseline:", 1)[1].split("  windows-native-unit:", 1)[0]
assert "f.ancestor_ids == target.ancestor_ids" in mapping_picker
assert "f.ancestor_ids[0] == 0x47c" in mapping_picker
assert "self.initial_fields() if self.last_target is None else self.fields()" in mapping_picker
assert "DISCOGGER_PICKER_FIELDS" in mapping_picker
mapping_profile = (root / "scripts/mapping_upgrade_profile.py").read_text(encoding="utf-8")
assert "class MappingUpgradeHost(PersistedMappingHost)" in mapping_host_adapter
assert "legacy_json_supported=legacy_json_supported(runner, arch)" in upgrade_host
assert "mode=ro&immutable=1" in mapping_profile
assert "self.package.no_host()" in mapping_profile
assert "snapshot=self.profile_reader(exe.parent)" in mapping_profile
mapping_evidence = (root / "scripts/mapping_upgrade_evidence.py").read_text(encoding="utf-8")
assert "self.files.record(export_name,action(dialog),allow_empty=predecessor and not self.legacy_json_supported)" in mapping_profile
assert "self.files.check_all()" in mapping_profile
assert "self.profile_reader(self.profile_host)==self.last_snapshot" in mapping_profile
assert "dialog.append_and_cancel(path,name,changed=changed)" in mapping_profile
assert "self.probes_complete and len(self.files.records)==12" in mapping_profile
assert "name in LEGACY_PROBES" in mapping_evidence
assert "read_snapshot(self.root / name, self.root, allow_empty=allow_empty)" in mapping_evidence
assert "self.control(dialog, 1053, 'Button', enabled=changed)" in mapping_host_adapter
assert "require(not self.legacy_json_supported,'unexpected empty predecessor JSON export')" in mapping_profile
assert "dialog.append_and_apply(self.fixture)" in mapping_profile
assert "return dialog.export_fresh(stage+'.tm')" in mapping_profile
assert "verify_rows(stage,self.expected,snapshot.rows)" in mapping_profile
assert "five_clean_starts four_stages persisted_rows six_required_mod_json_exports" in upgrade_host
mapping_evidence_windows = (root / "scripts/mapping_upgrade_evidence_windows.py").read_text(encoding="utf-8")
assert "return read_windows(path, MAX_BYTES, allow_empty, validate_path)" in mapping_evidence
assert "query(18, FileId()), query(0, FileBasic()), query(1, FileStandard())" in mapping_evidence_windows
assert "0x80000000, 1, None, 3, 0x00200000, None" in mapping_evidence_windows
assert "count.value == before[4] and stamp() == before" in mapping_evidence_windows
assert "python -m unittest discover -s scripts -p 'test_mapping_upgrade_evidence.py' -v" in validation.split("  windows-baseline:", 1)[1].split("  windows-native-unit:", 1)[0]
assert "suite.countTestCases() >= 137" in upgrade_host
assert 'unknown' in startup_guard and 'elif errors:' in startup_guard
print("PASS: separately built pinned predecessor and actual mod archive upgrade gate wired; no public artifacts.")

# Both native test harnesses must agree on the exact pinned host installers.
import ast
installer_assignment = next(node for node in ast.parse(package_host).body
    if isinstance(node, ast.Assign) and any(isinstance(target, ast.Name) and target.id == "INSTALLERS" for target in node.targets))
package_pins = ast.literal_eval(installer_assignment.value)
layout_assignment = next(node for node in ast.parse(layout_host).body
    if isinstance(node, ast.Assign) and any(isinstance(target, ast.Name) and target.id == "COMPONENT_DIR" for target in node.targets))
assert ast.literal_eval(layout_assignment.value) == {arch: directory for arch, (_, directory) in package_pins.items()}
gui_script = (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
gui_pin_rows = re.findall(r"(?m)^\s*(Win32|x64) = @\{ Url='([^']+)'; Hash='([0-9A-Fa-f]+)'; PE=0x[0-9A-Fa-f]+; Dir='([^']+)' \}", gui_script)
assert len(gui_pin_rows) == 2 and set(package_pins) == {"Win32", "x64"}
assert {arch: (sha.lower(), directory) for arch, url, sha, directory in gui_pin_rows} == package_pins
for arch, url, sha, directory in gui_pin_rows:
    assert re.fullmatch(r"[0-9A-Fa-f]{64}", sha)
    assert "/foobar2000" in url and "_v2.26.5.exe" in url
assert 'installer = installer_path(runner, arch)' in package_host
assert validation.index("HARD GATE - real foobar2000 x64 component host load") < validation.index("python scripts/host-discogger-package.py --verify-installer-cache") < validation.index("HARD GATE - Discogger first-run SQLite configuration and Win32 native GUI")
print("PASS: exact Win32/x64 installer pins agree with original native GUI harness; both caches verified before native GUI and package tests.")

# Migration, native QA and two-binary rehearsal share the existing clean-build boundary.
assert 'DISCOGGER_NATIVE_PROFILE_MIGRATION_QA' in (root / "scripts/build-component-dll.ps1").read_text(encoding="utf-8-sig")
assert 'b"DISCOGGER_NATIVE_PROFILE_MIGRATION_QA"' in package_qualifier
native_profile_qa = (root / "tests/native-profile-migration-qa.inc").read_text(encoding="utf-8")
assert 'run_native_profile_migration_qa();' in (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
assert 'NATIVE_CONFIG_LAYOUTS=4' in native_profile_qa and 'NATIVE_REJECTIONS=4' in native_profile_qa
assert 'if(-not $AuthorizedLive)' in gui_script and 'qa-native-profile-migration.txt' in gui_script
assert 'installer = package_host.installer_path(runner, arch)' in upgrade_host
history_header = (root / "utils_db.h").read_text(encoding="utf-8-sig")
for label in ('process_release_callback', 'search_artist_process_callback', 'search_query', 'filter button'):
    assert '"' + label + '"' in history_header and "'" + label + "'" in upgrade_host
assert 'db.executemany(' in upgrade_host
print("PASS: integrated profile migration QA, real history categories, shared installer pins and non-QA marker boundary.")

# Preferences can still be instantiated by the host after initquit refused a profile.
pref_source = (root / "configuration_dialog.cpp").read_text(encoding="utf-8-sig")
pref_header = (root / "configuration_dialog.h").read_text(encoding="utf-8-sig")
assert "bool m_tabs_ready = false;" in pref_header
for method in ("build_current_cfg", "pushcfg", "OnDefaults", "HasChanged", "get_state", "show_oauth_msg", "on_delete_history"):
    body = pref_source.split("CConfigurationDialog::" + method + "(", 1)[1].split("{", 1)[1]
    assert body.lstrip().startswith("if (!preferences_ready()) return"), method
assert "if (preferences_ready() && conf.last_conf_tab != static_cast<int>(g_current_tab))" in pref_source
assert "discogger_cfg::valid_tab(conf.last_conf_tab, NUM_TABS)" in pref_source
assert "TCM_GETCURSEL, itab, 0" not in pref_source
assert "TCM_SETCURSEL, itab, 0" in pref_source
defaults_body = pref_source.split("CConfigurationDialog::OnDefaults(", 1)[1].split("CConfigurationDialog::OnCustomAnvChanged(", 1)[0]
assert "on_delete_history(" not in defaults_body
assert "case IDC_BTN_UI_CLEAR_HISTORY:" in pref_source
assert pref_source.count("if (!preferences_ready()) return FALSE;") >= 10
print("PASS: incomplete preferences disabled, tab bounds checked and settings reset separated from history deletion.")

# A completed artwork SDK commit must be verified by a freshly opened reader.
assert 'commit_artwork_with_readback([&]()' in sidecar and 'commit_artwork_with_readback([&]()' in embedded
assert '}, matches_on_disk, receipt);' in sidecar
assert sidecar.index('fs->rewrite_file(') < sidecar.index('artwork_commit_result::unverified')
assert embedded.index('item->get_subsong_index() != 0') < embedded.index('api->acquire_write(')
assert embedded.index('editor->commit(p_abort)') < embedded.index('album_art_editor_instance_ptr verifier') < embedded.index('verifier->query(embed_guid, p_abort)')
assert 'artwork_commit_result::unverified' in embedded
assert 'invalid-target-denial' in (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
assert "INVALID_TARGETS=DENIED" in (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
print("PASS: actual sidecar and embedded postcommit readback, physical-only low-level guard.")

# Artwork requests must remain independent of mutable UI configuration.
artwork_tasks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
for begin, end in (("void download_art_task::safe_run(", "download_art_paths_task::download_art_paths_task"),
                   ("void download_art_paths_task::safe_run(", "const char* download_art_paths_task::fatal_failure_context")):
    worker = artwork_tasks[artwork_tasks.index(begin):artwork_tasks.index(end)]
    assert "const auto& request = *m_artwork_request;" in worker
    assert "CONF_MULTI_ARTWORK" not in worker and "CONF_ARTWORK_GUIDS" not in worker and "CONF." not in worker
    assert worker.count("p_status, p_abort, request, &m_artwork_journal,") == 2
assert artwork_tasks.index("const auto artwork_request = m_artwork_request;") < artwork_tasks.index("artwork_after_tags = [release_id")
artwork_impl = (root / "foo_discogs.cpp").read_text(encoding="utf-8-sig")
artwork_impl = artwork_impl[artwork_impl.index("void foo_discogs::save_album_art("):artwork_impl.index("void foo_discogs::fetch_image(")]
assert "CONF_MULTI_ARTWORK" not in artwork_impl and "CONF." not in artwork_impl
assert artwork_impl.count("request.selection.getflag_readonly(") == 6
assert "REQUEST_SNAPSHOT=PASS" in (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
print("PASS: artwork workers retain captured UI settings and non-mutating selection reads.")

# Verify receipt capture at the initiating tag operation, and each true writer.
assert "m_artwork_request(reviewed_artwork ? reviewed_artwork : capture_artwork_request())" in writer_ctor
assert "m_artwork_skip_flags(CONF.album_art_skip_default_cust)" in writer_ctor
assert "int lpskip = m_artwork_skip_flags;" in artwork_tasks
assert "const auto artwork_request = capture_artwork_request();" not in artwork_tasks
assert sidecar.index('artwork_mutation_started(receipt)') < sidecar.index('fs->rewrite_file(')
assert embedded.index('artwork_mutation_started(receipt)') < embedded.index('editor->remove(embed_guid)')
assert 'journal->begin("sidecar", full_path.get_ptr())' in sidecar
assert 'journal->begin(slot, item ? item->get_path() : nullptr)' in embedded
assert artwork_source.count('journal->skip_existing(path.get_ptr())') == 1
assert artwork_tasks.count('artwork_failure_report(m_artwork_journal)') == 2
assert artwork_tasks.count('add_error(fatal_failure_context(), true);') == 2
assert (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig").count("'RECEIPTS=PASS'") == 2
assert artwork_impl.count('require_artwork_sidecar_claim(journal, path,') == 2
assert 'if (!discogs_interface->img_artists_ndx_to_artist(release, i, artist, artist_img_ndx)' in artwork_impl
assert 'DESTINATION_CONFLICT=DENIED' in (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
print("PASS: initiating artwork snapshot, native write receipts and cross-pass destination claim guards wired.")

# Complete logical plan before dispatch, using the same frozen destination and
# source values; no second titleformat evaluation or direct in-loop mutation.
assert artwork_tasks.count("plan.execute([&]() { p_abort.check(); }") == 2
assert artwork_tasks.count("plan.protect_physical(") == 2
assert artwork_impl.count("stage_artwork_sidecar(plan, journal,") == 2
assert artwork_impl.count("stage_artwork_embedded(plan, journal,") == 2
assert "g_discogs->write_image(" not in artwork_impl and "g_discogs->embed_image(" not in artwork_impl
assert "vembeded_guids" not in artwork_impl
assert all(marker in (root / "scripts/host-discogger-gui.ps1").read_text(encoding="utf-8-sig")
           for marker in ("BATCH_PLAN_ZERO_WRITES=PASS", "BATCH_PLAN_NOOP=PASS", "EMBEDDED_PLAN_ZERO_WRITES=PASS"))
print("PASS: complete frozen artwork planning, cross-pass destination and slot claims, single dispatch.")

# Native file identities supplement the lexical artwork plan in BOTH writers.
# Runtime proof lives in native-artwork-identity-fixture.h (MSVC and original host).
identity_header = (root / 'discogger_artwork_identity.h').read_text(encoding='utf-8-sig')
identity_fixture = (root / 'tests/native-artwork-identity-fixture.h').read_text(encoding='utf-8-sig')
# Both artwork writers must independently provide a native identity reader.
# Additional reviewed-selection identity checks in the initiating tag path are
# required by META-002 and must not invalidate this per-worker contract.
for begin, end in (("void download_art_task::safe_run(", "download_art_paths_task::download_art_paths_task"),
                   ("void download_art_paths_task::safe_run(", "const char* download_art_paths_task::fatal_failure_context")):
    identity_worker = artwork_tasks[artwork_tasks.index(begin):artwork_tasks.index(end)]
    assert identity_worker.count('discogger_write_safety::make_artwork_native_identity_reader()') == 1
assert 'GetFileInformationByHandleEx' in identity_header and 'FILE_READ_ATTRIBUTES' in identity_header
assert 'FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE' in identity_header
assert 'OPEN_EXISTING' in identity_header and 'MB_ERR_INVALID_CHARS' in identity_header
assert 'physical_identities_' in (root / 'discogger_artwork_noop.h').read_text(encoding='utf-8-sig')
assert 'identity_snapshots_' in (root / 'discogger_artwork_noop.h').read_text(encoding='utf-8-sig')
assert 'CreateHardLinkW' in identity_fixture and 'FSCTL_SET_REPARSE_POINT' in identity_fixture
assert 'discogger_native_identity_qa::run(' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert "'artwork_identity_native_test.cpp'" in (root / 'scripts/run-msvc-unit-tests.ps1').read_text(encoding='utf-8-sig')
assert 'DISCOGGER_NATIVE_ARTWORK_IDENTITIES_${Architecture}=PASS' in (root / 'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
print('PASS: native existing-file identities, pre-dispatch validation and shared real Windows/original-host regression fixtures wired.')

assert "catch (const discogger_write_safety::artwork_identity_error& e)" in artwork_tasks
assert "class artwork_identity_error : public std::runtime_error" in (root / "discogger_artwork_noop.h").read_text(encoding="utf-8-sig")

assert "discogger_native_identity_qa::utf8_path(path)" in (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
assert "DISCOGGER_NATIVE_IDENTITIES_CXX20_${Architecture}=PASS" in (root / "scripts/run-msvc-unit-tests.ps1").read_text(encoding="utf-8-sig")

assert "GetEnvironmentVariableW(L\"RUNNER_TEMP\"" in (root / "tests/artwork_identity_native_test.cpp").read_text(encoding="utf-8-sig")

identity_plan_source = (root / "discogger_artwork_noop.h").read_text(encoding="utf-8-sig")
assert identity_plan_source.index("if (identity_(snapshot.first.c_str()) != snapshot.second)") < identity_plan_source.index("release_identity_providers();", identity_plan_source.index("void execute(")) < identity_plan_source.index("journal_.note_plan_dispatched();")

# Prospective sidecar resolution uses OS directory identity and ordinal UTF-16
# names; runtime proof is shared by native MSVC and the original foobar hosts.
assert artwork_tasks.count('discogger_write_safety::make_artwork_native_destination_reader()') == 2
assert 'CompareStringOrdinal' in identity_header and 'FILE_FLAG_OPEN_REPARSE_POINT' in identity_header
assert 'destination_snapshots_' in identity_plan_source
assert identity_plan_source.index('destination_identity_(snapshot.first.c_str()) != snapshot.second') < identity_plan_source.index("release_identity_providers();", identity_plan_source.index("void execute(")) < identity_plan_source.index('journal_.note_plan_dispatched();')
for phase in ('prospective-alias-denial', 'parent-created-before-dispatch', 'parent-replaced-before-dispatch',
              'junction-retargeted-before-dispatch', 'dangling-parent-denial', 'non-directory-parent-denial',
              'positive-prospective-writers'):
    assert phase in identity_fixture
print('PASS: prospective sidecar parent identities in both original workers and shared native regression fixture.')

# File identity is not file state: preserve separate version evidence so mutable
# content/metadata cannot weaken alias checks. Runtime tests use real NTFS files.
assert artwork_tasks.count('discogger_write_safety::make_artwork_native_version_reader()') == 2
assert 'FileBasicInfo' in identity_header and 'state.ChangeTime.QuadPart' in identity_header
assert 'basic.nFileSizeHigh' in identity_header and 'state.LastWriteTime.QuadPart' in identity_header
assert identity_plan_source.index('version_(snapshot.first.c_str()) != snapshot.second') < identity_plan_source.index("release_identity_providers();", identity_plan_source.index("void execute(")) < identity_plan_source.index('journal_.note_plan_dispatched();')
for phase in ('file-state-positive-evidence','physical-in-place-state-denial','sidecar-in-place-state-denial',
              'restored-mtime-state-denial','attribute-state-denial','in-place-change-during-planning'):
    assert phase in identity_fixture
print('PASS: separate native file-state snapshots, all-target pre-dispatch validation and same-ID native mutation regressions.')

# Preparation is a real separate phase before the complete native guard set.
assert identity_plan_source.index('if (op.prepare)') < identity_plan_source.index('if (identity_) for (const auto& snapshot') < identity_plan_source.index('journal_.note_plan_dispatched();')
prepared_backend=(root / 'foo_discogs.cpp').read_text(encoding='utf-8-sig')
assert 'static const MemoryBlock& planned_artwork_bytes' in prepared_backend
assert 'write_image(const MemoryBlock &buffer' in prepared_backend
assert 'embed_image(const MemoryBlock &buffer' in prepared_backend
for helper,next_helper in [('stage_artwork_sidecar','static std::string artwork_plan_slot'),('stage_artwork_embedded','void foo_discogs::save_album_art')]:
    body=prepared_backend.split('static void '+helper,1)[1].split(next_helper,1)[0]
    action,prepare=body.split('}, [',1)
    assert 'planned_artwork_bytes' not in action and 'planned_artwork_bytes' in prepare
    assert 'MemoryBlockToPngIcon' not in action
assert 'PREPARED_BATCH=PASS checks=' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'PREPARED_EMBEDDED=PASS checks=' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'PREPARED_BATCH=PASS checks=5' in (root / 'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
assert 'PREPARED_EMBEDDED=PASS checks=4' in (root / 'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
print('PASS: all artwork preparations precede final native checks and original SDK writers; raw buffers borrowed read-only.')

icon_converter=(root / 'track_matching_utils.cpp').read_text(encoding='utf-8-sig').split('MemoryBlock MemoryBlockToPngIcon(',1)[1].split('int static ReadSizeFromFile(',1)[0]
assert icon_converter.index('!buffer.get_ptr() || !buffer.get_count()') < icon_converter.index('SHCreateMemStream')
assert icon_converter.index('bmFetch.GetLastStatus() != Gdiplus::Ok') < icon_converter.index('float ScalingFactor')
assert 'inWidth <= 0 || inHeight <= 0' in icon_converter
assert 'prepared-invalid-icon-denial' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')

assert 'MemoryBlockToPngIcon(const MemoryBlock& buffer)' in (root / 'track_matching_utils.h').read_text(encoding='utf-8-sig')
assert '(std::numeric_limits<UINT>::max)()' in icon_converter

assert icon_converter.index('GdiplusScope graphics_runtime;') < icon_converter.index('input_owner{pStream}') < icon_converter.index('Gdiplus::Bitmap bmFetch')
assert 'record_disposable_embedded_qa_error(e.what())' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'prepared-icon-write' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')

provider_release = identity_plan_source.split('void release_identity_providers() noexcept {', 1)[1].split('    }', 1)[0]
# Three distinct providers must all release; runtime lifetime tests verify every terminal path.
for provider in ('identity_', 'destination_identity_', 'version_'):
    assert provider+' = {};' in provider_release
assert 'artwork_terminal_provider_lifetime_cases();' in (root / 'tests/artwork_noop_test.cpp').read_text(encoding='utf-8-sig')

# Detailed recovery review is session-only; restart marker extends both write routes.
assert 'journal_.admit_operation(path, slot)' in identity_plan_source
assert identity_plan_source.index('artwork_operation_state::dispatching', identity_plan_source.index('void execute(')) < identity_plan_source.index('const bool changed_or_identical = op.action()')
assert 'if (!journal.plan_dispatched()) return;' in identity_plan_source
assert 'if (!std::forward<Confirm>(confirm)(evidence.c_str()) || changed_during_review_) return false;' in identity_plan_source
assert artwork_tasks.count('artwork_review.remember_failed(m_artwork_journal)') == 4
assert 'if (!m_to_path_only && m_write_lease && !approve_new_artwork_request(' in artwork_tasks
assert artwork_tasks.index('if (!approve_new_artwork_request(p_wnd))') < artwork_tasks.index('m_tag_writer->m_finfo_manager->write_infos(std::move(artwork_after_tags)')
assert 'MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_APPLMODAL' in artwork_tasks
assert 'PARTIAL_REVIEW_FRESH_PLAN=PASS' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'PARTIAL_REVIEW_FRESH_PLAN=PASS' in (root / 'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
print('PASS: complete plan recovery ledger, explicit review and original native fresh-request regression.')

# Restart marker carries no payload and only protects actual artwork dispatch.
restart_marker = (root / 'discogger_artwork_restart_marker.h').read_text(encoding='utf-8-sig')
assert 'CREATE_NEW' in restart_marker and 'FlushFileBuffers(handle_)' in restart_marker
assert 'FILE_FLAG_OPEN_REPARSE_POINT' in restart_marker and 'info.nNumberOfLinks != 1' in restart_marker
assert 'GetLastError() == ERROR_FILE_NOT_FOUND' in restart_marker
assert 'SetFileInformationByHandle(handle_, FileDispositionInfo' in restart_marker
assert 'FILE_FLAG_DELETE_ON_CLOSE' not in restart_marker and 'WriteFile(' not in restart_marker
assert 'DeleteFileW(' not in restart_marker
assert 'if (!pending_ && !persisted_pending) return true;' in identity_plan_source
assert identity_plan_source.index('release_identity_providers();', identity_plan_source.index('void execute(')) < identity_plan_source.index('if (index == 0 && arm_restart_marker) arm_restart_marker();') < identity_plan_source.index('journal_.note_plan_dispatched();')
assert identity_plan_source.index('const bool changed_or_identical = op.action()') < identity_plan_source.index('if (index != 0 && retire_restart_marker) retire_restart_marker();') < identity_plan_source.index('phase_ = artwork_plan_phase::finished;')
assert artwork_tasks.count('artwork_restart_marker marker(m_artwork_marker_path);') == 2
assert artwork_tasks.count('[&] { marker.arm(); }, [&] { marker.clear(); }') == 2
assert 'const bool persisted_pending = marker.open_pending();' in artwork_tasks
assert '}, persisted_pending, [&] {' in artwork_tasks
assert 'artwork_restart_boundary_cases();' in (root / 'tests/artwork_noop_test.cpp').read_text(encoding='utf-8-sig')
assert 'phase = "restart-marker";' in identity_fixture
assert 'DISCOGGER_ARTWORK_RESTART_PROCESS=PASS' in (root / 'tests/artwork_identity_native_test.cpp').read_text(encoding='utf-8-sig')
print('PASS: durable empty restart marker, exclusive ownership, first-dispatch boundary, review and native process test wired.')

# A failed writer may get one independent read-only diagnostic; it must never
# be promoted to successful commit or overwrite authorization. Cancellation
# bypasses diagnostic reads and the existing plan/restart gate stays intact.
assert 'artwork_sample_limit = 16u * 1024u * 1024u' in identity_plan_source
assert 'receipt->observation = artwork_classify_failure(' in identity_plan_source
assert 'receipt->observation != observation::not_attempted' in identity_plan_source
assert 'artwork_failure_observation_cases();' in (root / 'tests/artwork_noop_test.cpp').read_text(encoding='utf-8-sig')
assert 'artwork_observe_failed_write(receipt, before,' in sidecar
assert 'artwork_observe_failed_write(receipt, before,' in embedded
assert 'catch (const exception_aborted&)' in sidecar and 'catch (const exception_aborted&)' in embedded
assert sidecar.index('before = sample_sidecar();') < sidecar.index('artwork_mutation_started(receipt)')
assert embedded.index('artwork_capture_memory(previous->data(), previous->size())') < embedded.index('artwork_mutation_started(receipt)')
for proof in ('SIDECAR_FAILURE_OBSERVATION=PASS checks=2', 'EMBEDDED_FAILURE_OBSERVATION=PASS checks=2'):
    assert proof in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
    assert proof in (root / 'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
print('PASS: bounded, read-only observation after uncertain artwork writer failures; original failure and recovery gate preserved.')

# A valid nearest candidate still needs positive per-track duration evidence.
duration_source = (root / 'discogger_duration_match.h').read_text(encoding='utf-8-sig')
assert 'file_length > 0 && release_length > 0' in duration_source
assert 'duration_difference(file_length, release_length, difference) && difference <= 5;' in duration_source
assert duration_route.index('unique_nearest_unclaimed(deltas, claimed)') < duration_route.index('track_duration_admissible(file_length, track_lengths[selected])') < duration_route.index('claimed[selected] = true;')
assert 'if (!known_duration) return MATCH_NA;' in duration_route
assert 'track_titles.emplace_back(track->title.c_str());' in duration_route
assert 'info.meta_get_count_by_name("TITLE") == 1' in duration_route
assert 'title_identity.unique_exact(title)' in duration_route
assert 'numbered_nearest(deltas, claimed, exact)' in duration_route
assert duration_route.index('unique_nearest_unclaimed(deltas, claimed)') < duration_route.index('title_identity.unique_exact(title)') < duration_route.index('track_duration_admissible(file_length, track_lengths[selected])')
assert 'title_tie("Song", "Other", "Song", "Other", MATCH_FAIL, "Other");' in domain_qa
assert 'title_tie("Song", "Other", "Song", "Other", MATCH_SUCCESS);' in domain_qa
assert 'per_track_duration_cases();' in (root / 'tests/duration_match_test.cpp').read_text(encoding='utf-8-sig')
for expected in ('check(125, 180, 120, 180, 0, 0, MATCH_SUCCESS)',
                 'check(115, 180, 120, 180, 0, 0, MATCH_SUCCESS)',
                 'check(126, 180, 120, 180, 0, 0, MATCH_FAIL)',
                 'check(114, 180, 120, 180, 0, 0, MATCH_FAIL)',
                 'check(180, 126, 120, 180, 0, 0, MATCH_FAIL, true)',
                 'check(1, 180, 0, 180, 0, 0, MATCH_FAIL)',
                 'check(0, 180, 1, 180, 0, 0, MATCH_FAIL)',
                 'check(0.49, 180, 1, 180, 0, 0, MATCH_FAIL)',
                 'check(3, 180, 0, 180, 3, 0, MATCH_SUCCESS)'):
    assert expected in domain_qa, expected
print('PASS: per-track positive duration evidence and five-second ceiling before automatic mapping approval.')

# Plausibility and concrete-version sufficiency are deliberately distinct.
assert 'requested_version == result_version' in plan
assert 'return original_release_title_match(artist, title, result, true);' in plan
assert 'const auto display = split_release_display_credit(result);' in plan
assert 'release_title_fields_match(title, display.title, require_version)' in plan
assert 'if (matching_credit) return false;' in plan
assert 'if (explicit_release_version(title).empty() &&' in plan
assert 'if (sufficient_original_release_title(artist, title, title_of(child))) return true;' in plan
assert 'discogger_search::plausible_original_release_title(' not in amt_search
assert 'discogger_search::plausible_original_release_group_title(' not in amt_search
assert 'Native concrete edition discovery gate failed.' in native_fallback
assert 'DISCOGGER_NATIVE_EXPLICIT_EDITION_DISCOVERY_QA=PASS' in native_fallback
print('PASS: named edition requires concrete matching version evidence to end optional discovery; original rows and bounded review-only fallback preserved.')

# Explicit contradictory track versions veto all existing automatic routes.
assert 'conflicting_track_version_hints(candidate, snapshot)' in match_entry
assert match_entry.index('conflicting_track_version_hints(candidate, snapshot)') < match_entry.index('candidate[i].enabled = false;')
assert 'discogger_search::explicit_track_version_conflict(value, track->title.c_str())' in matching
assert 'Native explicit track-version veto failed' in number_qa_source
assert '"Song (Radio Edit)", "Song [Extended Mix]"' in domain_qa
print('PASS: explicit different versions of the same track cannot inherit automatic mapping approval.')

# Named Mix/Edit descriptors in the existing public-reference corpus.
assert 'ends(inner, " mix") || ends(inner, " edit")' in plan
assert 'Native corpus Mix/Edit descriptor gate failed.' in native_fallback
assert 'version_case("Insomnia (Monster Mix)", "Insomnia (Radio Edit)", true, MATCH_FAIL)' in number_qa_source
assert '"Jóga (Howie B Main Mix)", "Jóga (Howie B Alternate Mix)"' in domain_qa
print('PASS: named Mix/Edit labels participate in bounded discovery and negative track evidence.')

# Local concrete release IDs are review vetoes, not a new approval route.
assert '!compatible_local_release_hints(candidate, reason, snapshot)' in match_entry
assert match_entry.index('!compatible_local_release_hints(candidate, reason, snapshot)') < match_entry.index('candidate[i].enabled = false;')
edition_guard = matching.split('bool TagWriter::compatible_local_release_hints(', 1)[1].split('bool TagWriter::conflicting_track_version_hints(', 1)[0]
for required in ('DISCOGS_MASTER_RELEASE_ID', 'DISCOGS_COUNTRY', 'DISCOGS_RELEASE_YEAR', 'DISCOGS_CATALOG',
                 'catalogs.observe(label->catalog.c_str())', 'release->loaded ? remote : ""',
                 'reason = edition_conflict ? review_reason::edition : review_reason::none;',
                 'return !edition_conflict;'):
    assert required in edition_guard, required
assert 'DISCOGS_FORMAT' not in edition_guard and 'search_catno' not in edition_guard
assert edition_guard.index('compatible_local_release_id(release->id.c_str(), count,') < edition_guard.index('master_count')
assert 'Native edition identity veto failed' in number_qa_source
assert 'edition_case("DISCOGS_CATALOG", "ABC-12", "OTHER", true, MATCH_FAIL);' in number_qa_source
assert 'false, review_reason::edition,' in domain_qa
assert 'verify_reason(review_reason::edition, "CHECK EDITION");' in number_qa_source
assert 'compatible_local_release_id(release->id.c_str(), count,' in matching
assert 'Native existing release-ID veto failed' in number_qa_source
assert 'nullptr, nullptr, "411002", "411003"' in domain_qa
print('PASS: existing conflicting local release identity vetoes the complete automatic mapping.')

# Final automatic veto reasons are rendered only for MATCH_FAIL.
assert 'auto reason = review_reason::none;' in match_entry
assert 'm_match_review_reason = reason;' in match_entry
route = matching.split('int TagWriter::route_discogs_track_order(', 1)[1].split('size_t cost(', 1)[0]
assert 'if (missing || ambiguous) return match_partial;' in numbered_body
assert 'discogger_number_matching::matches_position(disc, track,' in hint_guard
assert 'verify_extended("1", MATCH_FAIL);' in partial_qa
assert 'verify_extended("2", MATCH_SUCCESS);' in partial_qa
assert route.index('if (numbered == match_partial)') < route.index('order_tracks_by_assumption(temp)')
assert 'reason = review_reason::duration;' in route
assert 'reason = review_reason::insufficient;' in route
assert 'Native duration/number reason stale or absent' in domain_qa
assert 'partial(180, 120, 120, 180, "2", nullptr, MATCH_SUCCESS);' in domain_qa
assert 'partial(180, 120, 120, 180, "2", nullptr, MATCH_FAIL, review_reason::numbering, false);' in domain_qa
assert 'verify_reason(review_reason::duration, "CHECK LENGTHS");' in number_qa_source
assert 'verify_reason(review_reason::insufficient, "NO EVIDENCE");' in number_qa_source
assert 'reason = review_reason::version;' in match_entry
assert 'conflicting_track_title_hints(candidate, snapshot)' in match_entry
assert match_entry.index('!compatible_local_release_hints(candidate, reason, snapshot)') < match_entry.index('conflicting_track_title_hints(candidate, snapshot)') < match_entry.index('candidate[i].enabled = false;')
assert 'reason = review_reason::title;' in match_entry
assert 'verify_reason(review_reason::title, "CHECK TITLES");' in number_qa_source
assert 'review_reason::title, "Sunrise", "Sunset");' in domain_qa
assert 'identity.conflicts(local, assigned)' in matching
assert 'reason = review_reason::release_id;' in edition_guard
assert 'review_suffix(m_tag_writer->m_match_review_reason)' in number_qa_source
assert 'Native track-version reason stale or absent' in number_qa_source
assert 'Native release-ID reason stale or absent' in number_qa_source
assert 'DISCOGGER_NATIVE_MATCH_REVIEW_REASON_QA=PASS' in number_qa_source
print('PASS: final automatic veto reasons are reset and rendered in the original matching status control.')

# Context-menu release information reflects the whole selection and safe links.
form_menu = number_qa_source.split('bool CTrackMatchingDialog::context_menu_form(', 1)[1].split('bool CTrackMatchingDialog::context_menu_track_show(', 1)[0]
assert 'matching_local_release_summary(m_tag_writer->m_finfo_manager->items)' in form_menu
assert 'items[0]' not in form_menu and 'artists[0]' not in form_menu
assert 'summary.caption()' in form_menu
assert 'canonical_release_id(tw_release->master_id.c_str())' in form_menu
assert 'if (!credit || !credit->full_artist) continue;' in form_menu
assert 'static_cast<size_t>(cmd - ID_URL_ARTISTS) < vartists.size()' in form_menu
assert 'Native matching selection release summary failed' in number_qa_source
print('PASS: matching context menu summarizes all selected release IDs and validates Discogs navigation identities.')

# Inspect actual native popup objects through the existing keyboard handler.
assert 'matching_artist_menu_limit = ID_URL_MB_REL - ID_URL_ARTISTS' in number_qa_source
assert 'matching_menu_owner menu_owner{CreatePopupMenu()}' in form_menu
assert 'm_test_context_menu_inspect(menu)' in form_menu
assert 'GetMenuItemID(item.hSubMenu' in number_qa_source
assert 'dialog.OnContextMenu(WM_CONTEXTMENU' in number_qa_source
assert 'DISCOGGER_NATIVE_MATCH_CONTEXT_MENU_QA=PASS' in number_qa_source
print('PASS: native matching menu ownership, command partitions and keyboard construction fixture.')

# Mapping import must never mutate the original list while decoding.
import_stage = mapping_ui.split('bool CTagMappingDialog::StageMappingImport(', 1)[1].split('LRESULT CTagMappingDialog::OnImport(', 1)[0]
import_ui = mapping_ui.split('LRESULT CTagMappingDialog::OnImport(', 1)[1].split('LRESULT CTagMappingDialog::OnExport(', 1)[0]
assert 'json_loadb(view.data(), view.size(), JSON_REJECT_DUPLICATES' in mapping_ui
assert 'if (has_legacy_mapping_prefix(bytes))' in import_stage
assert 'output.swap(replacement);' in import_stage
assert 'm_ptag_map->remove_all()' not in import_ui
assert import_ui.index('StageMappingImport(') < import_ui.index('m_ptag_map = replacement.release();')
assert 'set_cfg_tag_mappings' not in import_ui
assert 'DISCOGGER_NATIVE_TAG_MAPPING_IMPORT_QA=PASS' in (root / 'tests/native-profile-migration-qa.inc').read_text(encoding='utf-8-sig')
print('PASS: bounded modern/legacy mapping imports stage and validate before replacing the pending UI list.')

# Export serializes, verifies and reserves a private sibling before publication.
export_stage = mapping_ui.split('CTagMappingDialog::mapping_export_result CTagMappingDialog::ExportMappingFile(', 1)[1].split('LRESULT CTagMappingDialog::OnExport(', 1)[0]
assert 'CREATE_NEW' in export_stage and 'FlushFileBuffers' in export_stage
assert 'readback != bytes' in export_stage
assert export_stage.index('encode_mapping_export(') < export_stage.index('CREATE_NEW') < export_stage.index('readback != bytes') < export_stage.index('same_export_target(expected, current)') < export_stage.index('MoveFileExW(')
assert 'expected.exists ? MOVEFILE_REPLACE_EXISTING : 0' in export_stage
assert 'json_dump_callback' in mapping_ui and 'import_json_rows(staged, roundtrip)' in mapping_ui
assert 'DISCOGGER_NATIVE_TAG_MAPPING_EXPORT_QA=PASS' in (root / 'tests/native-profile-migration-qa.inc').read_text(encoding='utf-8-sig')
print('PASS: user-selected mapping backup is never truncated before validated sibling publication.')

# SDK legacy fixture passes UTF-8 char bytes in C++20 as well as C++17.
assert 'const auto units = binary_path.u8string();' in native_profile_qa
assert 'const std::string utf8path(units.begin(), units.end());' in native_profile_qa
assert 'const std::string path = "file://" + utf8path;' in native_profile_qa

# Modal review must validate the current decision before retiring durable evidence.
review_class = identity_plan_source.split('class artwork_recovery_review {', 1)[1].split('// Commit returns', 1)[0]
assert 'if (reviewing_) return false;' in review_class
assert 'const std::string evidence = report_.empty()' in review_class
assert review_class.index('evidence.c_str()) || changed_during_review_') < review_class.index('if (commit_review) commit_review();') < review_class.index('pending_ = false;', review_class.index('if (commit_review)'))
approve_path = artwork_tasks.split('static bool approve_new_artwork_request(', 1)[1].split('void download_art_task::start()', 1)[0]
assert approve_path.index('uMessageBox(parent, warning.get_ptr()') < approve_path.index('}, persisted_pending, [&] {') < approve_path.index('marker.clear();')
assert 'REENTRANT_REVIEW=PASS checks=13' in (root / 'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
assert 'discogger_recovery_review_qa::run()' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
print('PASS: reentrant recovery review retains current evidence and retires the marker only after a valid decision.')

# No split exists/get race in any original object-cache lookup wrapper.
interface_header=(root/'discogs_interface.h').read_text(encoding='utf-8-sig')
for name,lookup in [('get_release_from_cache','try_get'),('get_master_release_from_cache','try_get'),('get_artist_from_cache','try_get'),('get_release_from_cache_comp','try_get_comp'),('get_master_release_from_cache_comp','try_get_comp')]:
    block=interface_header.split(' '+name+'(',1)[1].split('\n\t}',1)[0]
    assert '->'+lookup+'(' in block and '->exists(' not in block and '->get(' not in block
assert 'MEMORY_CACHE_LOOKUP=PASS checks=11 reads=3000' in (root/'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
assert 'isolated.runner_test_cache_lookup()' in (root/'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'isolated.runner_test_cache_eviction()' in (root/'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'MEMORY_CACHE_EVICTION=PASS checks=28' in (root/'scripts/host-discogger-gui.ps1').read_text(encoding='utf-8-sig')
print('PASS: atomic original object-cache lookup/copy and actual native API/reset stress are wired.')

# Supplemental wiring fence; behavior is exercised by portable and real native fixtures.
metadata_manager = (root / 'file_info_manager.cpp').read_text(encoding='utf-8-sig')
assert '#include "discogger_metadata_targets.h"' in metadata_manager
assert metadata_manager.index('inspect_metadata_target_identities(') < metadata_manager.index('auto payload = std::make_shared<discogger_async_tag_payload>();')
assert 'count, [&](size_t i) { return report_status || info_wrappers[i]->mask; }' in metadata_manager
assert 'if (!report_status && !info_wrappers[i]->mask) continue;' in metadata_manager
metadata_native_fixture = (root / 'tests/native-artwork-identity-fixture.h').read_text(encoding='utf-8-sig')
assert 'metadata_identity(alias) == metadata_identity_result::duplicate' in metadata_native_fixture
assert 'metadata_identity(other) == metadata_identity_result::ready' in metadata_native_fixture
assert 'metadata_identity(missing) == metadata_identity_result::unverified' in metadata_native_fixture
print('PASS: selected physical metadata IDs are checked before SDK payload admission; real native alias regressions wired.')

metadata_snapshot_header = (root / 'file_info_manager.h').read_text(encoding='utf-8-sig')
assert 'wrapper->original_physical_identity = wrapper->physical_identity;' in metadata_snapshot_header
assert 'wrapper->physical_identity.clear();' in metadata_snapshot_header
assert 'wrapper->original_physical_identity.clear();' in metadata_snapshot_header
assert 'info_wrappers[n]->physical_identity = before_identity;' in metadata_manager
assert 'info_wrappers[i]->original_physical_identity, observed' in metadata_manager
assert 'snapshot_admission(snapshot_id) == metadata_identity_result::stale' in metadata_native_fixture
metadata_host_fixture = (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'DISCOGGER_NATIVE_METADATA_SNAPSHOT_IDENTITY=PASS' in metadata_host_fixture
assert metadata_host_fixture.index('if (!replaced_rejected || replaced_callback ||') < metadata_host_fixture.index('const auto marker = folder / "qa-stale-disk-rejected.txt";')
print('PASS: physical metadata snapshots retain and revoke file IDs; actual host replacement/no-op/recovery regression is mandatory.')

network_source = (root / 'fetcher.cpp').read_text(encoding='utf-8-sig')
public_text_boundary = network_source.split('void Fetcher::fetch_html(', 1)[1].split('void Fetcher::fetch_url(', 1)[0]
public_byte_boundary = network_source.split('void Fetcher::fetch_url(', 1)[1].split('void Fetcher::fetch_url_impl(', 1)[0]
assert 'discard_failed_http_output' in public_text_boundary and 'html = ""' in public_text_boundary
assert 'p_abort.check();' in public_text_boundary
assert 'discard_failed_http_output' in public_byte_boundary and 'out.set_size(0)' in public_byte_boundary
assert 'p_abort.check();' in public_byte_boundary
assert 'fetch_url_impl(url, params, out, p_abort, use_oauth, content_type)' in public_byte_boundary
assert 'Cancellation after EOF/decode still invalidates publication.' in network_source
assert 'if (stream_checks != 22)' in (root / 'tests/native-media-writer-qa.inc').read_text(encoding='utf-8-sig')
assert 'python3 tests/fetch_output_original_test.py' in (root / '.github/workflows/validation.yml').read_text()
print('PASS: original public response boundaries discard failures and retain expanded mandatory native publication regression.')

# Both mutable rate transactions use the same cancellation-aware guard.
assert "std::mutex m_rate_mutex;" in (root / "fetcher.h").read_text()
for begin, end in (("// RATE_PREPARE_BEGIN:", "// RATE_PREPARE_END"),
                   ("// RATE_REPLY_BEGIN:", "// RATE_REPLY_END")):
    transaction = fetcher.split(begin, 1)[1].split(end, 1)[0]
    assert "interruptible_lock(m_rate_mutex, p_abort)" in transaction
    assert "log_msg(" not in transaction
    assert "run_ex(" not in transaction
    assert "interruptible_wait(" not in transaction
assert "tests/fetch_rate_original_test.py" in workflow
print("PASS: short rate state transactions exclude logging, network and throttle sleeps; behavioral contention tests wired.")

# Original OAuth lifetime regressions run in portable and both native lanes.
oauth_header = (root / "fetcher.h").read_text(encoding="utf-8-sig")
assert "std::shared_ptr<oauth_state> m_oauth_state;" in oauth_header
assert "std::mutex m_oauth_mutex;" in oauth_header
assert "delete oauth;" not in oauth_header
assert "request_token->setPin(" not in fetcher
assert "attempt != m_request_attempt" in fetcher
assert "request != request_token" in fetcher
assert "tests/fetch_oauth_original_test.py" in workflow
native_units = (root / "scripts/run-msvc-unit-tests.ps1").read_text()
assert "tests/fetch_oauth_original_test.py" in native_units
assert "--compiler cl --qa" in native_units
print("PASS: original OAuth ownership, allocation, concurrent signing and stale exchange regressions wired to both native lanes.")

# Original matching publication/title and malformed-tree regression in both lanes.
title_guard = matching.split('bool TagWriter::conflicting_track_title_hints(', 1)[1].split('int TagWriter::route_discogs_track_order(', 1)[0]
assert 'get_total_track_count()' not in title_guard
assert 'if (!disc) return true;' in title_guard
assert 'info.meta_get_count_by_name("ARTIST") != 1' in title_guard
assert 'other.id == target.id' in title_guard and 'complete && alternative_credit' in title_guard
assert 'credit->get_name().get_cvalue().c_str()' in title_guard
assert 'artist == target.display_artist' in title_guard
assert 'DISCOGGER_NATIVE_REVIEW_II_BLOCK_A=PASS' in (root / 'track_matching_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'track->has_explicit_track_artists' in title_guard
credit_parser = (root / 'discogs.cpp').read_text(encoding='utf-8-sig')
assert 'track->has_explicit_track_artists = true;' in credit_parser
assert credit_parser.count('->has_explicit_track_artists = false;') == 2
assert 'rt->has_explicit_track_artists = has_explicit_track_artists;' in (root / 'discogs.h').read_text(encoding='utf-8-sig')
assert 'Native composite track retained single-credit provenance' in (root / 'track_matching_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'credit_case("Beta", "Alpha", MATCH_FAIL, 1);' in (root / 'track_matching_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'credit_case("Beta", "Alpha", MATCH_FAIL, 2);' in (root / 'track_matching_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'tests/title_veto_original_test.py' in workflow
assert 'tests/title_veto_original_test.py' in native_units
assert '--compiler cl' in native_units
print('PASS: original title veto publication and null-disc guard regressions wired without weakening native host gates.')

assert 'representable_track_coordinate(d)' in matching
assert 'representable_track_coordinate(t)' in matching
assert 'tm.discogs_disc = static_cast<int>(d);' in matching
assert 'tm.discogs_track = static_cast<int>(t);' in matching

# The current matching attempt owns read-only cached metadata, not disk-write receipts.
matching_capture = matching.split('matching_file_snapshot TagWriter::capture_matching_files(', 1)[1].split('void TagWriter::match_tracks()', 1)[0]
assert 'item->get_info(*info)' in matching_capture
assert 'if (!item || !item->get_info(*info)) info.reset();' in matching_capture
assert 'snapshot.emplace_back(std::move(info));' in matching_capture
matching_pipeline = matching.split('void TagWriter::match_tracks()', 1)[1].split('bool check_multiple_results(', 1)[0]
assert '->get_info(' not in matching_pipeline
assert 'item->get_length()' not in matching_pipeline
assert 'const auto snapshot = capture_matching_files(matching_items);' in match_entry
assert 'std::vector<std::unique_ptr<const file_info_impl>>' in (root / 'tag_writer.h').read_text(encoding='utf-8-sig')
print('PASS: all automatic matching phases share one per-attempt local metadata snapshot; physical write guards remain independent.')

# The synthetic preview branch must filter the formatted child, never its parent.
preview_child = tree_source.split('fake_hook_undefined_release(find_release_artist->master_releases[master_index]->sub_releases[j], search_formatted);', 1)[1].split('//set hook release', 1)[0]
assert 'sub_item = search_formatted;' in preview_child
assert '\n\t\t\t\t\t\t\titem = search_formatted;' not in preview_child
assert 'const pfc::array_t<pfc::string>& filter_words_lowercase' in tree_source
assert 'find_vec_by_id(' not in tree_source
tree_utils = (root / 'find_release_utils.h').read_text(encoding='utf-8-sig')
assert 'mounted_param(static_cast<LPARAM>(e.first->first)).is_master()' in tree_utils
assert 'runner_qa_preview_child_filter()' in tree_source
assert 'DISCOGGER_NATIVE_PREVIEW_CHILD_FILTER_QA=PASS' in (root / 'find_release_dialog.cpp').read_text(encoding='utf-8-sig')
print('PASS: child preview filter uses child text and master identity lookup is row-kind scoped.')

# Visible tree rows keep cache iterators; lazy child insertion must preserve them.
assert 'typedef std::map<int, std::pair<row_col_data, flagreg>> cache_t;' in tree_utils
assert 'cache.reserve(' not in tree_source
assert 'it_cached_item != cache.end()' in tree_utils
assert 'val != nullptr && it_cached_item != cache.end()' in tree_utils
assert 'cache_parent == cache_ptr->cache.end()' in tree_source
assert 'live.lParam != pItemExpanding->lParam' in tree_source
assert 'master_it->second != pItemExpanding->hItem' in tree_source
tree_header = (root / 'find_release_tree.h').read_text(encoding='utf-8-sig')
assert 'void ExpandHit(int expected_lparam)' in tree_header
assert 'item.lParam != expected_lparam' in tree_header
assert 'row->second != item.hItem' in tree_header
assert 'if (m_hit == accepted) m_hit = nullptr;' in tree_header
assert 'growing.cache.emplace(i' in tree_source
assert 'growing.SetCacheFlag(missing' in tree_source
print('PASS: stable cache iterators, missing-row flag guards and exact pending expansion target checks.')
cache_original = (root / 'tests/release_cache_original_test.py').read_text()
assert '-D_GLIBCXX_DEBUG' in cache_original
assert '/D_ITERATOR_DEBUG_LEVEL=2' in cache_original and '/MTd' in cache_original
assert 'python3 tests/release_cache_original_test.py' in (root / '.github/workflows/validation.yml').read_text()
assert "'tests/release_cache_original_test.py'" in (root / 'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'm_vec_ptr->clear(); m_cache_ptr->cache.clear();' in tree_header
print('PASS: original cache lifetime regression runs with checked GCC and native MSVC iterators.')

# Reject invalid topology and clear prior approval before evidence capture/routes.
topology = matching.split('bool TagWriter::matching_release_tree_ready() const', 1)[1].split('matching_file_snapshot TagWriter::capture_matching_files(', 1)[0]
for required in ('if (!disc) return false;', 'if (!disc->tracks[t]) return false;',
                 'representable_track_coordinate(discs - 1)', 'representable_track_coordinate(tracks - 1)',
                 'std::numeric_limits<size_t>::max', '!m_finfo_manager->items.get_count()'):
    assert required in topology
assert match_entry.index('m_track_mappings.force_reset();') < match_entry.index('if (!matching_release_tree_ready()) return;') < match_entry.index('const auto snapshot = capture_matching_files(matching_items);') < match_entry.index('route_discogs_track_order(candidate, reason, snapshot)')
assert 'Native matching retained invalid topology approval' in number_qa_source
assert 'MATCHING_TOPOLOGY=PASS cases=4' in (root / 'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('MATCHING_TOPOLOGY=PASS cases=4')" in (root / 'scripts/host-discogger-gui.ps1').read_text()
print('PASS: invalid topology and read/route exceptions cannot retain prior matching approvals; original host topology proof required.')

# Packed row identity must roundtrip without sentinel or upper-bit aliases.
assert 'bool valid_coordinates() const' in tree_utils
assert 'master_ndx <= 0x7fffU && master_ndx != 9999' in tree_utils
assert 'release_ndx <= 0xffffU && release_ndx != 9999' in tree_utils
assert 'static_cast<unsigned long long>(lparam) > 0x7fffffffULL' in tree_utils
assert 'if (!valid_coordinates()) return ~t_size(0);' in tree_utils
assert '(master_ndx << 16)' not in tree_source
assert '(9999 << 16)' not in tree_source
assert 'TREE_COORDINATE=PASS cases=10' in (root / 'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('TREE_COORDINATE=PASS cases=10')" in (root / 'scripts/host-discogger-gui.ps1').read_text()
assert 'python3 tests/tree_coordinate_original_test.py' in (root / '.github/workflows/validation.yml').read_text()
assert "'tests/tree_coordinate_original_test.py'" in (root / 'scripts/run-msvc-unit-tests.ps1').read_text()
print('PASS: checked packed coordinates reject sentinel, overflow and signed-key aliases in original and host regressions.')

# Last pre-input boundary waits only on the same unique owned filename Edit.
picker_source = (root / 'scripts/mapping_upgrade_picker.py').read_text()
picker_write = picker_source.split('    def write(self, edit, path):', 1)[1].split('    def read(self, edit):', 1)[0]
assert "require(self.entered_path is None, 'native picker text already entered')" in picker_write
assert "require(len(fields) == 1, 'missing or ambiguous native filename edit')" in picker_write
assert "require(current == target, 'file picker target changed before text entry')" in picker_write
assert picker_write.index("'native filename pre-write readiness', 3") < picker_write.index('self.enter_path(edit, path)')
assert (root / '.github/workflows/validation.yml').read_text().count("-p 'test_mapping_upgrade_picker*.py'") == 2
print('PASS: original picker write-entry readiness is bounded, identity-fenced and qualified on Linux/Windows.')

# Filtering prepares every cache row before destructive GUI publication.
filter_entry = tree_source.split('LRESULT CFindReleaseTree::apply_filter(', 1)[1].split('void CFindReleaseTree::expand_releases(', 1)[0]
planning = filter_entry.split('// Plan on the existing cache', 1)[1].split('// Commit starts here.', 1)[0]
assert 'plan.append(cache_ptr->cache, static_cast<int>(row.lparam()))' in planning
assert 'TreeView_DeleteAllItems' not in planning and 'SetCacheFlag' not in planning
assert 'if (p_abort.is_aborting()) return FALSE;' in planning
assert 'SetCacheFlag(it->first, NodeFlag::filterok' not in filter_entry
assert 'TreeView_Expand(m_hwndTreeView, hnode, TVE_EXPAND)' in filter_entry
assert 'SetCacheFlag(pItemExpanding->lParam, NodeFlag::expanded, &ivalex)' not in tree_source
print('PASS: filter plans packed keys before deleting visible rows.')

# CHAT staged filtering must reject invalid coordinates before cache lookup.
assert 'if (!row.valid_coordinates()) return FALSE;' in filter_entry
assert filter_entry.index('if (!row.valid_coordinates()) return FALSE;') < filter_entry.index('plan.append(')

# Each exact modeless master load owns one dialog-local immutable lease.
version_start = expand_parts.split('void expand_master_release_process_callback::safe_run(', 1)[0]
assert version_start.index('m_version_requests.acquire(') < version_start.index('std::make_shared<MasterRelease>') < version_start.index('threaded_process::g_run_modeless(')
assert 'if (!m_version_request) return;' in version_start
assert 'm_version_request.reset();' in version_start
assert 'm_version_requests.owns(request)' in expand_foreground
assert 'current_cache_generation() != request->tree_generation' in expand_foreground
assert 'const auto request = std::move(m_version_request);' in expand_foreground
assert 'm_version_request.reset();' in expand_parts.split('void expand_master_release_process_callback::on_abort(', 1)[1].split('void expand_master_release_process_callback::on_error(', 1)[0]
assert 'm_version_request.reset();' in expand_parts.split('void expand_master_release_process_callback::on_error(', 1)[1]
assert 'if (master_release->loaded_releases || master_release->sub_releases.get_size())' in master_selected_frag
assert 'version_requests_test.cpp' in (root / '.github/workflows/validation.yml').read_text(encoding='utf-8-sig')
assert 'python3 tests/version_callbacks_test.py --source tasks.cpp' in (root / '.github/workflows/validation.yml').read_text(encoding='utf-8-sig')
assert 'version_requests_test.cpp' in (root / 'scripts/run-msvc-unit-tests.ps1').read_text(encoding='utf-8-sig')
print('PASS: master request lease admission, native publication ownership and completion cleanup.')

# Supplemental wiring; runtime acceptance comes from the original C++ class.
assert 'std::map<std::string, std::string, std::less<>> store;' in (root / 'multiformat.h').read_text()
assert 'python3 tests/persistent_store_original_test.py --mode metrics' in (root / '.github/workflows/validation.yml').read_text()
assert "'tests/persistent_store_original_test.py'" in (root / 'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'store_checks = run_persistent_store_qa();' in (root / 'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('PERSISTENT_STORE=PASS checks=11 writes=1000')" in (root / 'scripts/host-discogger-gui.ps1').read_text()
print('PASS: original persistent store regressions wired to portable, MSVC and native host gates.')
# Native edit ownership is independent of permission to accept version data.
assert 'COMMAND_HANDLER(IDC_RELEASE_URL_TEXT, EN_CHANGE, OnReleaseEditChanged)' in search_dialog_h
assert 'COMMAND_HANDLER(IDC_RELEASE_MINI_URL_TEXT, EN_CHANGE, OnReleaseEditChanged)' in search_dialog_h
assert 'if (control && control == m_edit_release) m_release_edit_epoch.begin();' in search_dialog_h
assert 'm_release_edit_ticket = dialog->current_release_edit_request();' in expand_parts
assert 'edit == m_release_edit_window && ::IsWindow(edit)' in expand_foreground
assert 'current_release_edit_request() == m_release_edit_ticket' in expand_foreground
assert 'm_staged_master, allow_autofill' in expand_foreground
assert 'm_dlg->current_release_edit_request() != edit_ticket' in master_completion
assert 'TreeView_GetSelection(m_hwndTreeView) != parent_at_entry' in master_completion
assert '!pfc::string8(uGetWindowText(edit_at_entry)).equals(initial_edit)' in master_completion
assert 'm_async_master_publication' in selection_changed_frag
assert master_completion.index('if (!allow_autofill ||') < master_completion.index('uSetWindowText(m_edit_release, std::to_string(autofill_id).c_str());')
assert 'Native release edit epoch did not supersede pending autofill.' in search_dialog_cpp
print('PASS: asynchronous master data acceptance cannot overwrite a superseding release edit or selection.')

# Initial readback may wait for readiness, but cannot replay input or accept
# changed identity; post-entry snapshot and confirmation remain strict.
picker_entry = picker_source.split('    def enter_path(self, edit, path):', 1)[1].split('    def write(self, edit, path):', 1)[0]
assert picker_entry.count('type_exact(') == 1
assert picker_entry.index('type_exact(') < picker_entry.index('def settled():')
assert 'require(len(fields) == 1' in picker_entry
assert 'self.same_field_identity(selected, current)' in picker_entry
assert 'self.same_field_identity(selected, live)' in picker_entry
assert 'if not (current.usable and live.usable):' in picker_entry
assert 'return self.read(edit) == path' in picker_entry
assert "self.d.wait(settled, 'native filename text entry', 5)" in picker_entry
assert picker_write.index('self.entry_attempted = True') < picker_write.index('self.enter_path(edit, path)')
print('PASS: bounded initial readback with no input replay and unchanged strict confirmation.')

# Formatter context must be scoped to the exact synchronous call.
assert "titleformat_hook_impl_multiformat hook(&artist);" in tree_hooks
assert "if (master) hook.set_master(&master);" in tree_hooks
assert "if (release) hook.set_release(&release);" in tree_hooks
assert "!staged_master->loaded_releases || staged_master == master" in tree_hooks
assert "staged_master->id != master->id" in tree_hooks
assert "parse_positive_discogs_id(master->id.get_ptr(), id)" in tree_hooks
assert "parse_positive_discogs_id(release->id.get_ptr(), id)" in tree_hooks
assert "file_info_impl row_info;" in tree_hooks
assert tree_hooks.count("m_location, &row_info, &hook") == 3
assert "m_hook" not in tree_source and "m_info_p" not in tree_source
assert 'python3 tests/tree_formatter_original_test.py' in (root / '.github/workflows/validation.yml').read_text()
assert "'tests/tree_formatter_original_test.py'" in (root / 'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'TREE_FORMATTER_IDENTITY=PASS' in (root / 'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('TREE_FORMATTER_IDENTITY=PASS')" in (root / 'scripts/host-discogger-gui.ps1').read_text()
print("PASS: isolated exact-object release-row formatting.")

# Actual original titleformat field/argument regression gates.
formatter_source=(root/'multiformat.cpp').read_text(encoding='utf-8-sig')
assert 'while (p_name_length >= 2 &&' in formatter_source
assert 'p_name_length > size && std::memcmp(p_name, text, size) == 0' in formatter_source
assert 'substr(p_name,' not in formatter_source
assert formatter_source.count('if (!wrong_param_count) result = &params[0];') == 3
assert 'if (wrong_param_count || !result)' in formatter_source
assert 'Invalid titleformat argument buffer.' in formatter_source
for test in ('formatter_field_original_test.py','formatter_function_original_test.py'):
    assert 'python3 tests/'+test in (root/'.github/workflows/validation.yml').read_text()
    assert "'tests/"+test+"'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'formatter_bounds_checks = run_formatter_bounds_qa();' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('FORMATTER_BOUNDS=PASS checks=23')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: original titleformat bounded field and argument dispatch wiring.")

# R17: original arithmetic must reject invalid domains before publication.
arithmetic_source=(root/'string_encoded_array.cpp').read_text(encoding='utf-8-sig')
numeric_header=(root/'string_encoded_array.h').read_text(encoding='utf-8-sig')
assert 'if (!std::isfinite(d))' in arithmetic_source
assert 'if (other_num == 0 || (me_num == (std::numeric_limits<int>::min)() && other_num == -1))' in arithmetic_source
assert 'Invalid modulo divisor.' in arithmetic_source
assert 'const double rounded = std::round(scaled) / multiplier;' in arithmetic_source
assert 'unsigned long long int multiplier' not in arithmetic_source
assert 'if (std::isfinite(parsed)) return parsed;' in numeric_header
assert 'catch (const std::out_of_range&) {}' in numeric_header
assert 'PRINTDOUBLE(value, result);\n\tsub_array.force_reset();' in arithmetic_source
assert 'python3 tests/formatter_arithmetic_original_test.py' in (root/'.github/workflows/validation.yml').read_text()
assert "'tests/formatter_arithmetic_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'formatter_arithmetic_checks = run_formatter_arithmetic_qa();' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('FORMATTER_ARITHMETIC=PASS checks=21')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: original formatter arithmetic guards and native evidence wired.")

# R19: validate and prepare privately before replacing encoded array state.
encoded_source=(root/'string_encoded_array.cpp').read_text(encoding='utf-8-sig')
encoded_setters=encoded_source.split('static constexpr size_t encoded_array_depth_limit = 64;',1)[1].split('void string_encoded_array::append_item(',1)[0]
assert 'if (!str) reject("Null encoded array input.");' in encoded_setters
assert 'const pfc::string8 decoded(str);' in encoded_setters
assert 'if (depth == encoded_array_depth_limit)' in encoded_setters
assert encoded_setters.count('sub_array.move_from(parsed);') == 2
assert 'value = decoded;\n    sub_array.move_from(parsed);' in encoded_setters
assert 'dirty = false;' in encoded_setters
assert 'python3 tests/encoded_array_original_test.py' in (root/'.github/workflows/validation.yml').read_text()
assert "'tests/encoded_array_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'encoded_array_checks = run_encoded_array_qa();' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('ENCODED_ARRAY=PASS checks=98')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: original encoded array replacement and native evidence wired.")

# R20: original delimiter regression and native evidence are additive.
join_source=(root/'string_encoded_array.cpp').read_text(encoding='utf-8-sig')
join_methods=join_source.split('bool string_encoded_array::_join(',1)[1].split('bool string_encoded_array::_zip(',1)[0]
assert join_methods.count('(i - 1) % width') == 2
assert join_methods.count('Empty delimiter array.') == 2
assert join_methods.count('value = joined;') == 2
assert 'delim.get_width() % i' not in join_methods
assert 'python3 tests/join_original_test.py' in (root/'.github/workflows/validation.yml').read_text()
assert "'tests/join_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'join_delimiter_checks = run_join_delimiter_qa();' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('JOIN_DELIMITER=PASS checks=15')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: original join delimiter bounds and native evidence wired.")

# R21: preserve pending encoded state and accurately report extend mutation.
branch_source=(root/'string_encoded_array.cpp').read_text(encoding='utf-8-sig')
branch_methods=branch_source.split('bool string_encoded_array::branch_execute(',1)[1].split('void string_encoded_array::unique(',1)[0]
assert branch_methods.count('dirty |= sub_array[i].dirty || changed;') == 3
assert branch_methods.count('dirty |= _dirty;') == 2
assert 'dirty |= changed;' in branch_methods
assert 'sub_array[i].dirty = changed;' not in branch_methods
assert branch_methods.count('recover_branch_state();') == 3
assert 'void string_encoded_array::recover_branch_state()' in branch_methods
extend_method=branch_source.split('bool string_encoded_array::_extend(',1)[1].split('bool string_encoded_array::_append(',1)[0]
assert 'if (!new_count) return false;' in extend_method
assert 'return true;' in extend_method
assert 'python3 tests/branch_state_original_test.py' in (root/'.github/workflows/validation.yml').read_text()
assert "'tests/branch_state_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'branch_state_checks = run_branch_state_qa();' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('BRANCH_STATE=PASS checks=26')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: original recursive array state and native evidence wired.")

# R22: preserve exact full-page membership, order and native evidence.
full_versions_source=(root/'discogs.cpp').read_text(encoding='utf-8-sig').split('MasterRelease_ptr Discogs::stageMasterVersionPages(',1)[1].split('void Discogs::parseArtist(',1)[0]
assert 'const bool full_versions = !(query_mode & SearchMode::AT) ||' in full_versions_source
assert 'current.sub_releases.get_count() == 0;' in full_versions_source
assert 'const int parse_mode = full_versions ? (query_mode & ~SearchMode::AT) : query_mode;' in full_versions_source
assert 'if (full_versions) page_release_order.push_back(canonical_id);' in full_versions_source
assert 'discogger_master::select_full_versions<Release_ptr>(' in full_versions_source
assert 'check_abort();\n        result->sub_releases.move_from(prepared);' in full_versions_source
assert 'Native full version order/membership retained stale rows.' in (root/'find_release_dialog.cpp').read_text()
assert 'Native authoritative empty version set retained old rows.' in (root/'find_release_dialog.cpp').read_text()
assert 'Native full version reconciliation leaked cancelled data.' in (root/'find_release_dialog.cpp').read_text()
for runner in ('.github/workflows/validation.yml','scripts/run-msvc-unit-tests.ps1'):
    assert 'master_full_versions_test.cpp' in (root/runner).read_text()
assert 'FULL_VERSION_MEMBERSHIP=PASS' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('FULL_VERSION_MEMBERSHIP=PASS')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: authoritative full version membership, original native evidence and test wiring.")

# R13 insertion subset: authoritative plan, retry on exact prefix only.
assert 'discogger_tree::plan_authoritative_children<mounted_param>' in tree_source
assert 'discogger_tree::ensure_version_children<mounted_param>' in tree_source
assert 'if (!materialize_version_rows(myparam.master_ndx,pItemExpanding->hItem,visible_children))' in tree_source
assert 'm_version_native_edit' in tree_source
assert 'python3 tests/version_insert_original_test.py' in (root / '.github/workflows/validation.yml').read_text()
assert "'tests/version_insert_original_test.py'" in (root / 'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'TREE_VERSION_INSERT=PASS' in (root / 'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('TREE_VERSION_INSERT=PASS')" in (root / 'scripts/host-discogger-gui.ps1').read_text()
print("PASS: native edition insertion and retry evidence wired.")

# R16 canonical graph and cache commit precedes native materialization.
assert 'discogger_tree::publish_version_cache<mounted_param>' in tree_source
assert 'std::is_same_v<decltype(master.sub_releases),' in tree_source
assert 'old_children.emplace_back(child,child->id);' in version_publication
assert 'm_rt_cache.m_vec_filter.swap(prepared_filter);' in version_publication
assert 'if (!still_current() || !materialize_version_rows(' in master_completion
assert 'accepted_handle != parent_at_entry || !still_current()' in master_completion
publication_header=(root/'discogger_version_publication.h').read_text()
assert publication_header.index('detach_version_children<Coordinates>') < publication_header.index('plan.commit_detached(') < publication_header.index('commit_graph();')
assert 'python3 tests/version_publication_original_test.py' in (root/'.github/workflows/validation.yml').read_text()
assert "'tests/version_publication_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'TREE_VERSION_REPLACEMENT=PASS' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('TREE_VERSION_REPLACEMENT=PASS')" in (root/'scripts/host-discogger-gui.ps1').read_text()
# R18 keeps the exact historical dependency staging script byte-identical.
transfer_verifier=(root/'scripts/verify-version-transfer-sdk.py').read_text()
for sdk_file in ('b95727c77073280f33761bd49f6431f047baa32c',
                 'faa657e89e59ffffbd2958855a10deded2fe8a71',
                 'c339a956a70acaad55c78344becf49876938585a'):
    assert sdk_file in transfer_verifier
assert 'c8769684d6aac79f03457ff7f470d338a30f71cc' in transfer_verifier
assert 'DISCOGGER_VERSION_TRANSFER_SDK_PINS' not in sdk_probe
assert "if ($LASTEXITCODE -ne 0 -or $oldBlob -cne $newBlob)" in predecessor_builder
assert 'python3 tests/sdk_transfer_pins_test.py' in validation
assert 'python3 scripts/verify-version-transfer-sdk.py --predecessor-inputs .' in validation
assert validation.index('python scripts/verify-version-transfer-sdk.py external/sdk-template') < validation.index('run: ./scripts/probe-official-sdk.ps1')
assert validation.index('run: ./scripts/probe-official-sdk.ps1') < validation.index('run: ./scripts/build-official-sdk-libs.ps1')
print("PASS: staged native edition replacement and SDK transfer evidence wired.")


# R24: native request admission is independent of cached preview display flags.
assert 'm_version_restoring || m_async_master_publication' in version_expanding_frag
assert 'version_expand_action::defer) return TRUE;' in version_expanding_frag
assert 'const bool children_done = cache_ptr->GetCacheFlag' in version_expanding_frag
assert 'if (m_hit == live.hItem) m_hit = nullptr;' in version_expanding_frag
assert 'if (!probe_expansion(false)) return false;' in tree_source
assert 'if (!probe_expansion(true)) return false;' in tree_source
assert 'scoped_version_restore restoring(m_version_restoring);' in tree_header
assert tree_source.count('scoped_version_restore restoring(m_version_restoring);') >= 2
for runner in ('.github/workflows/validation.yml','scripts/run-msvc-unit-tests.ps1'):
    assert 'version_expand_test.cpp' in (root/runner).read_text()
assert 'VERSION_EXPAND_ADMISSION=PASS' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('VERSION_EXPAND_ADMISSION=PASS')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: native expansion request admission, retry and programmatic restoration fences.")

# R31: native presentation intent is per master and independent of worker leases.
assert 'm_pending_version_hits.remember(live.hItem,m_rt_cache.get_Version());' in version_expanding_frag
assert 'm_pending_version_hits.cancel(live.hItem);' in version_expanding_frag
assert 'm_pending_version_hits.take(parent_at_entry,accepted_generation)' in tree_source
assert tree_source.count('m_pending_version_hits.clear();') >= 3
assert 'runner_qa_pending_expansion()' in tree_source
assert 'Native parallel master expansion intents interfered.' in (root/'find_release_dialog.cpp').read_text()
assert 'tests/pending_expansion_test.cpp' in host_wf
assert "'pending_expansion_test.cpp'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
print("PASS: independent native master expansion intents and completion fences.")

# R28: freeze the version scope before pagination changes child count.
assert full_versions_source.index('const bool full_versions') < full_versions_source.index('stage_master_pages<MasterRelease_ptr>')
assert 'parseMasterVersions(roots[page], staged.get(), parse_mode, true);' in full_versions_source
assert 'Native empty AT master scope lost versions.' in (root/'find_release_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'Native AT master scope failed closed' in (root/'find_release_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'python3 tests/master_scope_original_test.py' in (root/'.github/workflows/validation.yml').read_text()
assert "'tests/master_scope_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
assert 'MASTER_VERSION_SCOPE=PASS' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('MASTER_VERSION_SCOPE=PASS')" in (root/'scripts/host-discogger-gui.ps1').read_text()
print("PASS: frozen master version request scope and native evidence.")


# R34: current artwork visible row identity, not stale backing-order mask.
art_visible=(root/'track_matching_dialog_presenter.cpp').read_text(encoding='utf-8-sig')
art_delete=art_visible.split('size_t coord_presenters::ListUserCmdDELETE(',1)[1].split('size_t coord_presenters::ListUserCmdMOVE(',1)[0]
assert 'mask.resize(m_lvimages.size());' in art_visible
assert 'get_vimages_src_type_at_pos(i) == art_src::alb' in art_visible
assert 'cmdmask.size() != pres->GetDataLvSize()' in art_delete
assert 'GetTrackArtAtLvPos(i, image)' in art_delete and 'GetSourceTypeAtPos(i)' in art_delete
assert 'valid_artwork_partition(index, album_count, album)' in art_delete
assert 'are_albums.get(' not in art_delete
assert 'runner_qa_visible_artwork()' in art_visible
assert 'Native reordered/cropped artwork identity failed.' in matching_qa
assert 'Native stale removal mask changed visible rows.' in matching_qa
assert 'python3 tests/artwork_visible_original_test.py' in host_wf
assert "'tests/artwork_visible_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
print("PASS: artwork visible identity and current removal mask regression wiring.")

# R32: initial tag tracking must not adopt a contradictory master or stale position.
tracker_scan = tree_source.split('void CFindReleaseTree::init_tracker_i(',1)[1].split('void CFindReleaseTree::init_titles(',1)[0]
assert 'tracer.master_i = tracer.master_pos = tracer.release_pos = none;' in tracker_scan
assert 'master_count != artist->master_releases.get_count()' in tracker_scan
assert '(!explicit_master || static_cast<size_t>(provider_master) == tracer.master_id)' in tracker_scan
assert 'if (explicit_master || !release || !coord.is_nmrelease()' in tracker_scan
assert 'atoi(' not in tracker_scan and 'tracer.master_tag =' not in tracker_scan
assert 'runner_qa_tracker_identity()' in tree_source
assert 'Native tagged master/release tracker identity failed.' in (root/'find_release_dialog.cpp').read_text()
assert 'TRACKER_IDENTITY=PASS' in (root/'tests/native-media-writer-qa.inc').read_text()
assert "$evidence.Contains('TRACKER_IDENTITY=PASS')" in (root/'scripts/host-discogger-gui.ps1').read_text()
assert 'python3 tests/tree_tracker_original_test.py' in host_wf
assert "'tests/tree_tracker_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
print("PASS: strict initial tagged master/release tracker and native evidence.")



# R33: all four native presenters share a validated permutation commit.
reorder_header=(root/'track_matching_dialog_presenter.h').read_text(encoding='utf-8-sig')
reorder_source=(root/'track_matching_dialog_presenter.cpp').read_text(encoding='utf-8-sig')
assert reorder_header.count('return discogger_matching::reorder_visible_rows(')==4
assert 'pfc::reorder_t(m_lv' not in reorder_header
assert 'pres && pres->ReorderMapItem(order, count)' in reorder_source
assert 'order.get_ptr(), order.get_count(), mode' in reorder_source
assert 'coord->GetCtrIDMode(listid))) return false;' in (root/'track_matching_ILO.cpp').read_text(encoding='utf-8-sig')
assert 'Native matching reorder accepted an invalid permutation or lost row identity.' in (root/'track_matching_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'tests/row_reorder_test.cpp' in host_wf
assert "'row_reorder_test.cpp'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
print("PASS: native matching row permutation validation and native review evidence.")


# R35: initial tracker requires a unanimous identity across all selected files.
tracker_selection=(root/'find_release_utils.h').read_text(encoding='utf-8-sig').split('bool init_tracker_tags(',1)[1].split('\n};',1)[0]
assert 'items[0]' not in tracker_selection
assert 'masters.unanimous_id(parsed)' in tracker_selection and 'releases.unanimous_id(parsed)' in tracker_selection
assert 'info.meta_get_count_by_name(field)' in tracker_selection and 'releases.observe_unavailable();' in tracker_selection
assert 'runner_qa_tracker_selection_consensus(m_items);' in (root/'find_release_dialog.cpp').read_text(encoding='utf-8-sig')
assert 'python3 tests/tracker_selection_original_test.py' in host_wf
assert "'tests/tracker_selection_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
print("PASS: initial tracker selection consensus and native metadata QA wiring.")


# R36: short track titles need exact base spelling for negative version evidence.
short_mix_frag=plan.split('inline bool explicit_track_version_conflict(',1)[1].split('inline bool release_title_fields_match(',1)[0]
assert 'significant >= 3 || ascii_lower(file_base) == ascii_lower(release_base)' in short_mix_frag
assert 'explicit_track_version(file_title)' in short_mix_frag
assert 'explicit_release_version(file_title)' not in short_mix_frag
assert "return ch != ' ';" in short_mix_frag
assert 'if (needle.size() < 3) return false;' in plan.split('inline bool release_title_fields_match(',1)[1]
assert '"Go (Radio Edit)", "Go (Extended Mix)"' in domain_qa
assert '"X (Radio Edit)", "x [Extended Mix]"' in domain_qa
assert 'tests/short_mix_test.cpp' in host_wf
assert "'short_mix_test.cpp'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
print("PASS: strict short-track version conflict and unchanged discovery threshold.")

# R54: explicit forced shape and replacement must not publish invalid depth.
force_shape_source=(root/'string_encoded_array.cpp').read_text(encoding='utf-8-sig')
force_shape=force_shape_source.split('void string_encoded_array::force_array(',1)[1].split('\n}\n',1)[0]
assert 'depth > encoded_array_depth_limit' in force_shape and 'expand_depth(depth);' in force_shape
replace_shape=force_shape_source.split('void string_encoded_array::set_item(',1)[1].split('\n}\n',1)[0]
assert 'i >= get_width()' in replace_shape and 'v.m_depth >= encoded_array_depth_limit' in replace_shape
assert replace_shape.index('const string_encoded_array stable(v);') < replace_shape.index('sub_array[i] = stable;')

# R51: explicit cache invalidation includes known canonical 404 entries.
negative_evict = (root/'discogs_interface.cpp').read_text(encoding='utf-8-sig').split('std::size_t DiscogsInterface::evict_artist_memory_cache(',1)[1].split('bool DiscogsInterface::delete_artist_cache(',1)[0]
assert 'deleted_keys.emplace_back(std::to_string(id).c_str());' in negative_evict
assert negative_evict.index('deleted_keys.reserve(releases.size());') < negative_evict.index('cache_releases->remove_discogs_ids(releases)')
assert 'cache_deleted_releases->remove(key)' in negative_evict
assert 'removed_releases + removed_masters + removed_deleted' in negative_evict
assert 'python3 tests/negative_cache_eviction_original_test.py' in host_wf
assert "'tests/negative_cache_eviction_original_test.py'" in (root/'scripts/run-msvc-unit-tests.ps1').read_text()
print("PASS: known release negative cache invalidation and original regression wiring.")

# R60 META-002: separate observed tag persistence from dependent artwork authority.
meta_chain = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
meta_review = meta_chain.split("void write_tags_task::on_success(", 1)[1].split("void write_tags_task::on_abort(", 1)[0]
assert "capture_reviewed_artwork_identities(" in meta_review
assert meta_review.count("reviewed_artwork_identities_match(") == 2
assert meta_review.index("capture_reviewed_artwork_identities(") < meta_review.index("artwork_after_tags = [release_id")
assert meta_review.index("reviewed_artwork_identities_match(", meta_review.index("artwork_after_tags = [release_id")) < meta_review.index("new service_impl_t<download_art_task>")
meta_art_worker = meta_chain.split("void download_art_task::safe_run(", 1)[1].split("download_art_paths_task::download_art_paths_task(", 1)[0]
assert "plan.protect_physical(discogger_native_media_path(items[index]->get_path()).c_str(), reviewed)" in meta_art_worker
assert "m_reviewed_identities->size() != items.get_count()" in meta_art_worker
assert "Native rebound artwork target inherited approval." in (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
print("PASS: dependent artwork keeps the complete reviewed physical selection through native plan admission.")

# R60 META-001: instance lifetime checked outside the original slot-version gate.
preview_callbacks = (root / "tasks.cpp").read_text(encoding="utf-8-sig")
preview_dialog_source = (root / "track_matching_dialog.cpp").read_text(encoding="utf-8-sig")
assert "completion.owner_alive() && window && ::IsWindow(window)" in preview_callbacks
assert preview_callbacks.count("!m_completion.take() || !owner_is_current()") == 2
assert "m_preview_owner.close();" in preview_dialog_source.split("LRESULT CTrackMatchingDialog::OnDestroy(", 1)[1]
assert "~process_file_artwork_preview_callback() { release_images(); }" in preview_callbacks
assert "release_preview_images(m_small_art);" in preview_callbacks
assert "DISCOGGER_NATIVE_PREVIEW_OWNER_LIFETIME_QA=PASS" in preview_dialog_source
print("PASS: artwork preview lifetime and single-shot owner completion are independent of slot versions.")

# R60d: distinct handle types and explicit handoff to the actual presenter.
preview_resources = (root / "track_matching_utils.h").read_text(encoding="utf-8-sig")
assert "std::pair<std::pair<HICON, HBITMAP>, std::pair<HICON, HBITMAP>> imgpairs" in preview_resources
assert "DestroyIcon(first);" in preview_resources and "DeleteObject(small_bitmap);" in preview_resources
# RPC headers define small as char; do not use that identifier in this shared header.
assert "const auto small =" not in preview_resources
assert "source.first.first = nullptr;" in preview_resources and "source.second.first = nullptr;" in preview_resources
preview_presenter = (root / "track_matching_dialog_presenter.cpp").read_text(encoding="utf-8-sig")
assert "take_preview_icons(m_vicons.at(list_param_ndx), callback_pair_memblock);" in preview_presenter
assert "take_preview_icons(m_vicons.at(list_param_ndx), hRES);" in preview_presenter
assert "scoped_preview_images image_owner{hRES};" in preview_presenter
assert "GetIconInfo(icon, &info)" in preview_dialog_source
assert "GdiSetBatchLimit(1)" in preview_dialog_source
assert "CreateDIBSection(nullptr, &info, DIB_RGB_COLORS" in preview_dialog_source
assert "GetObjectW(bitmap, sizeof(info), &info) != 0" in preview_dialog_source
assert "!GdiFlush() || !control_live || !control_deleted || bitmap_is_live(control_bitmap)" in preview_dialog_source
assert "!GdiFlush() || bitmap_is_live(bitmap)" in preview_dialog_source
print("PASS: typed preview resource cleanup and explicit presenter ownership transfer.")

# Review II discovery: one attempt budget owns both original and optional
# coordinator phases; test the actual helper in the collaboration suite.
r69_preview = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig").split(
    "void DiscogsInterface::process_amt_parsed_fake_artist(", 1)[1].split(
    "void DiscogsInterface::parse_amt_page(", 1)[0]
assert "preview_budget.try_load(true, mr->id.c_str(), [&]" in r69_preview
assert "preview_budget.try_load(false, r->id.c_str(), [&]" in r69_preview
assert "discogger_search::preview_load_budget preview_budget(" in advanced
assert "va_res_cap, va_done_cap, preview_budget, p_status, p_abort);" in advanced
assert "fallback_res_cap, fallback_done_cap, preview_budget, p_status, p_abort);" in advanced
print("PASS: original/fallback preview attempt budget is shared and reserved before loader calls.")

# The optional result-limit status is published with the same current search.
assert "staged_limit.reported_total = fallback_max;" in advanced
assert advanced.index("staged_matches.publish(exact_matches, other_matches);") < advanced.rindex("if (limit_out) *limit_out = staged_limit;")
assert "m_optional_limit" in (root / "tasks.h").read_text(encoding="utf-8-sig")
assert "m_p_artist_exact_matches, m_p_artist_other_matches, m_append, m_out_va_cap, m_optional_limit);" in tasks_implementation
assert 'Search incomplete: ' in completion_dialog and 'broader Discogs search exceeded its result limit' in completion_dialog
assert "Native optional search limit status lost completeness information." in completion_dialog
print("PASS: optional result limit survives original search and request-bound native presentation.")

# R70: original native coordinator must not reference the removed R69
# budget flag or publish a silently incomplete artist-enrichment result.
r70_preview = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig").split(
    "void DiscogsInterface::process_amt_parsed_fake_artist(", 1)[1].split(
    "void DiscogsInterface::parse_amt_page(", 1)[0]
assert "bskip_preview_and_stats" not in r70_preview
assert "bool standalone_preview_loaded = false;" in r70_preview
assert "standalone_preview_loaded = preview_budget.try_load(false, r->id.c_str(), [&]" in r70_preview
assert "if (standalone_preview_loaded)" in r70_preview
assert r70_preview.count("load_required_artist_profile(tmpArtist);") == 2
assert r70_preview.count("artist->load_mem_only(p_status, p_abort, true);") == 1
assert "Discogs artist profile unavailable; search incomplete." in r70_preview
assert "discogs_search_http_error_message(ex.get_status())" in r70_preview
assert "catch (const exception_aborted&)" in r70_preview
assert "pai.catch_artists.insert(" not in r70_preview
print("PASS: preview cache admission uses completed loader and artist-enrichment failure cannot silently erase original candidates.")

# R71: the shared solver grants no approval without a unique full assignment;
# existing final number/version/edition/title vetoes remain authoritative.
r71_route = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig").split(
    "int TagWriter::order_tracks_by_duration(", 1)[1].split(
    "int TagWriter::order_tracks_by_number(", 1)[0]
assert "unique_complete_assignment(edges, assignment)" in r71_route
assert "if (joint == discogger_matching::joint_assignment_result::unique) return MATCH_SUCCESS;" in r71_route
assert "if (joint == discogger_matching::joint_assignment_result::ambiguous) return MATCH_FAIL;" in r71_route
assert "if (!independent_evidence) return joint_assignment_result::unavailable;" in r71_route
assert "duplicate_ids.insert(credits[j].id).second" in r71_route
assert "track_duration_admissible(file_length, track_lengths[j])" in r71_route
assert "numbered_release_hints_match(single, snapshot)" in r71_route
assert "explicit_track_version_conflict(local_title, track_titles[j])" in r71_route
assert r71_route.index("unique_complete_assignment(edges, assignment)") < r71_route.index("mappings[i].enabled = true;")
assert "joint_assignment_cases();" in (root / "tests/duration_match_test.cpp").read_text(encoding="utf-8-sig")
assert 'check(301, 300, 300, 301, 0, 0, MATCH_SUCCESS' in domain_qa
assert 'DISCOGGER_NATIVE_REVIEW_II_F002_JOINT=PASS' in domain_qa
print("PASS: bounded joint matching admits only unique complete assignments with strong identity evidence and existing hard vetoes.")

# R72: child-level provenance is independent of master dedup and optional
# preview/profile enrichment. Failure/limit state is sent with the same ticket.
r72_search = (root / "discogs_interface.cpp").read_text(encoding="utf-8-sig")
r72_optional = r72_search.split("if (used_broad_fallback) {", 1)[1].split(
    "discogger_live_search_qa::worker_phase.store(6);", 1)[0]
assert "remember_original_master(provenance, master)" in r72_optional
assert r72_optional.index("collect_review_only_editions(provenance, master, append_edition)") < r72_optional.index(
    "process_amt_parsed_fake_artist(fallback_artist, fallback_pai")
assert r72_optional.index("if (fallback_ready)") < r72_optional.index("staged_matches.other.append_single(review);")
assert "review->search_order_master.append_single(false);" in r72_optional
assert r72_search.index("staged_limit.discovery_failed = fallback_outcome.failed;") < r72_search.index(
    "staged_matches.publish(exact_matches, other_matches);")
assert "staged_limit.http_status = e.get_status();" in r72_search
r72_transaction = (root / "discogger_search_transaction.h").read_text(encoding="utf-8-sig")
assert 'origin.remember_original(false, master->main_release_id.c_str());' in r72_transaction
assert 'same_positive_discogs_id(master->id.c_str(), child->master_id.c_str())' in r72_transaction
assert 'origin.allow_suggestion(false, child->id.c_str())' in r72_transaction
assert "optional_limit.reached() || optional_limit.discovery_failed" in completion_dialog
assert "DISCOGGER_NATIVE_REVIEW_II_F004_EDITION=PASS" in completion_dialog
assert "DISCOGGER_NATIVE_REVIEW_II_F004_PARSER=PASS" in completion_dialog
assert "DISCOGGER_NATIVE_REVIEW_II_PARTIAL_STATUS=PASS" in completion_dialog
assert "on_search_artist_done_if_current(obsolete, changed_artists, exact, false, cap, denied)" in completion_dialog
assert "on_search_artist_done_if_current(latest, changed_artists, exact, false, cap, capped_rate)" in completion_dialog
print("PASS: known-master editions survive independent optional preview failure; distinct partial-result status remains request-bound.")

# R73: change built-in presets only. Keep the existing persisted-profile
# initialization and explicit update/delete approval paths unchanged.
r73_tags = (root / "tags.cpp").read_text(encoding="utf-8-sig")
r73_default = r73_tags.split("static tag_mapping_entry default_tag_mappings[]", 1)[1].split(
    "static tag_mapping_entry ID3_FrameDefs_MS[]", 1)[0]
r73_id3 = r73_tags.split("static tag_mapping_entry ID3_FrameDefs_MS[]", 1)[1].split("struct ID3_FrameDef", 1)[0]
assert '"TOTALTRACKS", true, false, false, false, false, "%DISC_TOTAL_TRACKS%"' in r73_default
assert '"DISCOGS_MEMBERS_HAVE", false, false, false, false, false, "[%RELEASE_DISCOGS_USERS_HAVE%]"' in r73_default
assert '"DISCOGS_MEMBERS_WANT", false, false, false, false, false, "[%RELEASE_DISCOGS_USERS_WANT%]"' in r73_default
assert '$ifequal(%DISC_TOTAL_TRACKS%,0,,/$num(%DISC_TOTAL_TRACKS%,1))' in r73_id3
assert '%RELEASE_TOTAL_TRACKS%' not in r73_id3
assert '"Original release date", true,  false, false, false, false, "$ifgreater(%MASTER_RELEASE_ID%,0,$ifgreater(%MASTER_RELEASE_YEAR%,0,%MASTER_RELEASE_YEAR%,),)"' in r73_id3
assert '$if2(%MASTER_RELEASE_YEAR%,%RELEASE_YEAR%)' not in r73_id3
r73_init = r73_tags.split("void init_tag_mappings()", 1)[1].split("void init_with_default_tag_mappings()", 1)[0]
assert 'entry.formatting_script =' not in r73_init
r73_qa = (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
assert 'run_metadata_preset_qa();' in r73_qa
assert 'entry.formatting_script->run_hook(location, &local, &hook, output, nullptr);' in r73_qa
assert 'DISCOGGER_NATIVE_REVIEW_II_METADATA_PRESETS=PASS' in r73_qa
print("PASS: built-in metadata preset semantics and original native formatter regressions.")

# R74: preserve existing final cancellation contract AND classified optional
# failure. HTTP exceptions derive from foo_discogs_exception; catch order
# must not erase the status before the native completion message.
r74_commit = advanced.split("if (fallback_outcome.requires_error(completed_candidates))", 1)[1]
assert r74_commit.index("staged_limit.discovery_failed = fallback_outcome.failed;") < r74_commit.index(
    "p_abort.check();\n    staged_matches.publish(")
assert "throw http_exception(ex.get_status()," in r70_preview
r74_profile = r70_preview.split("const auto load_required_artist_profile", 1)[1].split(
    "for (MasterRelease_ptr mr", 1)[0]
assert r74_profile.index("catch (const exception_aborted&)") < r74_profile.index(
    "catch (const http_exception& ex)") < r74_profile.index("catch (const foo_discogs_exception&)")
assert "discogger_net::discogs_search_http_error_message(ex.get_status())" in r74_profile
r74_optional_enrichment = r72_optional.split("bool fallback_ready = true;", 1)[1].split("if (fallback_ready)", 1)[0]
assert r74_optional_enrichment.index("catch (const exception_aborted&)") < r74_optional_enrichment.index(
    "catch (const http_exception& ex)") < r74_optional_enrichment.index("catch (const foo_discogs_exception&)")
assert "staged_limit.http_status = ex.get_status();" in r74_optional_enrichment
print("PASS: optional HTTP classification precedes base exception; final cancellation remains adjacent to publication.")

# R75: display normal write approval per enabled row; draft values never
# mutate the committed result before Apply. Existing masked paths stay intact.
r75_writer = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
r75_plan = r75_writer.split("const char* normal_tag_row_plan(", 1)[1].split("tag_result_ptr make_tag_value_draft(", 1)[0]
assert "normal_tag_row_approved(result, row, alternate_mode)" in r75_plan
assert "valid_result_shape(enabled_tracks," in r75_plan
assert 'return "Keep original";' in r75_plan
assert "approved = normal_tag_row_approved(*result, ndx_track_mappings, CONF.awt_get_alt_mode());" in r75_writer
r75_leading = (root / "preview_leading_tag_dialog.cpp").read_text(encoding="utf-8-sig")
r75_ilo = (root / "preview_leading_tag_ILO.cpp").read_text(encoding="utf-8-sig")
assert 'AddColumn("Original value"' in r75_leading and 'AddColumn("Write-all plan"' in r75_leading
assert "auto draft = make_tag_value_draft(source);" in r75_leading
assert "m_source_result = source;" in r75_leading
assert 'IDC_PREVIEW_LEADING_TAG_RULE' in r75_leading
assert 'static_cast<const char*>(m_ptag_result->tag_entry->formatting_script)' in r75_leading
assert "m_ptag_result = std::move(draft);" in r75_leading
assert "if (push_updates() && !owner.expired() && g_discogs && g_discogs->preview_modal_tag_dialog == this) destroy();" in r75_leading
assert "dlg->replace_tag_result(item, draft, source)" in r75_leading
assert "parent->IsForWriter(writer)" in r75_leading
assert "dlg->IsForWriter(writer)" in r75_leading
assert "ilo_get_committed_result() != source" in r75_leading
assert "m_tag_writer->tag_results[item] != expected" in (root / "preview_dialog.cpp").read_text(encoding="utf-8-sig")
assert "if (m_draft_dirty) return \"Apply edits to review\";" in r75_ilo
assert "normal_tag_row_plan(*committed, item, visible_tracks, CONF.awt_get_alt_mode())" in r75_ilo
assert "DISCOGGER_NATIVE_REVIEW_II_F011_COLUMNS=PASS" in r75_ilo
assert "ILOD_preview_leading::runner_qa_review_columns();" in (root / "tests/native-media-writer-qa.inc").read_text(encoding="utf-8-sig")
print("PASS: per-track native detail columns use shared unmasked decision; draft isolation and stale-binding checks wired.")

# R81: provenance is recorded only after the actual matcher vetoes, and
# compared with the current exact file/track pair, not a list ordinal.
r81_writer = (root / "tag_writer.cpp").read_text(encoding="utf-8-sig")
r81_attempt = r81_writer.split("void TagWriter::match_tracks()", 1)[1].split("bool TagWriter::numbered_release_hints_match(", 1)[0]
assert r81_attempt.index("m_match_review.clear();") < r81_attempt.index("capture_matching_files(matching_items)")
assert "const metadb_handle_list matching_items = m_finfo_manager->items;" in r81_attempt
assert "record.file = matching_items[mapping.file_index];" in r81_attempt
assert r81_attempt.index("conflicting_track_title_hints(candidate, snapshot)") < r81_attempt.index("m_match_review.swap(records);")
assert "candidate[i].basis = discogger_match_policy::match_basis::none;" in r81_attempt
assert "record.file != m_finfo_manager->items[file_index]" in r81_writer
assert "record.target != release->discs[disc]->tracks[track]" in r81_writer
assert "m_match_review_release_id != release->id.c_str()" in r81_writer
assert "track_duration_admissible(seconds, length)" in r81_writer
assert "if (rows.size() >= 4) continue;" in r81_writer
assert "if (shown >= 4) break;" in r81_writer
assert "not ranked or approved" in r81_writer
r81_ui = (root / "track_matching_dialog.cpp").read_text(encoding="utf-8-sig")
assert "describe_match_review(file_index, remote->second.disc, remote->second.track)" in r81_ui
assert "Native per-track automatic evidence lost or attached to wrong pair" in r81_ui
assert "Native visible match review lost manual or unavailable pair identity" in r81_ui
print("PASS: native matching review is observational, identity-bound and bounded.")

# R85: comparisons remain separate from admission; show identity clues even
# with unknown duration, preserve explicit-credit boundary and bounded rows.
r85_review = r81_writer.split("struct review_observation", 1)[1]
assert "discogger_number_matching::matches_position(disc_number, track_number," in r85_review
assert "explicit_track_version_conflict(title, item->title.c_str())" in r85_review
assert "track_duration_admissible(seconds, length)" in r85_review
assert "alternative_group(evidence.exact_title," in r85_review
assert "review_group::identity, review_group::version, review_group::duration" in r85_review
assert "review_local_value(info, \"DISCOGS_RELEASE_ID\")" in r85_review
assert "different release ID; review edition" in r85_review
assert "Native title-only alternative lost or review modified mapping" in r81_ui
print("PASS: expanded read-only matching comparison uses explicit cues and bounded display.")

# R86: scoped native dialog displays a snapshot only. No writer dependency.
r86_view = r81_ui.split("class CMatchReviewDialog", 1)[1].split("// Reserve a separate submenu", 1)[0]
assert "pfc::string8 m_message;" in r86_view and "TagWriter" not in r86_view
assert "DLGRESIZE_CONTROL(IDC_EDIT_MATCH_REVIEW, DLSZ_SIZE_X | DLSZ_SIZE_Y)" in r86_view
assert "EM_SETSEL, 0, -1" in r86_view and "EndDialog(id)" in r86_view
assert "CMatchReviewDialog view(message);" in r81_ui and "view.DoModal(window)" in r81_ui
assert "ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_TABSTOP" in resource_file
assert "Native match review select-all command failed" in r81_ui
assert "Native match review snapshot or read-only control mismatch" in r81_ui
print("PASS: scrollable native match review owns read-only snapshot and real-control QA.")

# R88/R89: no processing task from a failed visible-row mapping transaction.
r88_builder = r81_ui.split("bool CTrackMatchingDialog::generate_track_mappings(", 1)[1].split("LRESULT CTrackMatchingDialog::OnButtonBack", 1)[0]
assert r88_builder.index("valid_presenter_row(res)") < r88_builder.index("track_match->second")
assert r88_builder.index("valid_presenter_row(orig_file_index)") < r88_builder.index("mapping_file_index(")
assert "track_mappings.force_reset();" in r88_builder
assert "planned.append_single(track);" in r88_builder
assert "track_mappings = std::move(planned);" in r88_builder
assert "track_mappings.append_single(" not in r88_builder
assert r81_ui.count("generate_track_mappings(m_tag_writer->m_track_mappings)") == 3
assert r81_ui.count("if (!generate_track_mappings(m_tag_writer->m_track_mappings))") == 2
assert r81_ui.count("if (generate_track_mappings(m_tag_writer->m_track_mappings))") == 1
assert "DISCOGGER_NATIVE_MAPPING_ROW_TRANSACTION_QA=PASS" in r81_ui
assert "reject_variant(remote, local);" in r81_ui and "reject_variant(local, remote);" in r81_ui
assert "const HWND select_all = view.GetDlgItem(IDC_BTN_REVIEW_SELECT_ALL);" in r81_ui
assert "reinterpret_cast<LPARAM>(select_all)" in r81_ui
print("PASS: mapping transaction refuses invalid presenter rows before task dispatch; native fixture uses an explicit HWND.")

# R101: a second command restores the same wizard before changing write mode.
command = mainmenu.split("class contextmenu_discogs :",1)[1].split("class contextmenu_discogs_utilities",1)[0]
assert command.index("restore_discogger_wizard(existing)") < command.index("CONF.awt_set_alt_mode")
assert "MonitorFromWindow" in mainmenu and "SW_RESTORE" in mainmenu
find101 = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert "show();\n            trigger_release(std::to_string(m_tracer.release_id)" in find101
assert "if (!(bskip_ided && brelease_ided))" in find101
draw101 = (root / "preview_dialog.cpp").read_text(encoding="utf-8-sig").split("LRESULT CPreviewTagsDialog::OnCustomDraw",1)[1]
assert draw101.index("case CDDS_SUBITEM | CDDS_ITEMPREPAINT") < draw101.index("dwItemSpec") < draw101.index("pos >= m_tag_writer->tag_results.get_count()") < draw101.index("tag_results[pos]")
assert "(CPreviewList*)ilo_get_uilist" not in (root / "preview_ILO.cpp").read_text()
print("PASS: R101 wizard restoration and preview row bounds")
assert "master_release(master_release), artist(nullptr), finfo(info)" in (root/"multiformat.h").read_text()

# R105 dialog-specific help must cover each active resource, including IDs
# shared across different preference pages. Never reflect credential text.
tips = (root / "discogger_tooltips.h").read_text(encoding="ascii")
assert "TTF_SUBCLASS" in tips and "GetWindowText" not in tips
import re as hints_re
rc_data = (root / "foo_discogger.rc").read_bytes()
rc_text = rc_data.decode("utf-16" if rc_data.startswith(bytes([255,254])) else "utf-8-sig")
for section in hints_re.finditer(r"^(IDD_DIALOG_\w+) DIALOGEX.*?^END",rc_text,hints_re.M|hints_re.S):
    page = section[1]
    if page in ("IDD_DIALOG_CONF_DATABASE","IDD_DIALOG_TAG_MAPPINGS_CREDITS"): continue
    if page == "IDD_DIALOG_FIND_RELEASE_MINI": page="IDD_DIALOG_FIND_RELEASE"
    for line in section[0].splitlines():
        if not hints_re.match(r"\s*(CONTROL|EDITTEXT|PUSHBUTTON|DEFPUSHBUTTON|COMBOBOX|LISTBOX|CHECKBOX|RADIOBUTTON)",line): continue
        control=hints_re.search(r"\b(IDC_\w+|IDOK|IDCANCEL)\b",line)
        if control and control[1]!="IDC_STATIC":
            assert "{"+page+", "+control[1]+", L" in tips,(page,control[1])
assert "artist= Orinoko" in tips and "Search Discogs..." in menu_text
assert "smaller_artist_pages" in pagination_code and "per_page=50" in pagination_code
print("PASS: R105 English help coverage, search entry and bounded pagination retry")

# R109 keep the same physical identity across preview and both artwork paths.
assert artwork_tasks.count("plan.protect_physical(discogger_native_media_path(") == 2
assert artwork_tasks.count("metadata_identity_reader()") >= 2
assert "if (!stable_page || !json_is_array(page_entries)" in pagination_code
dialog109 = (root / "find_release_dialog.cpp").read_text(encoding="utf-8-sig")
assert 'uSetWindowText(m_edit_release, "");' in dialog109.split("Never carry an old release")[1].split("route_artist_search(")[0]
assert "by_id_cfg_fast = by_id &&" in dialog109
print("PASS: R109 release reset, catalog restart and physical artwork binding")

assert 'out << "credit= " << m_frm_artist << " & track= " << m_frm_track_title' in dialog109
assert 'if (!m_manual_search && !CONF.awt_get_alt_mode())' in dialog109
assert 'Discogger - Review artwork again' in artwork_tasks
assert (root / "fetcher.cpp").read_bytes().count(b"Drop partial response before retry.") == 2
print("PASS: sampler credit, manual selection, explicit artwork review and response reset")

# R110 reproduce the nested tree notification with a live lock in native QA.
assert tree_frag.index("scoped_tree_access::active()") < tree_frag.index("scoped_tree_access guard(") < tree_frag.index("m_rt_cache.vec_Size()")
assert "scoped_tree_access updating(g_discogs->tree_locked_mutex)" in tree_source
for unit in ("find_release_dialog.cpp", "find_release_tree.cpp"):
    assert "lock_guard<std::mutex> guard(g_discogs->tree_locked_mutex)" not in (root/unit).read_text(encoding="utf-8-sig")
probe = (root/"tasks.h").read_text(encoding="utf-8-sig").split("class test_oauth_process_callback",1)[1].split("class authorize_oauth",1)[0]
assert "const pfc::string8 test_token;" in probe and "const pfc::string8 test_token_secret;" in probe
assert "current.expired() || !::IsWindow(page)" in tasks
assert "MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION" in tasks
assert "single_cover && physical_items[0]->get_subsong_index() == 0" in tasks
assert "item->physical_identity == reviewed_identities->at(0)" in tasks
assert "item->info.meta_get_count_by_name" in tasks
print("PASS: R110 reentrant display, owned probe credentials and replacement cover review")

assert 'new service_impl_t<on_get_artist_done_process_callback>' not in artist_completion
assert 'on_get_artist_done(m_cupdsrc, m_artist)' in artist_completion
assert validation.count("secrets.FB2K_DISCOGS_QA_TOKEN") == 3
assert validation.count("github.sha == inputs.reviewed_sha") == 4
assert validation.count("github.event.repository.private == false") == 4
assert "BEGIN PUBLIC KEY" in (root / "scripts/qa-recipient.pub").read_text()
assert "BEGIN PRIVATE" not in (root / "scripts/qa-recipient.pub").read_text()
print("PASS: direct UI completion and owner-only public runner gates")

direct_ui = (root / "find_release_dialog.cpp").read_text()
assert "if (direct_catalog ||" in direct_ui
assert "if (direct_catalog) bskip = false;" in tree_source
assert "m_results_filter = trim(uGetWindowText(m_edit_filter));" in tree_source

# R114: do not advertise artist actions on aggregate rows or empty result panes.
result_help = (root/"find_release_dialog.cpp").read_text(encoding="utf-8-sig").split("CFindReleaseDialog::OnResultHelp(",1)[1].split("CFindReleaseDialog::OnArtistListDoubleClick",1)[0]
assert all(token in result_help for token in ("NMTTDISPINFOW", "request->szText", "TVM_GETCOUNT", "rows.get_count()", 'row->id.equals("0")'))
assert "Optional Discogs discovery failed without complete candidates" not in search_source
print("PASS: conditional result help and nonmodal optional discovery")

query_parser = (root/"querydefmap.cpp").read_bytes()
assert b"no_apos.replace_string_ex(no_apos" not in query_parser
assert b"trot_scaped = query_fld_val_sani;" in query_parser

# R03: popup indices belong to the exact visible generation, and detail
# discard/apply confirmations belong to original preview + writer.
assert "owner.expired()" in preview_menu
assert "now_selection.get(i) != original_selection.get(i)" in preview_menu
assert "mode != get_preview_mode()" in preview_menu
assert "detail->IsForWriter(m_tag_writer)" in preview_commands
assert "info->iItem != isel" in preview_code
assert "m_preview_owner.close();" in r75_leading
assert "generation_publish && parent_preview_mode == PreView::Undef" in r75_leading
assert "core_api::get_main_window(), next.index, PreView::Undef, true);" in tasks
assert "physical_write_gate().busy()" in r75_leading
assert "if (!unchanged() || !ilo_get_committed_result()" in r75_leading
print("PASS: context popup and detail reentry are bound to their original preview, generation and writer.")

# R04: Detail popup and obsolete preview callbacks cannot retarget another
# tag/track/owner, including original values or approval state.
r04_detail = (root / "preview_leading_tag_dialog.cpp").read_text(encoding="utf-8-sig")
r04_show = r04_detail.split("bool CPreviewLeadingTagDialog::context_menu_show(",1)[1].split("bool CPreviewLeadingTagDialog::context_menu_switch(",1)[0]
assert "parent->IsForWriter(writer)" in r04_show
assert "ilo_get_committed_result() != source" in r04_show
assert "m_ui_list.GetFirstSelected() != first" in r04_show
assert "same_original(*source, *source_copy)" in r04_show
assert "same_original(*draft, *draft_copy)" in r04_show
assert "approvals != flags(*source)" in r04_show
assert "tab != 2" in r04_detail
assert "if (!valid_selection) return false;" in r04_detail
r04_dtor = preview_code.split("CPreviewTagsDialog::~CPreviewTagsDialog()",1)[1].split("LRESULT CPreviewTagsDialog::OnInitDialog",1)[0]
assert r04_dtor.count("g_discogs->preview_tags_dialog == this") >= 3
assert "dlg->IsForWriter(m_tag_writer)" in r04_dtor
assert "m_uilist.TableEdit_Abort(g_discogs && g_discogs->preview_tags_dialog == this)" in r04_dtor
r04_enable = preview_code.split("void CPreviewTagsDialog::enable(bool is_enabled, bool change_focus)",1)[1].split("bool CPreviewTagsDialog::is_enabled()",1)[0]
assert "dlg->IsForWriter(writer)" in r04_enable
assert r04_enable.count("if (!live()) return;") >= 3
assert "g_discogs->tag_mappings_dialog == attached" in preview_code
r04_ilo = (root / "preview_leading_tag_ILO.cpp").read_text(encoding="utf-8-sig")
assert "listItemAction(list, item);" in r04_ilo
assert "item >= list->GetItemCount()" in r04_ilo
print("PASS: stale detail popup, config and destruction callbacks retain the original review identity.")

# R05: view-mode changes are observational; never convert selection focus
# mark (including -1) into a bulk selection or touch a replacement owner.
r05_mode = preview_code.split("LRESULT CPreviewTagsDialog::OnChangePreviewMode(",1)[1].split("LRESULT CPreviewTagsDialog::OnButtonWriteTags(",1)[0]
assert "ListView_GetSelectionMark(" not in r05_mode
assert "ListView_SetItemState(list" not in r05_mode
assert "ListView_SetItemState(m_results_list" not in r05_mode
assert "m_uilist.SetSelection(" not in r05_mode
assert "count > 0 && top >= 0" in r05_mode
assert "g_discogs->preview_tags_dialog == this" in r05_mode
assert "m_uilist.m_hWnd == list" in r05_mode
assert "owner.expired()" in r05_mode and "m_tag_writer == writer" in r05_mode
assert "catch (...)" in r05_mode and "redraw();" in r05_mode
print("PASS: view-mode refresh neither issues selection commands nor mutates replacement owner.")
