# Verification regression matrix

Use a disposable Windows test environment or a physical test machine with a verified rollback plan. Do not disable Secure Boot or HVCI to simulate a failure on a working machine. Prefer mocked results for negative tests.

| Scenario | Expected verification result |
| --- | --- |
| Secure Boot false or unavailable | passed=false |
| HVCI configured but not running | passed=false |
| VBS not running | passed=false |
| Wheel disconnected, stale PnP records remain | passed=false |
| Only USB or only HID node present | passed=false |
| Present node missing a matching signed-driver record | passed=false |
| Legacy Logitech OEM driver bound to a present DFGT node | passed=false |
| Legacy service running | passed=false |
| Missing OEM CLSID registry value | passed=false |
| Missing install manifest or zero manifest files | passed=false |
| Manifest file hash mismatch | passed=false |
| Both healthy DFGT nodes bound to signed Microsoft input.inf, HVCI and Secure Boot active, manifest and provider checks pass, no running legacy services | passed=true |

The hardware-independent regression suite in `ffb-driver/tests/VerifyHvciStack.Tests.ps1` exercises these cases using mocked system queries and temporary files. It runs in the release build unless `-SkipTests` is used. Physical validation is still required; test results must be recorded from a successful run. Verification is read-only. A passing result is not proof of game compatibility, safe motor behavior or complete removal of all legacy driver packages. Check these independently before release.

## Reference input and game-facing qualification

The existing DirectInput inventory reports the installed registration,
not the uninstalled review DLL. Both x86 and x64 need independent checks.
The new `DfgtDirectInputInventory --sample-input` explicitly acquires
the single native wheel nonexclusively with the standard DIJOYSTATE2
format and reads X/Y/Z, 21 buttons and POV. It never creates or starts an
effect, sets gain or modifies persistent settings. DirectInput itself
may load the installed provider and cause open/stop/close; acquire is
not an electrical safety barrier. Keep external motor power disconnected,
wheel travel clear and other clients closed; obtain current approval per
AGENTS.md. Do not automatically start a normal broker or reacquire on
failure. The capture is manual and bounded; no force validation.

The owner follows neutral, steering, accelerator, brake, button/POV and
final neutral prompts. Report actual declared ranges and observed extrema,
button and POV coverage and counts. Require 80% span of the intended
axis, <=5% movement of other axes, centered steering within 5% of the
midpoint and released pedals within 5% of their high ends during neutral,
plus all 21 buttons, four cardinal POV directions and neutral. These
are qualification tolerances, not OEM specifications. A missed manual
action is incomplete coverage, not a confirmed hardware defect. Polling
can miss short pulses; no input latency claim. No automatic physical
capture in CI; only pure policy vectors and existing hosted no-wheel
enumeration. See INPUT-MAPPING.md for historical mapping.

After a separately approved installation on a reversible test machine,
record current commit, driver binding, architecture, game/build, input
axes, buttons, D-pad, profile and range selection, disconnect/close
behavior and rollback outcome. Begin with motor power off and input
only. Record actual FFB fidelity and physical recovery only under a
separate approved physical plan. Do not mark a game compatible on
inventory or parameter validation alone.

### Axis discovery follow-up

Local 2eba0ac x64 and x86 diagnostic builds succeeded. Native reference
C29A REV_1322 and x64 inventory (3 axes, 21 buttons, 1 POV, 1 actuator,
12 effect types) succeeded. The no-force broker failed to create both
pipes (231, ERROR_PIPE_BUSY). The subsequent input attempt failed at
the range query (0x80070002) before Acquire. No sweep was measured.
The existing pipe owner and exact missing axis were not established.

The next diagnostic discovers which standard DIJOYSTATE2 slots actually
map to axis objects via GetObjectInfo(DIPH_BYOFFSET), then queries
DIPROP_RANGE by the returned object ID. Require X and two distinct
additional mapped axes. Report native object metadata, mapped slots
and ranges. Determine pedal roles from separate manual sweeps, reject
shared axes and retain neutral, motion and button/POV tolerances.
Historical WinMM axis names are not assumed for DirectInput. A missing
mapping or failed property is an explicit non-pass, never a guessed
range. No persistent configuration or effect creation. Check existing
broker ownership before any retry; do not use an unknown broker or
automatically kill processes. CI and physical mapping validation pending.

### Manual capture usability follow-up

Hosted #122 (50130628943) passed 14/14 tests per architecture and
disposable installation lifecycle. Owner stopped the installed agent
and normal broker; the reviewed no-force broker then accepted two
input-only sessions with Open, two StopAll and Close all successful,
zero constant/heartbeat commands, clean disconnects. See INPUT-MAPPING.md
for actual physical input results; neither overall run passed.

Initial state was at least partly 32767 in both captures (all axes in
x86 neutral) before movement; this is consistent with but does not prove
a stale/default initial state. Add a separate bounded 12-second warmup
capture, explicit START/END prompts, 3-second preparation, longer
manual sweep/controls windows, live axis values and newly seen/missing
button IDs. Warmup is excluded from qualification, not used to invent
ranges or suppress faults. All previous thresholds and distinct pedal
requirements remain. No automatic reacquisition or output changes.
CI pending; repeat only with current motor-off approval and known
reviewed no-force broker. Do not infer input latency from these reads.

### Guided capture results

Hosted #123 (50136502844) passed 14/14 CTest targets per architecture
and disposable installation lifecycle. Local e73b999 built both
inventory executables. Guided x64/x86 captures confirm independent
full-range steering and pedals with matching slot assignments.
Initial neutral after warmup and all cardinal POV directions pass.
Cumulative button coverage 20/21 per bitness; operator reports a
known defective physical button, exact identity pending. x86 final
neutral recorded button index 6 at least once. See INPUT-MAPPING.md
for exact masks and remaining uncertainty. Strict overall results
remain false; do not lower or override the criteria. Obtain current
x86 broker log and clarify button observations before claiming
complete input qualification. Further full axis sweeps are not
necessary merely to reproduce the now-established mapping.
