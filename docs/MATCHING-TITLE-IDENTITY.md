# Exact other-track title veto

A complete, uniquely identifying local TITLE may contradict a duration,
numbering or explicitly assumed-order candidate. The selected loaded release's
flattened track titles are indexed using the same full-title identity and
collision rules as the existing duration tie-breaker. If the unique exact
match identifies another row, reject the whole automatic candidate and show
CHECK TITLES. Existing number, mix and release/edition veto priority remains.

This is negative evidence, not title-only approval. Missing/unknown titles,
multiple local TITLE values, duplicate/fold/prefix collisions and unrelated
text do not supply a veto. The assigned exact title fast path avoids scanning
the entire index for already matching rows. No fuzzy positive matching, no
input mutation or change to manual mapping. The common index caches remote
normalization once per matcher invocation and once per final title check.

Portable coverage exercises the original title index and collision cases;
original native TagWriter regressions cover duration, number and assumption
routes, late-row rejection, existing release-ID priority, neutral missing and
multivalue evidence and successful recovery. The existing native status
fixture exercises the new caption and manual override. Exact source CI is
required; protected OAuth and owner acceptance remain separate.

## Independent receiving-branch review

Imported from immutable CHAT source fa4967cfc919d1aa08b4555c8b61c30294bd971a,
parent c10adb9e4f13d28fbbf41e9cb510331a16642d5f. Its exact push 47778503277
passed all five required jobs and ten SDK hard gates, with zero artifacts.
That evidence is donor-only; receiving source requires its own qualification.

The review found that the new veto reserved titles through
Release::get_total_track_count before checking each disc for null. The original
count method dereferences every disc. A malformed tree therefore crashed before
the intended fail-closed guard. Remove that premature count; title storage grows
while traversing the already checked disc/track nodes. This changes neither title
identity rules nor automatic approval policy.

The receiver additionally compiles the original match_tracks publication body,
title-veto method, mapping-location guard and Release track-count method verbatim
with SDK-shaped values and preceding route decisions mocked. Its 30 cases cover
correct and contradicted candidates, late-row rejection/recovery, explicitly
assumed order, existing veto priority, multi-disc offsets, missing/multivalue/
fold/prefix collision evidence and invalid mappings/trees. The pre-import original
entry fails the title-veto expectation; the uncorrected donor helper segfaults on
a null disc. Both actual original reproductions are retained through test CLI
source overrides. This is not a replacement for original-host matching/GUI tests;
those remain mandatory receiving-SHA gates. No media or user data is written.

The strict receiving MSVC original-body build also exposed implicit size_t-to-int
coordinate assignments in the pre-existing assumed-order route (C4267 under WX).
Check native-coordinate representability before explicit conversion, disable the
whole candidate on overflow, and exercise INT_MAX, INT_MAX+1 and SIZE_MAX boundary
values through the same shared predicate. No warning suppression or gate relaxation.
