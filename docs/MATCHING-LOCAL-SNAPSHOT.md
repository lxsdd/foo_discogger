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
