# Complete bounded HTTP streams

Both original fetch paths use the same bounded stream reader. The 64 MiB input
limit is inclusive: at a full maximum buffer it probes one byte for EOF without
allocating beyond the cap. A true extra byte rejects the response and clears
the output. A short read is not an EOF receipt; the reader continues until zero
bytes are returned. This also preserves cancellation and I/O exception identity
while discarding partial output before propagation. Cancellation is checked
after each read and before publishing either ordinary EOF or the cap probe.
Existing gzip decoded-size/CRC/full-input checks remain separate and unchanged.

An isolated compilation of the two unchanged production read-loop bodies at
b4284d4408eb615c06526ab55b12c6d2af5db029 rejects an exactly-64-MiB input in both
paths. It supplies SDK read/buffer bindings, not a reconstruction of the loops;
it is not a full native baseline HTTP request. The new shared production helper
has twelve executable positive/negative cases: empty/one-byte/aligned/chunked
reads, an actual disposable 64 MiB file and a one-byte-oversize file, cancellation
before/during/at ordinary or cap-probe EOF, an I/O failure and an invalid returned count. Tests require
empty output after rejection/failure and preserve the original exception type.

The shared fixture runs on Linux, MSVC x86/x64 and in both real original hosts
using the original PFC buffer. Its native binary file is created only under the
already verified disposable runner directory and removed afterward; it is not
an owner media/profile write. The original host requires its HTTP_STREAM marker
before its GUI gate can pass. These are stream/SDK-buffer regressions, not live
HTTP/authentication tests; the protected acceptance is a separate SHA milestone.
