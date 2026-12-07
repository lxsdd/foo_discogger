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

This is pre-dispatch alias detection, not a filesystem transaction. It neither
binds an earlier preview to the original file ID nor prevents a later external
replacement/write between admission and the host's asynchronous commit. The
existing fresh metadata check and post-completion readback retain their stated
limits. No automatic rollback or retry, whole-file integrity proof or claim of
external-race exclusion is added.
