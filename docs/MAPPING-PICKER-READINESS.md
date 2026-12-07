# Native mapping picker: readiness before text input

The original upgrade adapter selects one exact filename Edit by HWND, dialog
owner/PID, class, layout and ancestor handles/IDs. These identity constraints
remain mandatory at every input boundary. Missing/replaced, reparented, foreign
or unexpected-modal/foreground states fail immediately; they are not retried.

A Shell focus transition may temporarily leave that same Edit disabled or
read-only after it was initially selected and before Unicode input. The original
adapter rejected this intermediate state immediately. The current adapter
polls only readiness of the already selected target, for at most three seconds,
at each pre-Unicode guard. No click, selection, text input or whole submission
is replayed by this wait. Stable unavailability times out without Unicode input.
Readback, post-entry inventory and confirmation retain their strict checks.

The triggering shared-source CI failed during the guard immediately after
`wait_focus`, with `EvidenceError: unsafe filename edit action`. That message
did not distinguish readiness from all identity conditions. The transient
read-only/disabled cases are independently reproduced at exactly that original
call boundary; they are not claimed as a conclusive reconstruction of every
native window attribute in that earlier run. Real receiving-SHA native package
and predecessor-upgrade gates must still pass; no earlier donor PASS is reused.

Regression coverage calls the original NativeFilePicker.enter_path, type_exact
and HWND/ancestor checks through a synthetic Win32 input boundary. Positive
cases permit transient readiness and exactly one Unicode submission. Negative
cases cover permanent unavailability, replacement, reparenting, foreign ownership
and foreground loss without Unicode/confirmation. Existing changed-target,
post-entry read-only, path-readback, ambiguity, partial-input and close-failure
tests remain required. These portable OS-boundary tests are not native host
qualification. The existing real common-dialog preflight and original two-binary
Win32/x64 upgrades exercise this same adapter and all existing export/profile,
No-op/Cancel, clean-start and artifact gates unchanged.

Run the focused portable suite from `scripts`:

```bash
python3 -m unittest test_mapping_upgrade_picker_churn test_mapping_upgrade_picker_input test_mapping_upgrade_picker
```

Full portable coverage remains in the existing validation.yml commands. No
protected OAuth scope, product mapping semantics, profile injection, productive
data, installation or binary delivery is added by this adapter correction.

## Snapshot revalidation follow-up (2026-12-06)

CHAT push 47708119526 / official SDK job 146267551465 passed nine hard
steps but failed the actual Win32 predecessor upgrade in the second pre-entry
snapshot at `self.field(edit) == selected` with `filename edit changed`.
The log does not prove which field member changed. The new pre-entry path
separates exact Field identity (all members except usable) from readiness.
Only the same unique owned filename Edit and unchanged confirmation HWND can
be polled for up to three seconds when readiness differs. Every poll rechecks
inventory, role, owner, foreground and exact ancestry; a replacement,
ambiguity, foreign identity or changed button fails. After entry the original
strict field equality and path readback remain. No replay or retargeting.
Portable regressions exercise original snapshot and submit_path, including
readiness loss between inventory and revalidation, timeout, identity changes
and strict post-write failure. Native receiving-SHA qualification remains
mandatory; the underlying native field transition is not conclusively known.

## Write-entry follow-up (2026-12-07)

CHAT source `5af4c35639d1e02a99d0cb70bb7e25319a97cdbf`, push `47897763993`, SDK job `146905666958` failed the x64 predecessor export at `mapping_upgrade_picker.py:write -> check_edit`, with `EvidenceError: unsafe filename edit action`. Win32 upgrade and nine SDK gates had passed. This shared script is byte-identical on the fully qualified AGENT review base `26de7af05b045a70dabe26fcc24b0d98d5f65b12`. No CHAT source is imported and no foreign ref is changed by this correction.

Two successful pre-entry snapshots do not reserve the Edit's readiness until `write` starts. The actual original method now performs a bounded readiness wait at this last boundary before any click/text operation. Every poll rechecks the full inventory's unique filename candidate, same HWND/layout/ancestor handles and IDs, exact owned picker/owner/foreground and unchanged confirmation HWND. Only readiness may recover; ambiguity, replacement, reparenting, foreign ownership, foreground/owner loss or changed button is terminal. A second `write` after entered text is rejected; post-entry readback and confirmation remain strict. No action or whole submission is replayed.

The original write boundary reproduces disabled, hidden, read-only and password-style transitions after both snapshots. Positive recovery, permanent timeout, seven identity-change cases and explicit second-write rejection join all existing input/snapshot/confirmation regressions. Independent post-write cases now each create their own picker rather than reusing an already-entered instance. Focused picker suites run explicitly on Linux and Windows baseline CI. These OS-boundary tests do not prove which native attribute changed in the failing run: that log did not distinguish identity from readiness. New exact-SHA real common-dialog and two-binary Win32/x64 upgrades must still pass all existing profile, export, No-op/Cancel and artifact gates. No gate is skipped or softened.
