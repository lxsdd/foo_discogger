# Community mod candidate preparation (2026-12-04)

## Historical license evidence — not a new license declaration

Original upstream commit [8ecacd34, 2022-01-08](https://github.com/lxsdd/foo_discogger/blob/8ecacd3400cb18486de3b03ed078a23813a686d9/foo_discogger_ver.rc) identifies dayuyu and explicitly labels the DLL LegalCopyright field "GNU Lesser General Public License (LGPL) 2021". The later original commit [a3c8f92a](https://github.com/lxsdd/foo_discogger/blob/a3c8f92a3c8c8309daaf6df8e87d3ddac2d16587/foo_discogger_ver.rc) retains LGPL with the component year, as does master. This is affirmative historical evidence, not proof of the exact LGPL version or coverage of inherited code or vendored dependencies. The current source tree has no project-wide license text. Keep issue #7 open until scope, version, original foo_discogs provenance and third-party obligations are established. Preserve all original credits. No license grant is invented here.

## Package gate

The existing clean non-QA rebuild and both original-host load gates precede runner-local install-package qualification. The new script checks exact source SHA, manifest, SHA-256, sizes, PE machines and DLL characteristic, non-QA markers (ASCII/UTF-16), exact documented package contents and archive CRC/byte readback. The package layout is deterministic for identical input bytes; this does not assert reproducible compiler output. Test archives are removed within the same temporary-directory scope and never uploaded. Synthetic regression cases do not prove actual DLL or interactive installation behavior; the new exact-SHA native CI must execute the real package step.

## Release boundaries

The protected live OAuth/native GUI milestone is separate and must pin the exact tested source and its CI. Private delivery is a separate authorized route; the public workflow remains zero-artifact. A complete candidate still requires legal provenance, unambiguous inofficial mod branding/version, update and configuration acceptance, full live and synthetic functional gates, and qualified private delivery. No release, tag, public package or support commitment.

## Candidate identity

The proposed development version is 1.0.22.4 (previous local version 1.0.22.3). The About description and Windows file description identify it as an unofficial community mod and refer to this repository, retaining the original author and historical project link. The DLL basename, component registration name, original company/copyright resource fields and configuration GUIDs are not changed. The native build gate checks Windows file/product version metadata, unchanged identity and credits, and the compiled About markers in each QA and clean DLL. This does not establish upgrade/migration acceptance; no public version or download is announced.


## Install completeness and safe first-run recovery

The original native GUI harness supplied the SQLite template independently of the archive. The first package gate omitted `foo_discogger.dll.db`, which is required by the original `prepare_dbf_and_cache` path. Both architecture packages must include the exact committed, pristine template in addition to the DLL and help/CSS. Package qualification uses exact Git blob bytes, SQLite read-only integrity/schema checks, empty history and parsed-credit tables, required seed rows, and byte/hash readback. Test archives remain temporary; zero artifacts are published.

The original configuration load now checks and installs the database/cache prerequisite before saved configuration mutations, including when a previous initialization saved configuration but did not install the database. Existing regular databases with a valid SQLite header are never replaced. A missing database is staged in a reserved directory, compared byte-for-byte, and published without replacing an existing target. Malformed existing files or collisions with non-databases fail closed. The C++ portable tests exercise preservation, missing/invalid templates, partial and corrupted copies, exceptions, competing target creation and restart recovery; Windows no-replace semantics and actual host startup remain subject to exact-head native CI. This is not a full integrity check or schema migration of user databases, nor an actual upgrade from a previous installed binary. The package template's version table also contains generic Creative Commons license wording without an identified variant; the database provenance remains part of issue #7.


## Actual clean archive profile acceptance

The package qualification now invokes a separate Windows-only native host test for each exact local non-QA archive before temporary package cleanup. It verifies the archive, DLL and seed hashes; rejects unexpected/missing archive members; stages the extracted four members into isolated portable user-components layouts; verifies the pinned official foobar2000 installer and executable architecture; requires the running host to load the actual extracted DLL, not a QA DLL. The native sequence verifies first initialization, graceful exit, a restart with an independently inserted synthetic credit definition and no bundled seed, recreation of a missing disposable profile DB, and controlled refusal/preservation of a damaged disposable DB. The source archive members must remain byte-identical. No user media, secrets or persistent package artifacts are involved.

The portable Python self-test exercises archive/hash/PE rejection, SQLite fixture readback and the same sequence against a simulated host boundary, including deliberate profile-reset and corrupted-profile replacement mutations. Actual Windows host outcomes are separate and require the exact new CI run. Direct placement of archive members in an isolated profile is not the foobar2000 interactive component installer. Restart of the same version is not a binary upgrade from 1.0.22.3 or proof of historical configuration/tag-mapping migration. Protected authenticated acceptance, rights provenance and private binary delivery remain separate.

## Recent configuration migration by stable IDs

The master reference 1.0.22.3 and the mod 1.0.22.4 use the same three configuration GUIDs and the same 27 boolean, 56 integer and 20 string field IDs. Recent 54/55/56-integer configurations now validate the actual IDs against the field inventory used by the original save path before any settings are persisted. Only absent disk-cache TTL and artist-release-cache TTL IDs receive defaults. Present values and order remain intact, including a partially completed TTL migration. Duplicate/unknown IDs, missing required recent fields and unsupported count combinations fail closed instead of silently truncating or resetting the stored lists. Older recognized layouts retain their original migration path; a binary downgrade or arbitrary historical profile is not certified. The portable fixtures use the actual saved IDs; source contracts keep them aligned. No actual upgrade from an installed older DLL or full tag-mapping persistence across versions is claimed.


The 58e7c80 package run reached the actual clean Win32 host and found the expected extracted DLL and a profile DB, then rejected the unsupported assumption that their root indices must match. The harness now verifies exact loaded module identity and unique profile database independently, checks that the database does not relocate during startup or shutdown, and waits for an expected initialization dialog to close before clean shutdown. Local regression fixtures cover all four root combinations, duplicate DBs, wrong and foreign DLLs, and invalid DB locations. Native acceptance remains a separate CI result.


The b1fa482 exact native run passed all four clean archive profile stages on Win32 (first start, restart without seed with custom credit preserved, missing DB recovery, corrupt DB refusal). The observed module root was 0 and database root was 1 in every stage. x64 did not start its archive host because its Python installer pin omitted one hex digit; the preceding x64 build and native GUI gates passed. The corrected pin matches the existing verified PowerShell GUI pin. Static source contracts now compare both complete architecture pins and installer directory names, portable tests reject malformed/missing/modified cache inputs, and a real two-architecture cache preflight runs immediately after the initial host smokes. No native x64 archive PASS is claimed until executed.


The exact 7eae1b6 run 47386543735 passed clean archive profile acceptance on both architectures, with first start, restart preservation, missing database recovery and corrupt database refusal. The next consolidated source adds a runner-only original SDK profile migration gate (four recognized layouts, four rejected layouts, mapping preservation and disposable-state restoration), and a separately built 1.0.22.3 predecessor followed by the actual clean mod archive on the same isolated profile. Its two-version database test checks credit definitions and the four original history categories, followed by another restart. Native upgrade results are pending until the exact new CI executes. The native SDK fixture is not itself a cross-binary tag-mapping persistence test. All binaries are runner-local and no package is made available for distribution.

## Individual tag mapping import safety

The existing modern JSON and historical SDK binary .tm import paths formerly
allowed partial mutation of the pending dialog list, including a binary retry
on malformed JSON. The new import reads one bounded snapshot (8 MiB, 4096
rows, bounded name/script), validates explicit field types, non-null modern
GUIDs, duplicate identities and complete legacy framing, then stages an
independent list before a single ownership transfer. Unknown modern fields,
empty imports and conflicting append identities are refused. Exact duplicate
append identities are no-ops; older pre-GUID/zero-GUID binary rows receive new
identities as in the original loader. The current profile still determines
multivalue behavior. No persistent mapping or media write is performed by
import alone; the user must apply the pending list. Portable regressions cover
truncation, oversized fields and atomic staging, while the original native
profile fixture validates modern JSON and legacy bytes generated by the actual
SDK serializer. Cross-binary persisted mapping qualification remains separate.

## Individual tag mapping export safety

The matching export now serializes a nonempty, bounded modern JSON document,
rejects duplicate/null identities and validates a semantic import roundtrip
before creating any file. The actual destination is never opened for writing:
a uniquely named sibling is reserved with CREATE_NEW, flushed, read back and
published using a same-directory rename. A new destination cannot overwrite
a concurrent creation. Existing regular single-link files require explicit
confirmation and matching identity, size, attributes, write/change times
immediately before replacement. Directory/reparse/multiple-link destinations
are refused. Cancellation and failed preparation or rename preserve the
prior file; only the owned temporary name is cleaned up. The external-writer
race after final revalidation is not eliminated; this is not power-loss
atomicity or a general transaction over multiple files. Native disposable
fixtures check creation, import roundtrip, cancellation, invalid/empty input,
changed target, locked target, successful replacement and staging cleanup.
No protected profile, media library, or actual owner backup is touched.

## Cross-binary mapping qualification: pinned predecessor FD limitation

Run 47581679160 on e08ae726 passed both real Windows common-dialog API receipts.
The original Win32 predecessor then created the requested baseline.tm with
zero bytes. The pinned Jansson 2.14 source (684e18c927e89615c2d501737e90018f4930d6c5)
guards its file-descriptor reader and writer with HAVE_UNISTD_H; the Windows
configure logs report that header absent for both architectures. This is not
evidence of a successful predecessor JSON export.

The revised runner-only mapping gate does not patch the predecessor, its
dependency, or the host's config.sqlite. It checks the exact staged FD source
blobs and generated configuration per architecture. It first starts and cleanly
stops the unchanged predecessor to obtain an independent SDK mapping baseline.
The existing original Append from file dialog imports a disposable legacy binary
fixture using the SDK row stream (without the config-list count). The next
four starts cover applied predecessor, predecessor restart, mod first start,
and mod restart. After each verified clean shutdown, the same mapping GUID is
read from the portable SDK config store in immutable read-only SQLite mode.
Ordered GUIDs, names, UTF-8 scripts and all five serialized booleans must match
the independent expected baseline plus the four custom rows.

Both mod starts still require a nonempty actual GUI JSON export, identical
across restart and consistent with the stored rows. If predecessor JSON is
available it is also checked; a truly empty file may only be classified as
UNAVAILABLE_EMPTY when the pinned dependency configuration proves no FD
support. Missing, invalid, stale or changed exports are rejected. The derived
multivalue field is not in the SDK serialized row; the mod exports check it
across restart, but an unavailable predecessor JSON export is not proof of
its old GUI value. The existing credit/history database upgrade gates, exact
loaded DLL checks, original-host isolation, and no-upload policy remain.

Portable tests exercise the SDK stream parser, real disposable SQLite stores,
the capability check, and a synthetic host boundary including rollback/refusal
mutations. The exact native config-store schema, actual legacy import, and
both original-host runs require new CI evidence. No release or private
acceptance is claimed.

## Pending no-op/cancel and evidence-integrity qualification

The five-start migration gate additionally imports duplicate custom rows via
the mod JSON path (unchanged Apply state), then a distinct pending mapping
(enabled Apply), exports each pending list, cancels and reopens it. All four
additional exports must equal the independent expected list or its explicit
pending extension, as appropriate. The final clean mod restart must retain
only the applied predecessor rows. Three separate fixtures and nine export
receipts are bound to their actual file identity and SHA-256 through every
verified shutdown. Only the three dependency-bound predecessor export probes
may be empty; the six mod JSON exports and all fixtures must be nonempty.
The previously observed SDK mapping path, rows and digest must remain equal
between clean starts. This verifies mapping state, not identity of the entire
SDK config database. The native gate still requires both exact binaries on
Win32 and x64. No extra production write authority, release or OAuth evidence
is implied.
