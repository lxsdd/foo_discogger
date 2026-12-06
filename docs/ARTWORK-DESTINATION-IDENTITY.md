# Prospective artwork destination evidence

The artwork workers resolve each sidecar destination before dispatch. Existing
files retain their volume/file identity check. A missing target additionally
binds to the nearest existing directory's native identity and its remaining
UTF-16 path components. The same provider assigns one operation-local token to
ordinal case-insensitive aliases of that remaining name. Tokens are ephemeral,
not saved paths or durable authorization.

This detects missing targets reached through junction aliases, including absent
intermediate directories. Distinct lexical paths sharing a prospective target
are rejected, even for the same source; only the existing exact lexical-path
deduplication rule remains. Missing media never become eligible physical targets.
An unresolved existing entry (including a dangling junction) or a non-directory
parent is refused rather than guessed. The complete file and destination
snapshots are revalidated before the first writer. Parent creation, replacement
or a junction retarget invalidates the plan. Both metadata providers are released
only after validation and before SDK replacement.

The name comparison uses Windows `CompareStringOrdinal(..., TRUE)`, independent
of the user's linguistic locale. See the [Microsoft API contract](https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-comparestringordinal).
Case aliases are conservatively rejected even in case-sensitive directories.
This policy does not normalize Unicode sequences into supposedly equal files.

`tests/artwork_noop_test.cpp` exercises destination-callback admission,
revalidation, lookup failures, exact-path deduplication, separate targets,
embedded-slot separation and provider lifetime. The shared
`tests/native-artwork-identity-fixture.h` runs real Windows file/junction evidence
in C++17/C++20 unit tests and again in Win32/x64 original foobar hosts, whose
positive paths use the actual Discogger SDK artwork writer.

These are pre-dispatch guards, not an exclusive writer lock or a filesystem
transaction. A junction or content change after the final check remains a race;
this work does not promise atomic tags-plus-artwork, rollback, automatic retry or
safe resumption after an uncertain partial write. No productive media are used
for qualification. Native CI result and source SHA must be recorded separately
in the task result; this document is not a PASS certificate.

## Existing-file state is separate from identity

A third native provider captures the file ID, length, LastWriteTime, ChangeTime
and attributes for every protected media file and staged destination. Repeated
capture during planning must agree; the whole state set is queried again before
any action is dispatched. A missing physical file or failed state query refuses
the plan. The absent sidecar state remains valid until a file appears. All three
providers release their metadata handles before SDK mutation.

This deliberately does not fold mutable state into the alias key: changing bytes
must not turn a hard link into an apparently unrelated file. LastAccessTime is
excluded so ordinary read-only access does not invalidate a request. The
[Windows FILE_BASIC_INFO contract](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-file_basic_info)
distinguishes stream-write time from metadata-change time. Restoring only the
stream-write timestamp therefore does not remove other observed state evidence.
The shared native tests explicitly verify the same file ID/length and restored
LastWriteTime before requiring the plan to refuse the operation.

This is metadata evidence, not a byte hash, durable file version or exclusive
lock. A change that preserves all observed fields, a still-open writer whose
metadata update has not become visible, and changes after validation remain
outside this guard. No full race, rollback or partial-resumption guarantee is
added. Native positive SDK writes, reads, exact-path deduplication and new targets
continue through the same shared original-host fixture.

## Prepare payloads before final validation

The complete admitted batch now prepares every selected image before the final
native identity, prospective-parent and file-state checks. A late download,
empty payload, icon conversion failure or preparation cancellation therefore
starts no artwork writer. Changes made to selected files during preparation are
still checked before the first dispatch. Rejected plans never prepare; an exact
duplicate prepares only once. Failed plans cannot replay preparations or writers.

The original sidecar/embedded staging helpers use this same phase. Raw URL data
stay in one operation-local map; preparations borrow stable cache references and
the SDK writer interfaces take const buffers. Only a small converted 32x32 icon
is owned per icon operation. Existing protected sidecars require no download,
and the no-overwrite check remains at dispatch. Icon conversion rejects empty,
invalid or nonpositive-dimension images and failed drawing/encoding; scoped COM
owners keep streams alive until dependent GDI+ objects have been destroyed.
The converter owns its GDI+ runtime scope, independently of any preview dialog.
Terminal rejected/failed plans release all native identity-provider reservations
immediately, while retaining their failure phase and receipts. Keeping a failed
plan alive must not leave a delete-pending file reserved against a later writer.

Portable tests cover complete-before-write ordering, late preparation failure,
cancellation, post-preparation state/identity/parent checks, deduplication, no-op
and terminal execution. Real Windows fixtures mutate files during preparation.
Original-host tests call the actual staging helpers with synthetic cache entries
and the real SDK writers: late sidecar and mixed embedded failures cause zero
writes, valid/duplicate writes and byte/timestamp no-ops work, protected sidecars
skip payload loading, and valid/invalid icon preparation preserves physical tags.
These source tests make no authenticated network request.

This reduces preparation-related partial failures and the network/conversion gap
between validation and writes. It does not roll back actual writer failures,
make a batch atomic or authorize automatic retry/resumption. Directory creation
and races after final validation remain outside the transaction guarantee.


## Review after host restart

A profile-local, empty `configuration/foo_discogger.artwork-incomplete-v1.pending`
marker supplements the in-memory operation/receipt ledger. It is reserved with
exclusive CREATE_NEW after preparation and final identity checks, and flushed
before the first dispatch. An empty plan creates no marker. No destination
paths, image bytes, release identifiers, URLs or credentials are persisted.
A failed reservation or flush authorizes zero writers. Cancellation, writer
failure and refresh failure retain the marker; only complete dispatch (including
readback and refresh bookkeeping) retires it. An interruption after marker
creation but before mutation may conservatively require review.

Every new direct or chained artwork request checks for the marker before its
physical work. An existing empty marker requires explicit review with default
No, even when the previous session ledger is gone. Retire only the exclusively
opened file, on affirmative review. Unknown, inaccessible, nonempty, reparse,
hard-linked or directory objects are not cleared; no write is authorized.
Artwork path-only previews remain read-only and do not inspect or create the
marker. Tag-only work and the earlier tag portion of a combined request do not
become a durable artwork transaction.

Native synthetic tests cover exclusive reservation, successful retirement,
partial original writer dispatch and fresh-request review, invalid objects,
missing parent and a separate process exiting without C++ destructors.
Portable plan tests exercise reservation/flush failure, preparation/stale
state, cancellation, writer/refresh/retirement failure, empty and successful
plans. These are conservative interruption detection, not a persisted list of
affected media, crash-proof filesystem transaction, power-loss guarantee,
automatic retry, rollback or protection against unrelated external writers.

### Reentrant review is a current decision

Confirmation runs on the UI thread and can pump callbacks. A nested review is
refused. The displayed evidence is an owned snapshot, so a newer failure cannot
invalidate its string storage. A newly dispatched failure received during
confirmation invalidates that decision and retains the latest pending evidence.
Only a current affirmative decision may retire the persistent marker; retirement
failure keeps review pending. A rejected or preparation-only plan does not
invalidate an otherwise current review. This is serialized UI reentrancy
protection, not a general concurrent-thread synchronization mechanism.

The original review class is exercised by twelve shared portable/native cases.
Both original hosts additionally keep a real marker while an actual planner and
original writer produce a newer failure during review, require the older Yes to
leave that marker and all partial files unchanged, and require a fresh decision
before a separately constructed new plan. No old plan is replayed or rolled back.

## Read-only observation after a failed writer

For an actual non-noop write with an operation journal, keep an optional
operation-local sample of at most 16 MiB of the preceding image (or observed
absence). Sidecar sampling uses bounded reads from a separate SDK reader;
embedded sampling copies the queried slot while holding the existing SDK
write lock. Unavailable samples are not write authorization. A cancellation
before mutation is propagated, not converted into permission to write.

If a mutation-attempted or commit-returned writer fails other than by explicit
cancellation, make at most one independent diagnostic read, with cancellation
checks. Distinguish requested image bytes, sampled prior image bytes, reported
absence, other bytes and unavailable evidence. The original error and commit
receipt remain unchanged; even exact requested bytes cannot turn a failed SDK
call into success. No retry, restoration, deletion, or additional write is
performed by this read. No sample bytes are persisted or reported. The profile
interruption marker and fresh-request review remain unchanged. This is image
slot observation, not whole-file verification, proof of rollback, or protection
against concurrent external mutation. Large, short, or failed reads remain
unavailable rather than unbounded memory or false equality.

Synthetic original-host tests inject exceptions immediately before the SDK
mutation and immediately after successful SDK commit for both sidecar and
embedded writers. The tests require the original failure, appropriate read-only
observation, independently checked image state, unchanged precommit bytes/time
and preserved physical FLAC metadata. These deterministic fault boundaries are
not simulated physical storage failures and are compiled only in runner QA.

## Case-preserving target spelling

The conservative ASCII-folded path key is a collision key, not proof of path
identity. The plan also binds each key to its case-preserving spelling, with
only the supported file URI wrapper and slash direction normalized. A different
spelling under the same folded key rejects the complete batch, even when both
entries use the same source, slot and overwrite policy. This also applies when
an embedded destination differs from the protected media spelling. Otherwise,
a case-sensitive directory could contain two distinct names that the planner
silently collapses, or an absent case variant could be lost. Exact spelling
and compatible native evidence continue to deduplicate. Distinct Unicode,
junction and hard-link aliases remain covered by the native evidence guards.

Portable tests model equal and distinct native IDs, missing targets and
embedded spelling mismatch, requiring zero preparation and zero dispatch.
The shared original native fixture adds existing and absent ASCII case alias
rejections. This conservative policy does not require enabling case-sensitive
directories on the runner and does not claim their exhaustive qualification.

## File/parent hierarchy conflicts

A complete artwork batch cannot contain a file target that another target
requires as a directory. The folded lexical map rejects either admission order
at a component boundary (including protected media). The native prospective
reader also checks missing-name ancestor relationships below the same verified
existing parent identity using Windows ordinal case-insensitive comparison.
This covers missing directory chains reached through a junction or Unicode
case alias; the check does not confuse similarly prefixed sibling names.
Rejection is terminal, before preparation, marker creation or any dispatch.

Portable regressions cover both orders, nested and case-variant names, and a
positive sibling-prefix case. The shared native fixture checks both orders
through real junctions and Unicode spellings, and verifies that rejected
prospective entries remain absent. Existing parents and files are still
validated separately. This does not claim a lock against later external
filesystem changes.
