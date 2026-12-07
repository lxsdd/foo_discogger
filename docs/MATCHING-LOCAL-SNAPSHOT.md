# Per-attempt local matching evidence

All automatic matching phases now receive the same immutable vector of local
file_info_impl copies, captured once per selected item at entry. Duration uses
the length carried by that same metadata value, not a second handle query.
Failed reads and null handles remain distinct absent slots, never positive
number, duration or title evidence. Subsequent attempts recapture the selection;
no cache survives the call. The original matching rules and physical write
admission remain separate. This does not claim an atomic multi-file metadb
transaction or protect changes after the matching attempt. Release topology
review remains separate.

The original title-veto fixture extracts the actual capture and publication
bodies. Five additional checks cover copy isolation (including duration),
unavailable and null rows, absent manager, and a synthetic change after capture
followed by fresh-attempt rejection. Existing original-host QA remains mandatory.
Native SDK semantics for file_info length and all original number/duration/edition
regressions must be checked on the receiving SHA. No local or native test pass
is claimed by this candidate preparation.

## Receiving provenance

Imported unchanged in scope from CHAT f8fa3be90da101abaae51fc30e95313e063fa5a2,
parent a386b0e8e2a7f2c3cf043fb009614a3770cb2513. That parent's consolidated
source tree independently matches AGENT 3c6f35ab50c8254a2a7aef5a5151a00826ae29a9
except the existing CHAT workflow branch filter. Snapshot donor push 47806419294
passed all five mandatory jobs and ten SDK hard gates with zero artifacts.
That is donor evidence; the receiving tree and its additional early topology/
failed-attempt guards require independent qualification. See
MATCHING-RELEASE-TOPOLOGY.md for the receiving original regressions and limits.
