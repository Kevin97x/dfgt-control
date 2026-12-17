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
