# Physical metadata batch identity

The final metadata writer supplements its existing path/subsong, complete
snapshot, deletion and fresh physical-tag checks with existing-file IDs for
every selected target. A missing/unverifiable ID or two selected paths naming
one ID rejects the entire batch before allocating its write payload or calling
the asynchronous SDK writer. Binary IDs are compared in full, including NULs.
Unselected wrappers do not participate in this supplemental identity set.

The adapter reuses the already tested Windows existing-file identity reader:
volume plus 128-bit file ID, with its documented Windows 7 NTFS fallback.
It performs read-only attribute queries and creates no files or directories.
Hard links, junction paths and Unicode case aliases therefore cannot enter the
same selected metadata batch twice merely because their strings differ.

Portable tests cover distinct/duplicate/missing IDs, selection, binary IDs and
provider exceptions. The shared native fixture also exercises this exact
metadata admission function against actual disposable Windows files, hard
links, junctions and Unicode aliases in both MSVC unit and original host gates.
Their result must be verified on each receiving SHA; local portable tests are
not Windows qualification.

The physical read now records the existing-file ID before and after the
original decoder read; a missing or changing ID makes that read incomplete.
Preview staging carries this ID with the original physical tags. The final
selected-batch admission and the fresh physical-tag read both require the same
nonempty ID. A replacement with identical tags, bytes or timestamp therefore
cannot reuse that preview merely because metadata equality still holds. A
complete fresh read can authorize a new preview; failure cleanup clears IDs
alongside snapshot permissions. Virtual/subsong safety is unchanged.

Portable regressions cover matching, missing, changed and binary snapshot IDs.
The shared Windows fixture replaces an actual file while preserving bytes and
mtime and requires stale admission plus fresh-read recovery. The original host
stale-disk command additionally exercises file_info_manager on a disposable MP3:
unchanged no-op allowed, identical replacement denied before callback/dispatch,
and fresh-read no-op recovery. These gates must pass on the exact receiver SHA.

This is observed identity evidence, not a filesystem transaction or a content
hash. Replacement/writes after the final identity check and before/during the
asynchronous SDK commit remain possible; in-place content changes are not
excluded by a file ID. Existing fresh metadata checks and completion readback
retain their limits. No automatic rollback/retry, whole-file integrity proof or
claim of external-race exclusion is added.
