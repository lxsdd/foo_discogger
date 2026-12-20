# Discogger lxsdd Mod

R91 is based on upstream 1.0.22.3. R90 used file version 1.0.22.4.
Starting with R91, keep the first three numeric fields for the upstream
line and use the fourth for the monotonically increasing mod revision.
Show the fork and revision in foobar2000, e.g. 1.0.22.91 (lxsdd Mod R91).
Record the exact upstream baseline separately when rebasing. A numeric
file version alone cannot uniquely identify a fork.

Use the same revision in the package name, upgrade version check and
identity fixtures. Identify each private build by its full source commit
and package SHA-256. Never reuse a shipped revision for changed binaries.
Keep foo_discogger.dll for in-place upgrades. Original and mod share
component identity and must not be installed side by side in one profile.

Ship one archive with the Win32 DLL and shared resources at root and
the x64 DLL at x64/foo_discogger.dll. Both architecture records reference
the same file and package hash. Host tests materialize the selected payload
in disposable profiles. They do not automate the Preferences installer UI.
