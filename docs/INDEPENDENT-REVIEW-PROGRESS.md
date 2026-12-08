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
