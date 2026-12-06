# Discogs online search pagination integrity

The online Discogs API may return valid-looking pagination metadata without
providing the corresponding number of items in its actual JSON array.
An incomplete response can masquerade as an empty/missing release and can
also poison cached artist-release and master-version lists.

The draft Discogger branch checks the actual `results`, `releases` or
`versions` JSON array in **both** online page-fetching overloads. The
helper `discogger_cache::valid_online_payload_count` verifies the exact item
count for each page, including the last partial page and both valid forms
of zero-result pagination (`pages=0` and `pages=1`).

Malformed or incomplete results throw a descriptive exception before
publishing the staged page list. They are not interpreted as successful
no-result matches; the caller can retry after a temporary server failure.

## Regression qualification

- `tests/cache_pages_test.cpp` includes missing/short/excess pages, final
  partial pages and empty-result cases.
- `tests/source_contracts.py` verifies checks in **both** actual online
  fetching overloads and guards against accidental removal.
- Linux C++17 and MSVC Win32/x64 unit tests are part of the ordinary Draft
  PR workflow, followed by the existing full DLL/real host/GUI hard gate.

## Conservative original-result confidence

The original search may contain a complete but unrelated title (for example,
"Only You & Me" while requesting "Only You") or a different named remix.
Such results must **not** suppress the bounded review-only fallback. The
production search helper now compares the full normalized title, or the full
title following the *first* Discogs artist/title separator, and rejects
conflicting explicit version suffixes. An unsuffixed master remains a
possible review-only hit; no heuristic can authorize a tag write or confirm
a release identity. Positive/negative native and portable regression cases
cover artist credits, Unicode punctuation, remixes and master children.

## Limits

These tests do not prove that all four user-reported missing Discogs releases
are found through authenticated live queries. They also do not prove safe
metadata/artwork/replaygain/CUE writes to disposable MP3 or FLAC fixtures.
Until independent tests and upstream rights review are complete, no merged
or distributed binary may be treated as approved.

## SHA-specific native regression evidence

The first CI run containing the page-length tests, `39617180905` on
`8cce334391121e894b735adb9e8ef5db133838fd`, FAILED in the MSVC
unit matrix because the predicate was referenced in the test/callers but
its actual header definition was absent. Commit
`c70ae00ac3b62ca9a0c60961b0d098369ed0a115` adds that definition
and a source contract requiring it. This historical failed run does not
qualify the fix; use only a subsequent CI run at the exact current SHA
for PASS claims.

## Release-title index fallback (review-only)

After an original structured search with no plausible release-title hit,
Discogger now first queries the dedicated Discogs `artist` +
`release_title` + `type=release` index, including for single artists.
Featuring/x/×/vs collaborations use the first credited participant as a
search hint; ampersand-only duos retain the full credit. The optional
partner/title and broad-title phases remain separate, with at most three
requests total. Track-only discovery never uses the release-title filter.
UTF-8 values are encoded as independent fields. No result is auto-approved;
all identities and editions remain REVIEW_REQUIRED. Five known release-ID
plan regressions do not constitute authenticated native live acceptance.

## Version-specific artist-scoped discovery

When an exact edition, named remix or remaster has no plausible original hit,
a solo artist now receives a second targeted `artist + release_title +
type=release` query using the recognized base title, before the broad
`q` query. The original full version is queried first and never discarded.
For collaborations, the existing artist, partner/title and broad phases
remain intact. Track-only requests never enter the release-title index.
The three-request ceiling, UTF-8 percent encoding, manual REVIEW_REQUIRED
classification and original media/tag no-write boundaries remain unchanged.
Portable positive/negative tests and native Win32/x64 foobar host fixtures
exercise the real planner; live OAuth acceptance is still separate.

## Numeric identity aliases and atomic master pages

Discogs IDs are decimal identities, not distinct strings with optional leading
zeros. A URL such as `/release/00038012673-Title` resolves to `38012673`.
Bounded artist search deduplicates padded/canonical IDs before ranking. The
actual native advanced-search tree deduplicates release and master IDs
separately, preserving the first row and search order. Master-version staging
rejects padded/unpadded duplicates across pages before publication; its
parser canonicalizes child IDs before lookup. Invalid, zero, overflowing and
nonnumeric IDs are rejected. Source tags, CUE, media and artwork are untouched.

Portable C++17, MSVC Win32/x64, source-contract and original foobar host
synthetic GUI checks are required on the final exact SHA. None substitutes
for protected authenticated native live-search or owner acceptance.

## Advanced artist/title search output transaction

The real `DiscogsInterface::search_amt_artist` now stages both exact and
alternative artist buckets throughout original and optional release search,
bounded pagination, native preview loading and sorting. The two buckets are
published only after the final cancellation check. Malformed pages, exhausted
HTTP 429 retries, preview errors or user abort cannot expose partially
assembled output arrays to the caller. A completed zero-result search replaces
old rows with empty buckets. This protects the caller-facing result transaction;
it does not authorize tag writes or claim rollback of unrelated external caches.

The same publication barrier is exercised by portable C++17 and MSVC x86/x64
negative/positive tests and by actual original-foobar native Win32/x64 GUI QA
using SDK `pfc::array_t<Artist_ptr>`. Protected OAuth live-search acceptance
remains separate from these synthetic source/host checks.

## Native artist preview identity and typed child union

The owner-data artist list now treats padded and canonical decimal artist IDs
as one search-only preview identity. It retains the first row, search role and
existing cached pointers while merging genuinely new release and master child
IDs from later original/fallback phases. Release and master namespaces remain
distinct; padded child aliases do not duplicate rows. Invalid artist IDs are
rejected before exact-only visibility or selection. The existing synthetic
aggregate ID "0" is preserved solely for the multi-release preview, never as
a confirmed Discogs artist/cache identity.

Portable C++17, MSVC Win32/x64 and original foobar native GUI tests cover
positive/negative IDs, padded aliases, duplicate/invalid phases, stable roles,
partial catalog ownership and repeat no-ops. This remains review-only and
does not prove authenticated live search or authorize media/tag/CUE writes.

Repeated append callbacks now reuse the previous search-only Artist projection
pointer when the cumulative provider result adds no new typed child identity.
A newly discovered release or master still creates a fresh isolated union.
This avoids invalidating native owner-data selection and roles on duplicate
pagination/fallback callbacks while leaving canonical Artist caches untouched.

### Native advanced-search stale-tree barrier (2026-10-28)
A successful new advanced query with no matching release/master versions clears
its previous selectable release tree, even when the provider returns a valid
artist identity. Empty incremental callbacks and explicit artist selections
retain their current tree. The pure C++17 transition table and the original
Win32/x64 foobar GUI host fixture exercise clearing and restoring five known
synthetic release IDs. This is not authenticated Discogs live-search acceptance
or permission to write user media.


## Native artist identity and tracer preflight (2026-10-28)
The actual Win32/x64 artist-list callbacks, selection, profile completion,
tracer icon and context-menu refresh/navigation use a bounded positive
Discogs numeric ID parser instead of `atoi`. Padded IDs retain canonical
numeric identity; malformed, partial, negative and overflow IDs cannot
alias artist 0 or an unrelated selection. The synthetic aggregate search
row `0` may still display its combined preview but is never installed
as a physical artist tracer or opened as a Discogs artist URL.
Portable C++17/MSVC and original foobar2000 native GUI regression gates
cover positive and negative identities. No tags/media/DB/artwork writes.

## Exact official Discogs URL and API-reference lookup

The native Find Release artist/release fields accept the existing bracketed IDs,
canonical website links and exact official `https://api.discogs.com/releases/ID`
or `/artists/ID` references. Scheme, host and resource-kind case variants and
protocol-relative website share links are parsed as lookup hints; the ID is
validated as a positive signed-32-bit Discogs identity and leading zeroes are
canonicalized. API URLs must use the plural resource path and may not carry
a release-title slug. Credentials, ports, lookalike domains, mismatched kinds,
overflow, zero IDs and nested paths are rejected without changing the caller's
previous ID. Query and fragment text never supply an identity. All five known
release IDs have portable and original Win32/x64 native-host positive/negative
regressions. These URL tests do **not** establish OAuth live search, metadata
writes, edition matching or owner acceptance; every suggestion stays review-only.

## Review-only artist-name ranking (2026-10-28)

The bounded, validated artist-name scan now ranks strict case-insensitive exact
names first, followed by numbered/stripped Discogs aliases, Latin Unicode-folded
names, whole-word partial credits, and unrelated results. Only the strict
original name enters the native exact-match bucket; all aliases, folded names
and partial credits remain manual-review candidates. In particular,
`Artist (2)` is never silently treated as the exact identity of `Artist (3)`,
and `Matt` cannot match the inside of `Matthew`. The original provider IDs,
UTF-8 names, paginated results, cache, user tags and physical media are not
rewritten. Portable and MSVC Win32/x64 regression cases cover positive and
negative aliases, Unicode accents, collaboration credits and partial words;
real authenticated provider/owner acceptance remains a separate gate.

## Ranked duplicate artist identities and blank-query containment (2026-10-28)

Native bounded artist pagination now keeps the best search-only name/rank
for each canonical numeric artist ID across up to five complete pages.
A later exact title upgrades an earlier numbered alias of the same ID
without adding duplicate rows or changing canonical artist/cache objects.
Worse duplicate titles cannot downgrade an exact hit. Only a strict
case-insensitive exact name stops the scan; Unicode-folded names,
collaborators and numbered variants remain REVIEW_REQUIRED. Blank
artist names return empty results without a broad API request. The five
known reference IDs, malformed rows, page caps and late rank upgrades
have portable and native MSVC regression coverage. No real authenticated
provider, user media or owner Windows acceptance is implied.

## Native Find Release input transaction (2026-10-28)

The actual Win32/x64 search-button handler stages a candidate query and only publishes its query map, search mode and filter flags immediately before a valid dispatch. Empty input, bare `various`/`various artists`, incomplete structured queries and unsupported alternate-mode searches leave the previous successful query and async request generation unchanged. Copied query URLs update the visible edit only after validation. The runner-only original-foobar HWND regression invokes the actual button handler for rejected inputs and restores protected live-search telemetry; this is synthetic GUI qualification, not authenticated OAuth acceptance. Direct numeric release IDs are canonicalized before the existing release worker starts. All release suggestions remain REVIEW_REQUIRED; no media/tag/CUE/artwork writer is involved.

## Forced release-preview title rollback (2026-10-29)

The original advanced Discogs search cleared a parsed release title to force
`Release::load_preview` to fetch missing details. The saved title was never
restored if that optional fetch failed, was cancelled or returned no title.
The native search path now restores the last valid title on exceptions/abort
and empty successful responses while keeping a valid new provider title.
Five known release IDs exercise positive/negative C++17/MSVC tests and
original Win32/x64 foobar Release-object QA. This is title-level safety,
not full cache transactionality, authenticated provider acceptance or
permission to write user media.

## Collection-folder and multi-page cache transaction (2026-11-07)

The actual `DiscogsInterface::get_collection` now checks for an empty folder
list before reading the first URL. When a folder exists, it stages the complete
release page set and publishes exactly once after per-page and final abort checks.
Malformed later pages and cancellations retain the previous visible cache; an
advertised folder with no release pages is rejected as incomplete rather than
cached as a successful empty result. A valid zero-folder response is an empty
collection. Portable C++17, Windows MSVC x86/x64 and production-path source
contracts cover positive and negative cases. No authenticated Discogs live
provider, music/tag/CUE writes or real foobar GUI acceptance is claimed.

## Per-track duration confidence

The original duration matcher allowed an aggregate difference of five seconds
times the number of selected tracks. A single conflicting edit could therefore
borrow the remaining tolerance of an otherwise matching album. A uniquely
closest unclaimed track now also requires two positive rounded durations and
an absolute difference of at most five seconds. The existing aggregate check,
unique nearest-track check, ambiguity denial and independent track-number and
release-total constraints remain. A present mixed unknown/zero duration is
not positive match evidence; the all-main-duration-absent policy remains
inapplicable and retains the existing explicitly configured alternative
routes. Valid positive combined hidden durations are not discarded. A failed
duration candidate disables automatic approvals, leaving manual review.
The five-second maximum is a conservative matching policy, not proof of
release, edition or mix identity.

Portable tests exercise positive boundaries, zero/negative and overflow
evidence, fractional rounding, and a 59-second mismatch that fits a 12-track
aggregate budget. The original native TagWriter/metadata-hint fixture adds
the same-direction and reversed failures, positive hidden-duration evidence,
and a successful match after rejection. All use synthetic data; the exact
native CI and protected live acceptance remain separate.

## Explicit version discovery sufficiency

A plausible original search result with an unsuffixed title used to suppress
the dedicated optional release-title queries even for an explicitly named
extended mix, remix, radio edit or remaster. Separate review plausibility from
search-stop evidence. When the existing bounded suffix recognizer identifies
a requested version, only a concrete release with the same normalized version
descriptor and plausible artist/title may suppress fallback. A master title
alone cannot supply edition evidence; its actual parsed children may. Keep
original results and their provenance. Unqualified titles retain the existing
heuristic, and unrecognized suffixes are not stripped. Preserve the three-query
ceiling, exact version first, separate UTF-8 fields, provider-error and abort
handling. This does not certify identity or authorize writes: two releases
with identical version text may still represent different editions.
Portable and original native parser/group fixtures exercise bare, conflicting,
matching, stacked and differently punctuated recognized version labels,
master-only results, and concrete child evidence. Protected live search
acceptance remains separate.

## Consistent version syntax and explicit artist credit

The discovery-only suffix recognizer uses one bounded descriptor vocabulary for
parentheses, brackets and spaced ASCII/Unicode dashes. Club, dub, instrumental
and original/extended version labels and named remasters no longer depend on
which of these delimiters the provider chose. Distinct version text remains
incompatible; arbitrary subtitles and bare dash Remix/Remaster remain intact.
The artist-credit check now first compares the complete stripped title, then
checks any explicit prefix. A repeated title such as Song - Song must not
hide a conflicting artist. The original source tags, candidate rows, search
budget and review-only status remain untouched. Portable and original native
regressions exercise recognized and unrecognized labels, conflicting years,
wrong credits, title-only and delimiter-containing titles. Exact CI is separate.

## Literal version words and display-credit boundary

Separate complete release-title comparison from the first raw display-credit
boundary before interpreting version descriptors. A provider title such as
Artist - Song Remix must not lose Song Remix as though it were a named remix
of Artist. Compare the literal title tail with the same version policy as a
standalone title; a plausible tail with conflicting credit or missing requested
version cannot be rescued by a different parse. Complete literal dash titles
remain valid, and uncredited recognized dash suffixes remain review hints.
An ambiguous matching artist prefix with a nonmatching title tail conservatively
continues discovery rather than using the prefix as a release title. Preserve
collaboration primary-credit rules, bounded query budget, original preview and
review-only status. Portable and original native tests cover literal Remix,
Remaster, Remastered titles, stacked explicit labels, three dash styles,
conflicting versions/credits and standalone title forms. No identity or write
authorization is inferred.

## Explicit conflicting track versions

After existing duration, numbering and explicitly assumed order matching, check
the actual mapped local TITLE value(s) against the selected ReleaseTrack title.
Different recognized explicit descriptors of the same normalized substantive
base veto the whole automatic candidate, including reversed duration mapping.
This is only negative evidence: equal, missing, unrelated or unrecognized title
text does not authorize or change a mapping on its own. No new positive matching
route, metadata change, or automatic release identity approval is introduced.
An explicit contradiction takes precedence over the existing assumption option;
manual review remains available. The shared discovery descriptor vocabulary is
bounded and not a comprehensive semantic version ontology; equivalent but
differently worded versions may conservatively require review.
Portable tests cover version/credit syntax and negative-only evidence; the
original TagWriter fixtures exercise numeric, assumption and duration routes,
multiple local TITLE values, reversed mappings, recovery, absent title and exact
version compatibility. They use synthetic metadata hints, restore the original
snapshot, and do not write files. Exact CI and protected live acceptance remain
separate.

## Nested version and credit delimiters

The shared version recognizer resolves the complete terminal bracket group
within the existing 77-byte descriptor budget. A nested remixer disambiguation
such as John (UK) is part of the descriptor, not the end of the base title.
First display-credit and last version dash boundaries now ignore separators
inside balanced brackets; malformed bracket structure is not split. Preserve
unrecognized terminal labels, exact metadata and bounded review-only queries.
Portable and original native tests cover mixed bracket syntax, different nested
remix credits, internal artist dashes, malformed labels and the descriptor
length limit. This also improves the same-base explicit mix veto without adding
any positive matching or write route.

## Existing electronic-music corpus: named Mix and Edit

The existing protected-search reference corpus already includes Jóga (Howie B
Main Mix), Insomnia (Monster Mix), and Eple (Original Edit). Their descriptors
were not uniformly recognized by the shared suffix detector. Extend the
bounded qualified Mix/Edit forms and a narrow vocabulary of common release
versions (radio, album, single, vocal, dub, instrumental and a cappella).
Bare Mix/Edit/Version and arbitrary unrecognized subtitles remain intact;
complete literal titles containing those words retain the display-credit
boundary rule. The 77-byte named-descriptor limit and three-query ceiling
remain unchanged. No semantic equivalence between differently worded labels
is inferred, nor does matching text prove release identity.
Portable and original native search/TagWriter regressions exercise the corpus
labels, conflicting named mixes, literal titles, no-version results, original
number/assumption/duration routes and recovered compatible versions. These are
synthetic metadata/title tests; they are not a new authenticated provider run.

## Existing concrete release identity as negative evidence

Before publishing automatic mapping approvals, inspect DISCOGS_RELEASE_ID on
every mapped file. A present value must be one strict positive numeric ID
matching the selected concrete release (leading zeroes canonicalized). A
different, malformed or multi-valued ID requires manual review of the entire
candidate. Missing fields are neutral; unavailable file metadata cannot
establish this check. Equal IDs are not independent approval evidence and a
master ID cannot substitute for a concrete release ID. No automatic edition
switch or metadata rewrite is performed. Deliberate correction of an old wrong
ID remains possible through the existing manual review route. This conservative
policy also applies to the explicitly assumed order option.
Portable and original native tests cover correct, padded, missing, different,
malformed and multiple IDs, and a conflicting second file in a reversed
unique-duration mapping. They restore synthetic metadata and do not write
physical files. Exact CI and protected live acceptance remain separate.

## Native matching status: final review reason

The existing matching status now distinguishes a final number/edition-counter
check, explicit track version conflict, or existing release-ID check. Reasons
are bounded fixed labels, not file paths, titles, IDs or credentials. The
first failed final guard is displayed; earlier generic matcher failures keep
the existing status and count-mismatch behavior. No decision or write policy
changes. Each matching attempt stages a fresh reason, and manual/successful
status never renders a stale automatic veto label. The actual original-host
number/version/release-ID fixtures check reason assignment and recovery, and
the original status HWND fixture checks the rendered reason plus manual and
success transitions. Portable coverage verifies the fixed caption mapping.
This is a status-text improvement; interactive accessibility and clipping
acceptance on the user's display remain separate.

## Matching context-menu identity information

The original form context menu no longer reads only the first selected file
or assumes an artist exists. A shared bounded read-only summary covers all
selected handles, distinguishing untagged, mixed, invalid/multiple and
unavailable local metadata. Numeric aliases are canonicalized; arbitrary
invalid tag values are not copied into the caption. The selected concrete
release and local summary are displayed separately. Release/master/artist
links require valid positive numeric IDs, artist entries are deduplicated,
and missing credits or invalid menu indices do not dereference stale data.
This does not change write approval or permit automatic edition correction.
Portable summary tests and original native synthetic metadata-hint fixtures
cover the same selection helper, including a conflicting later file.
Interactive popup navigation and screen-layout acceptance remain separate.

### Original native menu object qualification

The matching form keyboard context handler now has a runner-only inspection
boundary before its modal popup/command dispatch. The original host fixture
uses the actual Win32 HMENU to check disabled local information, valid/absent
master and artist commands, empty selection, duplicate/missing artist credits
and the bounded submenu command range on a large synthetic compilation.
Submenu header and child commands have distinct IDs; the first 94 unique valid
artist entries fit before the MusicBrainz command range. The parent owns any
successfully attached submenu, and native handles are released on error.
This fixture does not open a browser, invoke a write command or simulate human
popup interaction. Interactive focus and DPI/visual acceptance remain separate.


## Atomic in-memory object lookup (independent review)

Release, master and artist lookups copy the shared object under the same LRU
lock as lookup. Concurrent reset, eviction or capacity zero is a cache miss,
not an exists/get out_of_range failure. A returned shared snapshot survives
later removal. Comparative global lookups resolve zero-role precedence and MRU
fallback under that same lock; contextual keys remain exact and cannot silently
reuse another artist role. The old contextual master comparative path also now
has an explicit return on every path. The separate release-load serialization
and object-loading behavior are unchanged; this is not per-key single-flight
or synchronization of all mutable metadata fields.

Portable tests exercise the real LRU under a deterministic intervening reset,
snapshot lifetime after eviction, misses, disabled capacity and role selection.
Runner-only original API checks use an isolated DiscogsInterface and 3000 actual
nonloading release/master/artist calls against concurrent reset/resize, with no
HTTP, profile or media writes. Existing native GUI and all package/upgrade gates
still require qualification of the resulting SHA. Protected OAuth remains
separate; source CI alone is not authenticated live acceptance.

## Complete compressed response (independent review)

The original gzip/zlib decoder accepts exactly one complete stream and checks
that inflate consumed every input byte. Trailing bytes and concatenated members
are rejected, including a suffix whose final ISIZE matches the first payload.
Previously both fetchers could accept the first member as the whole response
because decoded-size equality alone does not establish input consumption.
Existing compressed/decoded size caps, CRC checks and caller-side failure gates
remain in force. Multi-member decoding is not implemented; such input fails
closed instead of silently publishing a partial response. A partially resolved
zlib DLL is also a decode failure, not a null function-pointer call.

The portable test compiles the verbatim production function from utils.cpp
against system zlib; it supplies only the dynamic-library bindings, not a
replacement implementation. Twelve shared positive/negative binary cases also
call the actually linked myUncompress in each original Win32/x64 host: valid
exact/oversized output, missing/truncated input, small output, bad CRC/ISIZE or
method, trailing bytes, plausible forged final ISIZE and a second gzip member.
The original-host evidence is a mandatory populated-GUI marker, not a source
assertion. It uses no HTTP, credentials or user files. Authenticated network
acceptance remains a separate protected exact-SHA milestone.
