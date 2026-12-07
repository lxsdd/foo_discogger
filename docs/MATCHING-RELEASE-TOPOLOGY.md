# Matching entry admission and failed-attempt state

Automatic matching previously dereferenced the release tree in route setup and
assumed ordering before reaching the later title-veto guards. A null disc could
crash there. A thrown metadata read/allocation/route error could also leave the
prior successful mapping list/status in the TagWriter.

At entry, mark the matching result failed/insufficient and clear its previous
mapping list before any validation or evidence capture. Admit only a present
manager with a nonempty selection and a nonempty release tree whose discs and
tracks are present/nonempty, whose coordinates fit native int fields, and whose
track-count sum cannot overflow size_t. Reject invalid structures before metadata
reads, total-track dereferences or route allocation. Explicit route coordinate
casts follow that admission. A normal successful/assumed result still publishes
one fully checked candidate; exceptions propagate with old mappings invalidated.

The immutable local metadata snapshot imported from CHAT is captured once after
admission and reused by every matching phase. No cross-attempt cache is added.
This admission is not a lock or freeze of the release graph: it does not prove
safety of concurrent mutation after validation, audit all Release consumers, or
replace physical tag-write/file-ID/no-op/stale guards. It clears matching approvals,
not an assertion that all previously displayed UI/tag results are atomic.

The original-method fixture now executes 53 cases, including eight invalid entry
shapes on success/assumption routes, no read/route side effects, cleared prior
state, same-writer recovery, and preserved typed read/route exceptions. The exact
pre-fix original entry crashes on null-disc and retains approval after a read
exception. SDK-shaped values and preceding route decisions remain mocked; this
is not an original-host result.

The original foobar host duration/matching QA additionally seeds actual successful
TagWriter mappings, mutates four synthetic release shapes (null disc, null track,
empty tree, empty track list), requires failed/empty state, restores the tree and
requires successful matching again. The existing GUI evidence now requires
MATCHING_TOPOLOGY=PASS cases=4; neither architecture may pass without that proof.
No network, real library or physical media writes are introduced. Exact receiver
CI must independently execute these gates; protected OAuth acceptance is separate.
