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
