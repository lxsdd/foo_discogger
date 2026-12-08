# Independent incremental original-code review

## 2026-12-08: formatter persistent values (AGENT PR26)

Review baseline: `f6fcb488d1037089bf026b7025400824368e73c3`, exact push
`47932311966`: all five required jobs and ten SDK hard gates successful, zero
artifacts independently read back. Candidate is the commit containing this
receipt; its immutable SHA and receiving CI are recorded in the PR/task result.
This is an incremental review block, not completion of the whole-product DoD.

### Confirmed HIGH finding: raw buffer ownership

Original `multiformat.h::persistent_store` allocated two arrays for every put.
Replacing an equal key leaked the duplicate key and previous value. Destruction
used scalar delete on arrays, and default copies shared buffer ownership. A
failed second allocation/map insertion also left raw buffers unowned. The actual
original class compiled with ASan reproduces `alloc-dealloc-mismatch (operator
new [] vs operator delete)` before this correction. The negative original test
fails on the pinned baseline, rather than merely inspecting source text.

Use value-owned strings in a map, with transparent case-sensitive lookup.
Replacement and allocation failure use standard container/string RAII; copies
own independent data. Preserve UTF-8 bytes, empty names/values, missing-key error,
and the borrowed const-char get API. A returned pointer must be consumed before
replacement of that key or destruction, as verified for current callers. This
is operation-local formatter state, not a persisted configuration format.

Reviewed original callers: `multiformat.cpp` prompt/pput/pputs/pget branches copy
get results immediately; `tag_writer.cpp` creates track stores before use and a
local prompt store. Hook constructors/setters in `multiformat.h` pass existing
store pointers. `utils.h::cmp_str` confirms byte-wise case-sensitive semantics.
No new writer/thread lifetime, media side effect, config migration or product
limit is introduced. This does not claim a whole-function titleformat runtime
proof: native tests below execute the original store with real SDK strings.

### Predeclared reproducible resource comparison

Exact baseline header fetched independently at the SHA above and byte-compared
with the local baseline. Same test, g++ Debian 14.2.0-19 (14.2.0), C++17,
`-Wall -Wextra -Werror -pedantic -g -O1 -DTRACK_ALLOCATIONS`, Linux x86_64,
ten independent stores, each 1,000 puts of the same 64-byte key/256-byte value.
The instrumentation counts requested live C++ allocation blocks/bytes, excluding
tracking headers, input construction, process RSS and timing. It safely records
the baseline's mismatched-delete attempt; that observation is not a claim that
the original allocator usage is safe. Functional ASan is a separate executable.

| Metric per trial | Original baseline min=max (10 samples) | Candidate min=max (10 samples) |
| --- | ---: | ---: |
| Live blocks after 1,000 puts | 2,001 | 3 |
| Live requested bytes after 1,000 puts | 322,048 | 418 |
| Leaked blocks after destruction | 1,998 | 0 |
| Leaked requested bytes after destruction | 321,678 | 0 |
| Mismatched deletes | 2 | 0 |

`tests/persistent_store_original_test.py` extracts and compiles the original
class, without a substitute map implementation. Eleven functional checks cover
overwrite, distinct case, empty/UTF-8 values, exact missing error, independent
copy/destruction, move and repeated replacement. Allocation mode records ten
trials plus injected failures at five allocation positions for both insertion
and replacement; all 50 checks pass, preserving previous state on failure and
leaving no leaked allocations. Local ASan/UBSan functional checks pass with
LeakSanitizer disabled only for that invocation because this executor disallows
LSan under ptrace. Published CI keeps its default sanitizer invocation. These
portable fixtures use minimal SDK-boundary strings/exceptions; they are not SDK
or host acceptance by themselves.

The native MSVC x86/x64 unit jobs run both original-class modes. The existing
ephemeral original-host GUI gate additionally executes eleven checks using
actual `persistent_store` and actual SDK strings, with the required marker
`PERSISTENT_STORE=PASS checks=11 writes=1000`. Existing gates are preserved.
At source submission, receiving Windows/host qualification is PENDING until
the exact candidate run is independently read back. No skipped gate is PASS.

Latency/CPU/native heap before-after measurement: **NOT_MEASURED**. Missing a
paired native baseline benchmark with identical toolchain, architecture and
representative formatter workload. No host speedup/p50/p95 is inferred from the
portable allocation counts.

### Review coverage reused, current and remaining

Reuse prior exact-qualified HTTP/gzip/stream and OAuth lifetime evidence in
`HTTP-STREAM-BOUNDS.md` and `OAUTH-STATE-LIFETIME.md`; cache ownership in
`RELEASE-TREE-CACHE-LIFETIME.md`; artwork destination/partial recovery boundaries
in `ARTWORK-DESTINATION-IDENTITY.md` and the existing recovery fixtures. Their
regressions remain enabled; this is not a fresh whole-module attestation.

Independently reviewed latest CHAT formatter/edit/readback original diffs at
`7b279c65da7ab6582200af54c15c3588397a0c2f`, parent
`3b6c49d422acdc4d474e66005e8df208bfb7fe90`, common ancestor
`2b375f85161e57244ae667acbc505bc421dd52a2`. Exact donor push `47939598442`
passes five jobs, all ten SDK gates including predecessor upgrade, artifacts=0.
This block prioritizes the independent memory defect; donor changes are NOT
imported, and donor CI is not evidence for the receiver. Preserve the existing
PR26 request-lease/copy-failure repairs and own workflow route. Remaining donor
reception must retain its source SHA and requalify the new receiver SHA.

Current original review also followed row formatter callers and selected
multiformat process_field/function paths. Next: reproduce bounded field-name
handling (empty/nested brackets and short prefixes) before changing it; finish
the unreviewed process_function/string_encoded_array paths, then tag writer
preview/commit lifetime, persistence/update and provider/cache/pagination flows.
Native version-child eviction/replacement remains separate unfinished work.
Continue UI cancellation/accessibility and native presentation review with real
positive/negative cases; do not convert source assertions into host proof.

Third-party SDK implementation rewrite, protected OAuth/owner acceptance and
distribution are excluded from this source block. No CUE development, Studio
integration, user data, protected execution, binary provision or foreign writes.
Protected handoff remains the separately reviewed `2aa2d52495bbe09176778944cd955994b24b3404`
milestone/PR62; this candidate does not silently replace that pin. Whole-product
review and COMMUNITY-MOD READY are not claimed.

## 2026-12-08: qualified formatter/edit/readback reception (AGENT PR26)

The preceding receiver `d495f9edb2db418953caf0d720b092d138a98123` is now
independently terminal-qualified by exact push `47952754488`: portable-core
`147094849829`, baseline `147094850197`, x64 units `147094850174`, x86 units
`147094850251`, SDK `147095468414` all SUCCESS. All ten actual SDK hard steps
SUCCESS, including package and real predecessor upgrades; zero artifacts.
SDK logs independently contain the persistent-store eleven-check proof for
both Win32 and x64. Optional authorized-discogs-live was skipped separately.

Receive immutable CHAT donor `7b279c65da7ab6582200af54c15c3588397a0c2f`,
parent `3b6c49d422acdc4d474e66005e8df208bfb7fe90`, exact push `47939598442`.
Independently verify all five required jobs and ten SDK hard steps SUCCESS,
artifacts=0. Jobs: baseline `147049286702`, portable `147049287102`, x64
`147049287234`, x86 `147049287353`, SDK `147049965310`. Actual shared Git
ancestor remains `2b375f85161e57244ae667acbc505bc421dd52a2`. This explicitly
supersedes the preceding block's deferral of this donor; it does not replace
the protected OAuth milestone or turn donor CI into receiver evidence.

### Independently reviewed original paths and contracts

- `find_release_tree.cpp/h::run_hook_columns` and its init/filter/update/expand
  callers: shared mutable hook and uninitialized borrowed file-info pointer
  removed. Per synchronous call, retain exact artist/master/release objects,
  use owned empty file_info_impl, validate packed coordinates and strict IDs.
  Complete private staged children must match the canonical live master; reject
  foreign, incomplete, null and malformed rows before running titleformat.
  The live parent's fields and staged child's fields remain deliberately distinct.
- `tasks.cpp/h` master start/run/success/abort/error, dialog forwarding and both
  active native edit controls: capture HWND/epoch/text before modeless work.
  Edited/A-B-A/replaced/unavailable controls deny autofill independently of data
  acceptance. Tree completion rechecks parent selection and current edit before
  writing; scoped publication suppresses synchronous selection autofill and
  resets on exceptions. Registry/request/copy-failure cleanup remains intact.
- `scripts/mapping_upgrade_picker.py::enter_path/write`, strict read/identity
  fences and churn regressions: wait only for initial observational readback
  on the same unique native target within five seconds. No read while unusable,
  no input replay, no changed owner/foreground/field/button identity acceptance.
  Post-entry and confirmation checks stay strict. An attempted entry is terminal
  for replay purposes even after failure. This fixes the already demonstrated
  initial-readiness upgrade failure; it is not a general retry mechanism.
- Reconcile actual native QA, PowerShell host reader, portable/MSVC wiring,
  supplemental source contracts and original callback/formatter fixtures. Keep
  the independently qualified persistent-store fix and every existing hard gate.

Five receiving file conflicts were resolved explicitly: workflow, MSVC test
runner, host GUI gate, native QA evidence and source contracts. Union both test
sets and native evidence requirements; use distinct MSVC formatter exit 107.
Keep the original PR26 workflow trigger header unchanged; do not import PR27's
additional push route. Preserve own cache/request receipts and production
multiformat.h. No PR merge, reset, force or donor ref update. Eighteen donor
source/test/document paths received; this incremental review receipt is the
nineteenth receiving path. Exact resulting SHA/parent/files/CI in task result.

### Actual tests and boundaries

Original formatter fixture has 35 checks: exact row contexts, staged/live field
separation, invalid/foreign/incomplete/overflow/null inputs, object retention
during replacement and formatter exceptions. Add three independent receiver
checks for a nested inner child-format call preserving the outer master context
and executing exactly two calls. Actual callback fixture retains all three
AGENT copy-failure cases plus four donor edit-ownership cases: 32 checks. Native
original staged publication verifies denied autofill preserves the sentinel
while data publishes; actual EN_CHANGE A-B-A changes the edit epoch. Both GUI
gates additionally require TREE_FORMATTER_IDENTITY=PASS alongside the existing
PERSISTENT_STORE proof. These receiving native tests require the new exact SHA.

Initial local `python3 tests/tree_formatter_original_test.py` execution failed
with `LeakSanitizer does not work under ptrace`; the same corrected fixture
passes ASan/UBSan with invoking-process-only ASAN_OPTIONS=detect_leaks=0. Local
callback/store fixtures have the same documented restriction. Published CI
commands and default sanitizers remain unchanged. No local SDK/native PASS is
inferred from synthetic SDK/window boundaries. Receiving full CI is PENDING
at source submission; native, package and both predecessor upgrades cannot be
claimed until actual terminal step readback.

All 60 current portable workflow commands were executed locally and passed.
The picker suite ran 73 tests (including 49 churn tests); the separate package
upgrade selftest ran 161 tests. Registry 1024, callback 32, formatter 35 and
persistent-store 11/50 assertion receipts were observed. Workflow trigger header
is byte-identical to the receiving parent; own persistent-store source/tests
are unchanged. LeakSanitizer exclusions above are local only.

Performance/latency/RSS before-after for formatter/edit/readback: NOT_MEASURED;
no paired representative native workload on identical baseline/candidate host
and compiler yet. The safe context ownership and bounded readback are correctness
changes, not a measured UI speedup. Preserve the previous immutable allocation
comparison rather than silently treating this new HEAD as that measurement.

Next after terminal receiver CI: reproduce field-name/parameter boundary
hypotheses, finish original process_function/string_encoded_array review, and
continue native version-child eviction/replacement only as a coherent later
qualified block. Whole-product DoD, protected OAuth and owner acceptance remain
open; no new license investigation, distribution or real-media writes.

## 2026-12-08: manual AGENT-route bounded titleformat field/argument review (R15)

Manual full-scope Controller e65dae856e72e216a32392ff6b5e523a2f2ad946; PR26 parent a525f35000e00f181abfd1aa5c6ea577888ad618 exact push 47968567968 independently terminal SUCCESS five jobs, ten SDK gates, zero artifacts. Both PR/refs and registry/route checked; direct scheduler peek confirmed task paused, disabled, terminal no_update and no in-progress invocation. CHAT PR27 remains R14 54cb5771e5ab1743c73542a577327d14ea87c399; exact run 48036769304 pending final predecessor upgrade when this block started. Independent actual original-code review now performed manually; independent second reviewer OPEN.

Confirmed defects in multiformat.cpp original blob 31d8e43ea2d1dfca2b2fe1e0199395d55e7dc733: process_field dereferences zero-length and strips paired brackets without length checks, compares prefixes without honoring the buffer span, and calls substr(p_name, ...) whose actual utils.h/cpp signature accepts const pfc::string8&. Implicit C-string conversion reads beyond non-NUL-terminated SDK input. Original full method (2805 characters/FNV1a 6a76e300) compiled with accurate synthetic SDK string boundary: GCC ASan heap-buffer-overflow in strlen on ten-byte RELEASE_ID without terminator. Candidate (3203/FNV1a 1233ad14) rejects invalid/null/empty names, embedded NUL, malformed brackets, empty/truncated prefixes, null object slots; uses bounded temp for suffix, preserves valid custom and nested field dispatch and missing data semantics. 96/96 checks GCC and Clang ASan/UBSan.

Function admission: actual common entry/error and six selected branches join/joinnames/split/first/last/element (3139 characters/FNV1a 316e80f8) reproduced zero-argument array access with checked synthetic SDK array (out_of_range before intended error). Guard result pointer on wrong arity, null/invalid input names and argument buffers; first/last empty arrays return empty; preserve normal supported functions and invalid-number diagnostic. Candidate selected branches (4147/FNV1a 7eea0e58) 35/35 GCC and Clang ASan/UBSan. Synthetic array methods are boundary stubs, not all string_encoded_array semantics. Native QA uses actual SDK field/output/argument interfaces and real release ID without network, requires 21 checks in both originalhost GUI gates. All original existing gates and branch admission preserved. Receiving exact-SHA CI pending. No timing/RSS comparison: NOT_MEASURED.

Further open: review remaining actual process_function branches and string_encoded_array algorithms including arithmetic, joins, nested encodings, ownership; independent second reviewer, R14 native eviction/graph transaction and partial-preview upgrade remain separate; no full DoD, protected OAuth, release, real media writes or branch merge.

## 2026-12-08: manual AGENT-route numeric formatter review (R17)

Controller e65dae856e72e216a32392ff6b5e523a2f2ad946 temporary manual full scope; PR26 parent 33a82362fc0669909912c69be3961059fe3a6b9a. PR27 R16 8ef440dcf2c07c68007bf50e71f14fdc8da0a6df remains unchanged. Both exact branches and registry/routes checked, scheduler direct read disabled/paused with terminal last run, no active task. R16 portable and MSVC jobs passed; native still running during preparation. Parent R15 final native upgrade pending during preparation; publication requires exact full parent pass and no red technical block on either branch.

Actual string_encoded_array.cpp original blob 5de67e1ee1e3febab5ccfd1cc273901e6fcedfbe, header 4c2ba95d81b83a70269497b75e9cd2e310240f73. Original printer FNV1a 79c34d95, contiguous ten arithmetic methods 5ca8871b, number parsers 1280152d. Byte-matched local source excerpts: UBSan reproduced division by zero for 7/0, float-cast-overflow reproduced 1e20 -> unsigned long long in rounding precision 20, negative -1.2 rounds to -2 instead of -1. Modulo by zero and nonfinite floating arithmetic could emit nonnumeric metadata. Candidate fingerprints ff20e1a2 / 3c0fa7fc / 0ab0eaa6. 55/55 checks each GCC and Clang ASan/UBSan/float-cast-overflow, 110 successful local checks. The exact test fixture uses actual scalar methods and sum/parser bodies with synthetic pfc container/string boundaries; integer predicate matches pinned SDK ASCII digit semantics. Native integration exercises actual titleformat dispatch with real array encoding, positive/negative, and retained scalar/sum values on error; 21 new checks required in both GUI gates. No assertion of full recursive rollback: a failing vector operation may already have changed a local intermediate item but the function emits no result. Public full-array atomicity and nested parser limits remain open.

Keep historical double-division zero fallback (numerator preserved, zero numerator emits zero), ASCII nonnegative integer parsing, floating numeric prefix parsing, and default stream precision. Negative rounding corrected with std::round; finite precision cap at max_exponent10, reject nonfinite scaled or final results before assignment; do not claim decimal-exact arbitrary precision. Reject range exceptions consistently, no nan/inf emitted, failed scalar and sum operations retain original value. Measurement of runtime/RSS NOT_MEASURED. Independent second review OPEN; protected OAuth, actual media writes, releases and branch merge excluded.

## 2026-12-08: manual AGENT-route encoded array decode and state replacement (R19)

Parent 4e97adba06ac9b88ec2e84778b43f8420a08c98f R17 exact push 48046288614 terminal success 5 mandatory jobs / 10 SDK hard gates / zero artifacts. PR27 R18 fccde52fb5bdaa53886c8f6a8d88b2adb3de25e3 push 48050532661 four non-SDK jobs passed, native SDK pending during preparation. Manual full-scope controller e65dae856e72e216a32392ff6b5e523a2f2ad946; both routes and direct paused/terminal scheduler admission checked.

Original string_encoded_array.cpp blob 47c8e7f477734857f75c059c412216fc0baf34bc, setters span 1818 chars/FNV1a e365f684, encoder 404/e08598f7. Reproduced old array-to-character stale child state in actual method fixture. The original C-string setter mutates value and resets children before validating, and source may alias the old value or a child. Candidate 2985/6c45d893 and 500/26e56d7f: copy input before mutation; private decode/validate before commit, explicit null denial, premature end/unclosed list handling, depth bound 64 for decoding and vector setter, exact historical empty encoding behavior; scalar assignment clears children/dirty; encoder stages output before assignment. Preserve existing scalar constructor semantics and valid mixed-depth/empty encodings. No claim of full allocation-failure transaction or universal depth cap for arrays built through other public mutation methods. Other recursive operations/append/branch atomicity remain open.

Original setter/encoder extraction with synthetic SDK boundaries: 34/34 GCC and 34/34 Clang ASan/UBSan, old stale-child regression fails. Exact fixture blob matched locally tested source. Add 15 actual SDK native encoded-array checks to both original GUI gates, including nested data, scalar cleanup, malformed denial with old value retained, aliasing, 64/65 boundary, vector setter and empty representation. Native receiving CI pending. No timing/RSS comparison (NOT_MEASURED). Independent second review OPEN; no protected OAuth, media writes, releases or branch merge.

## 2026-12-08: manual AGENT-route delimiter correctness (R20)

Parent 07ff7396860130fb4cb958a096cb39a7558a54b5 R19 exact push 48051630485 and CHAT R18 fccde52fb5bdaa53886c8f6a8d88b2adb3de25e3 push 48050532661 independently verified terminal SUCCESS, each five mandatory jobs, ten SDK HARD GATE steps, zero artifacts, optional protected live skipped. Controller e65dae856e72e216a32392ff6b5e523a2f2ad946 manual scope, exact PR/ref identities, matching exclusive assignments/route, direct scheduler paused/terminal confirmed.

Original string_encoded_array.cpp blob 3e430fb60bd9371ecf275024119d0e3328950960, join span 1638 bytes FNV1a db92a7d7. Original incorrect reversed modulo, single subtraction on short artist delimiter lists, empty array bounds, and destructive prepublication reset reproduced with original methods and synthetic SDK boundaries. Candidate span 2009 bytes FNV1a c412522c. Use cyclic positional (i - 1) % width, preserve original item position and skip blank strings/their separator, reject empty delimiter array only if needed, stage scalar output, preserve scalar/punctuation/UTF-8 semantics. Repeating short delimiter arrays is the explicit compatibility decision; no whole-recursive-operation rollback or real allocator-failure attestation.

Prepared local fixture passed 29 checks each GCC and Clang ASan/UBSan, four baseline failures. Rerun 29/29 each on prepared snippets before publication. Local LSan disabled only for local invocation; hosted sanitizer command unchanged. Add exact original-method fixture and 15 native SDK assertions with additive host evidence and existing portable/MSVC wiring. Receiving native CI pending, no speed/RSS claim (NOT_MEASURED). Independent second review OPEN. Further original _extend/branch_execute depth and dirty-state fixes remain separate. No protected OAuth/companion repin/merge/release/real media writes.

## 2026-12-08: manual AGENT-route recursive encoded state (R21 candidate)

Parent R20 ca7dff355fa276199e0cf8d6da4fdd468471e45d, exact push 48067512961. The full receiving parent CI must finish successfully before moving PR26 to this candidate: automatic same-branch push concurrency cancels its predecessor. Prepared commit object only, no ref change at preparation. CHAT independently proceeds with R22 fb8e664fb77e10fed9a0f8c6e3f7373601031fc3. Manual full-scope controller e65dae856e72e216a32392ff6b5e523a2f2ad946, both exact routes and direct paused/terminal task checked. Recheck all admission on publication.

Original string_encoded_array.cpp 2b14748539360ae326a21c632f0f479e0ae353a6 three branch_execute overloads span 4130/FNV1a 48d91602; extend/append span 557/cdff0f5a. Candidate spans 4108/b832fca6 and 582/512d5629. Preserve existing dirty state through a no-op and propagate earlier successful child changes immediately, without conflating them with the current returned change flag. Return false for empty extension source and true for insertion into empty destination. Original seven negative probes reproduced, candidate 35/35 GCC plus 35/35 Clang ASan/UBSan, repeated with repository-source extraction fixture. Local LSan only disabled for local invocation. Fixture uses actual original method bodies and synthetic SDK boundaries. Add 12 actual native SDK cases to existing host GUI evidence; native result pending. No claim of recursive transaction/rollback, coherent mixed-depth graph, arbitrary alias safety or rollback on mutation itself throwing before return. Independent second review OPEN, speed/RSS NOT_MEASURED. No protected companion, owner data, media writes or releases.

### R21 prepublication fixture correction

The detached first candidate 9928ccf3625b0654a0c8c01148d5bf00bed802ea was reviewed again against the actual public filter wrapper (string_encoded_array.h: filter calls branch_execute(...,1,1)). For nested depth two, a scalar other argument has depth zero and correctly throws before recursion; the original R21 native fixture incorrectly expected a no-op. Use a valid one-dimensional absent-value filter, retaining the native 12-check count. Add three portable original-body regression assertions for shallow-argument rejection, preserved pending child dirty state, and valid no-op with other_depth=1. The updated extraction fixture ran 38/38 with GCC 14.2 and 38/38 with Clang 17 ASan/UBSan, local LSan disabled only for local invocation. This supersedes the earlier 35/35 count. Production method blobs unchanged from the detached first candidate. The original host QA remains pending; no claim of native execution. Commit is built directly on R20 (not on the unpublished candidate) and must not move the active PR26 ref until exact R20 terminal full success is independently verified.

## R26 — SHA-pinned receiving integration of authoritative edition membership

Parent R21b cc7c3e5897637b8cd5fa8ddc7191d595c635b0f0, exact push 48073331386 terminal SUCCESS: all five mandatory jobs, ten SDK HARD GATE steps, zero artifacts; optional authorized live skipped. Native R21b branch-state regressions qualified on actual Win32/x64. Donor R23 e00b352c883e1ab9a16fcc0500e39bf0d1454c44, exact push 48070668580 independently terminal SUCCESS 5/10/0; prior donor parent R18 fccde52fb5bdaa53886c8f6a8d88b2adb3de25e3. Receiver original production and fixture blobs discogs.cpp 4316b6dc058ee2a6762b05e91bd1049f96077ba3, discogger_master_versions.h ea327bc13ddf40c9bbb08cea64cb6c7db1b17352, find_release_dialog.cpp 1cf2215ddba310bbdf9ec581fc1426c31aae20f8 are identical to the exact donor parent. Re-read original parser/staging and native transaction QA; import the three exact qualified donor blobs plus exact master_full_versions_test.cpp 6cdab61ff256079178c550c82834a70e937241db. No independent reimplementation, no merge. Retain all AGENT formatter/field/array/join regressions and branch-specific triggers; add the scoped canonical-ID contracts, same portable test, MSVC test registration and required native marker. R23 donor evidence is not receiving-SHA qualification. This block does not yet include R24 expansion or R25 scope, which remain separate on PR27. The existing original-version parser membership, ordering, empty full result, duplicate/malformed and cancellation tests apply without any changed input contract; no new API calls. Performance NOT_MEASURED. Independent second review OPEN; this is a source cross-check and receiving integration, not a second reviewer. Manual controller e65dae856e72e216a32392ff6b5e523a2f2ad946, paused terminal task, both routes preserved. No protected operations, release, merge, or media writes.

## R27 — receive qualified native edition insertion, replacement and expansion

Receiver parent 7a5575126faedeb5baed34ae5a15b56b16ed883e, exact push 48079868777 terminal SUCCESS 5/10/0. Donor R24 c6b4c7a8b8295fb372e90bf255e51d92a8dafb4a, exact push 48075214263 terminal SUCCESS 5/10/0, both original hosts. Original receiving tree implementation and cache snapshot blobs match donor base 7b279c65da7ab6582200af54c15c3588397a0c2f; exact unchanged dependency blobs checked (parser, dialog, tasks, packed coordinates, formatter header and original formatter/persistent tests, predecessor inputs). Transfer 16 exact donor files, including native tree/cache production, original test helpers, SDK pin verifier and provenance. Integrate additive portable/MSVC/native evidence and scoped source contracts into receiver's own workflow; preserve every existing formatter, arithmetic, encoded array, join and branch-state check and the R26 membership marker. No branch merge. Native graph/cache replacement and request retry semantics match donor. Nonempty AT preview intentionally remains partial; R25b not yet received. Exact receiver CI pending; independent second review OPEN; performance NOT_MEASURED. No protected operations or binary artifacts.


## R28 — receive qualified frozen master-version request scope

Receiver parent c4a95ff9bad26db04c82f58a08dad0b759eb73f0 (push 48087264732); donor 14f61e2611964f9cd0abd2daea4dccb72bb1201d (push 48085061723, independently verified terminal SUCCESS, five mandatory jobs, ten native hard gates, zero artifacts, optional protected live skipped). Donor baseline c6b4c7a8b8295fb372e90bf255e51d92a8dafb4a. Receiver original parser and dialog blobs match donor baseline exactly; transfer four immutable blobs including original test and provenance. Five receiving integration files use unique exact anchors; preserve every existing formatter, array, branch-state and native GUI marker; MSVC exit 116 avoids existing 110–115. Parent qualification must be terminal before ref publication; receiving exact CI remains NOT_RUN until actual run. No new algorithm, no additional API calls; independent second review OPEN; performance NOT_MEASURED. Manual full-scope controller e65dae856e72e216a32392ff6b5e523a2f2ad946; no merge, protected operation or release.


## R37 — receive fully qualified native tree text, independent expansions and initial tracker coordinates

Receiver parent R34 8c8c78139df5c775e5e720fceee00e1863d0cc32 / push 48101107851 terminal SUCCESS, five mandatory jobs, ten SDK hard gates, zero artifacts, protected live skipped. Donor R32 d78a922ef1bfa088264a7688c561e4af37d8c112 / push 48098186062 terminal SUCCESS, same five/ten/zero and actual predecessor database upgrade. Donor baseline R29 dd782a3e06e547fb68cf70f3a946f5f35c4260ca; receiver original dialog/tree/header blobs byte-identical to donor baseline, eight newly added paths absent. Transfer eleven exact donor blobs, including original native tests and docs. Five receiver integration files additive only; preserve R34 artwork identity and stale removal tests, all formatter and membership markers, unique MSVC exit 117 (receiver uses 116 for master scope, 118 for artwork). Exact receiving CI pending. No new algorithm or performance claim; independent second review OPEN, NOT_MEASURED. Controller e526fecca922e6509771c2211525be0fbcb1857a, manual full scope unchanged; no merge/release/protected operation.
