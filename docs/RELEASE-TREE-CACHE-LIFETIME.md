# Native release-tree cache lifetime

The visible tree vector stores iterators into the row cache. Previously this cache was an unordered_map reserved for the number of root search rows only; adding child versions could rehash it, invalidating every retained iterator. Use a node-based std::map, whose insertions preserve existing iterators. Clear visible rows before clearing the cache. This is a correctness choice, not a measured speed improvement; lookup becomes logarithmic and should be benchmarked later.

Missing cache entries and incomplete parent display rows now fail closed before flag accesses. Delayed expansion notifications must still resolve to the actual live HWND row and cached parent. Pending expansion handles are reset before destructive rebuilds. When an asynchronous completion attempts to expand a pending handle, it must match the requested master coordinate and the current visible row handle; a different still-pending master is not consumed. Preserve the accepted handle during synchronous Wine display notifications. This is not a full generation-ticket redesign or a complete reentrant GUI audit.

The existing native preview/filter QA additionally exercises a retained iterator across 2048 insertions, missing and present flag operations. Original host and existing staged expansion tests remain required. No test execution or native result is claimed at preparation time.

## Independent AGENT reception

Reviewed source donor `0b473feb051f9c9772f207c95c88c9cfffec9f6c` (parent `cd7a6ecdf651ca9e4b116971641dd1d7632d3e1d`) has independently checked push run `47827223919`: all five required jobs and ten SDK hard gates passed, zero artifacts. Receiver retains its existing `4b18371ced4b06b21352bbe22d77e9d6d13b8aa6` work and branch-specific CI trigger. Receiver CI is separately required; donor results are not receiver results.

`tests/release_cache_original_test.py` extracts the actual cache aliases, iterator flag methods and `bulk_Clear` body. Synthetic display values and handles isolate these bodies from the SDK; this is not GUI emulation. GCC checked STL iterators and MSVC debug CRT/checked iterators make invalidated iterators observable even when release-mode memory happens to remain readable. The 23 checks cover retained rows after 2048 insertions, visible-row destruction before cache values, repeated clear, missing/end/negative-key/null flag operations, version mismatch and toggle/reset behavior. A stale version intentionally returns false while exposing the existing raw bit through the optional output; the test preserves this contract.

Local GCC execution passes all 23 checks. Substituting the receiver's pre-import original sources reproduces three independent failures: rehash-invalidated iterator abort, nonempty visible rows during cache destruction, and end-iterator flag dereference abort. Exact receiver Win32/x64 execution remains a CI gate. These checks do not prove whole-dialog reentrancy, async notification ordering, performance, or physical-media rollback.

## CHAT reception of independent regression

Exact qualified AGENT donor cf53135c47237893991fc45af00fcfac6a000df2, push 47839562091: all five mandatory jobs, ten SDK gates passed, zero artifacts. Original tree/header/cache utility blobs match this CHAT parent for the imported cache test scope; import only its original-body checked-iterator test and required wiring, retaining CHAT's own workflow branch filter. Receiving CI is separately required.
