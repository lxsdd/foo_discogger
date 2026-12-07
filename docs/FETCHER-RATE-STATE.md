# Shared Fetcher rate state

The process-wide Fetcher serves concurrent search, release and artwork requests.
Its elapsed-time average, last-fetch timestamp, throttle delta, minute and rate
counters previously had unsynchronized reads and writes in request preparation
and response handling. Concurrent C++ accesses could race, irrespective of HTTP
transport correctness.

Both transactions now acquire the same mutex through `interruptible_lock`.
Queued acquisition checks cancellation every 10 ms; cancellation after acquiring
also releases the mutex through RAII. Throttle duration and diagnostic strings
are local snapshots. HTTP execution, body reads, decoding, retry/throttle sleeps
and logging happen outside the rate lock. Existing limit parsing, saturation,
thresholds and retry policy are retained. The guard serializes state updates;
it does not serialize entire requests or promise an exact aggregate API quota.

`tests/fetch_rate_original_test.py` compiles the original two transaction bodies
verbatim with real mutexes/threads and SDK string/reply mocks. Ten cases cover
queued cancellation without mutation for both transactions, subsequent recovery,
normal/unthrottled and image preparation, image decrement/zero saturation,
malformed headers and concurrent reply consumption. Against the previous original
Fetcher, preparation changes state despite queued cancellation; response handling
ignores queued cancellation. Both are expected failing regression reproductions.
The shared C++ interruptible-wait unit additionally executes early/post-acquisition
abort, cancellation while another owner retains the mutex, repeated counter
handoff and exception-unwind release, on portable and native Win32/x64 CI.

These mocks do not qualify real Discogs traffic or protected OAuth. OAuth client
and token lifecycle synchronization is separate work; this change makes no claim
that the whole Fetcher is thread safe. Native DLL, original-host, GUI, clean non-QA,
package and predecessor-upgrade gates must qualify each new receiver SHA.
