# Native release-tree filtering and identity

Advanced-search preview editions were formatted into a local string but assigned to the parent item rather than the child item subsequently tested by the filter. This could hide a matching edition on the initial filtered rebuild even when a later cached filter found it. Use the same child string for the initial and cached filter paths.

Master and release IDs can have identical numeric values. Master-only vector lookups now require the decoded master row type before comparing the ID. Do not equate release IDs with master IDs. Filter arguments are borrowed by const reference instead of copying the filter and token array for every row.

Original-host regression: native master/standalone/child row lookups with the same numeric ID, plus an isolated real release-tree cache using the actual undefined-master artist sentinel, child-only text, initial filtered rebuild, then version-only, master-only and no-match cached filters. No network, HWND mutation, media writes or live credentials. Existing original-host QA remains mandatory on both architectures. This is a scoped filter and row-kind fix, not a complete cache/topology audit or measured performance improvement.
