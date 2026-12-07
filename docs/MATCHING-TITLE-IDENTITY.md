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
