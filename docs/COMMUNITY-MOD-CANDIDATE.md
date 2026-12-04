# Community mod candidate preparation (2026-12-04)

## Historical license evidence — not a new license declaration

Original upstream commit [8ecacd34, 2022-01-08](https://github.com/lxsdd/foo_discogger/blob/8ecacd3400cb18486de3b03ed078a23813a686d9/foo_discogger_ver.rc) identifies dayuyu and explicitly labels the DLL LegalCopyright field "GNU Lesser General Public License (LGPL) 2021". The later original commit [a3c8f92a](https://github.com/lxsdd/foo_discogger/blob/a3c8f92a3c8c8309daaf6df8e87d3ddac2d16587/foo_discogger_ver.rc) retains LGPL with the component year, as does master. This is affirmative historical evidence, not proof of the exact LGPL version or coverage of inherited code or vendored dependencies. The current source tree has no project-wide license text. Keep issue #7 open until scope, version, original foo_discogs provenance and third-party obligations are established. Preserve all original credits. No license grant is invented here.

## Package gate

The existing clean non-QA rebuild and both original-host load gates precede runner-local install-package qualification. The new script checks exact source SHA, manifest, SHA-256, sizes, PE machines and DLL characteristic, non-QA markers (ASCII/UTF-16), exact documented package contents and archive CRC/byte readback. The package layout is deterministic for identical input bytes; this does not assert reproducible compiler output. Test archives are removed within the same temporary-directory scope and never uploaded. Synthetic regression cases do not prove actual DLL or interactive installation behavior; the new exact-SHA native CI must execute the real package step.

## Release boundaries

The protected live OAuth/native GUI milestone is separate and must pin the exact tested source and its CI. Private delivery is a separate authorized route; the public workflow remains zero-artifact. A complete candidate still requires legal provenance, unambiguous inofficial mod branding/version, update and configuration acceptance, full live and synthetic functional gates, and qualified private delivery. No release, tag, public package or support commitment.

## Candidate identity

The proposed development version is 1.0.22.4 (previous local version 1.0.22.3). The About description and Windows file description identify it as an unofficial community mod and refer to this repository, retaining the original author and historical project link. The DLL basename, component registration name, original company/copyright resource fields and configuration GUIDs are not changed. The native build gate checks Windows file/product version metadata, unchanged identity and credits, and the compiled About markers in each QA and clean DLL. This does not establish upgrade/migration acceptance; no public version or download is announced.
