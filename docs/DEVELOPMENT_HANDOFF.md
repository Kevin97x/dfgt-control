# DFGT Control — development handoff

Snapshot: 2026-12-17. This transfers the established engineering decisions,
evidence and next work from the ChatGPT-assisted development sessions to a
local coding agent. It is not a release authorization. Read AGENTS.md first.
For exact historical evidence, use docs/PERFORMANCE.md,
docs/broker-failsafe-validation.md, Git history and
[PR #39](https://github.com/Kevin97x/dfgt-control/pull/39).

## Current state (2026-12-19)

Work on review/alpha4-practical-hardening follows f2bb04e (hosted #135).
The owner confirmed graphical upgrade to 0.1.0-ci after the process-only
execution policy fix. Preserve archives and profiles. The new candidate
uses 0.1.1-rc.2 to order it above that CI build. Discard rc.1 as an
installation candidate because it predates the agent profile fix. Interactive UAC, repair,
Installed Apps removal and reinstallation of this candidate remain open.
No version recovery feature is planned. See SETUP.md and FFB-QUALIFICATION.md.
Agent-launched brokers now watch the original process handle. Test exit
with USB and power disconnected before authorizing any device access.
A blocked synchronous HID call can still delay cleanup. Prior motor-off
approval has expired. Powered FFB and real games remain unqualified.

## Historical direction (2026-12-18)

The owner has narrowed the scope to a robust personal-use build, retaining
professional code quality, measured low latency, hardware safety and graphical
installation/removal. See AGENTS.md for mandatory acceptance criteria. The
current local review branch is review/alpha4-practical-hardening, based on
3d9cac4be083addca0e1cbde03600a61bec3c943. Alpha 3 is the installed reference;
Alpha 4 no-force input monitoring was validated by the owner, but powered FFB,
actual rollback and game compatibility remain unverified. Keep motor power
disconnected. Do not install or publish without separate approval. The older
snapshot below is historical, not the current workspace state.

## 1. Starting point

- Repository Kevin97x/dfgt-control; default public branch main; integration
  branch develop; active feature branch fix/broker-failsafe-hardening,
  draft PR #39 into develop. Nothing from this PR has been merged.
- Last code snapshot before handoff:
  0f7f981fab9323152408450556f32650b43dbb44 (idle scheduler).
  Last confirmed completed code CI: #114, run 50037360237,
  11/11 x64 and 11/11 x86 CTest targets plus package/install lifecycle.
  #115, run 50039332417, was in progress when checked for this handoff.
  Verify current GitHub state; the handoff documentation commit may
  supersede that PR run under CI concurrency policy.
- Reference machine: Windows 11 build 26300, Windows SDK 10.0.26100.0,
  MSVC 19.44.35230, native PowerShell, CMake, .NET 10 target.
  Existing x64 and Win32 CMake build folders are under ffb-driver.
  Selected local review worktree is dfgt-failsafe-review (original
  dfgt-diagnostics checkout should remain untouched). It was detached at
  8fcc759 after last reported hardware run; confirm actual HEAD/status.
- Installed Alpha 2 remains unchanged. Do not run installer or remove
  original drivers for the handoff. No new release or migration approved.
- Reference DFGT: VID 046D, native PID C29A, REV_1322, joystick
  usage page 1/usage 4, eight-byte output reports. Compatibility PID C294
  observed on genuine USB reconnect; same-location native transition
  demonstrated. Do not generalize to other wheel models or revisions.

## 2. Intended product

Maintain original hardware identity and game bindings, signed Microsoft
HID stack and Windows security. C++20 user-mode COM DirectInput provider
for x86/x64, single C++ broker for HID output, native C++ tray agent,
C# WPF .NET 10 x64 profile editor. English UI and project documentation,
offline operation, no telemetry/cloud, exact foreground executable profile
selection. 40–900 degree range, all DirectInput effect categories,
predictable OEM behavior and optional independently configurable enhanced
profile only after validation. Reversible, backup-first migration and
manifest-guarded uninstall. Prioritize user-visible reliability and
responsiveness, not artificial latency claims. Do not overdrive stock motor.

## 3. Source map and actual architecture

| Path | Responsibility |
|---|---|
| ffb-driver/src/DfgtDirectInputFfb.cpp | COM factory, IDirectInputEffectDriver, effect parsing/mixing, timer and heartbeat, synchronous request/response transport |
| ffb-driver/broker/DfgtFfbBroker.cpp | sole HID writer, native device/open/close, range lock, game and control IPC, fail-safe, lab timing |
| ffb-driver/agent/ | discovery, safety gate, profile automation, tray and broker lifecycle |
| ffb-driver/ui/ | WPF settings and profiles |
| ffb-driver/shared/BrokerProtocol.h | versioned FFB/control messages, private diagnostic endpoints |
| ffb-driver/shared/NativeDeviceDiscovery.* and NativeModeTransition.* | metadata-only discovery, strict same-location reference transition |
| ffb-driver/shared/DfgtReports.h, StopSequence.h | report serialization and full six-report stop sequence |
| ffb-driver/shared/OverlappedPipe.h and HID output helper | bounded check/cancellation/drain paths |
| ffb-driver/shared/FastStartGate.h, IdleScheduler.h, TimingSamples.h | current isolated experiments and policy/statistics |
| ffb-driver/tests/ | hardware-free CTest targets, COM probes, discovery, timing and script regression tests |
| tools/Build-Release.ps1 | both architectures, WPF publish, tests, package |
| tools/Test-InstallLifecycle.ps1 | disposable hosted installation lifecycle only |
| .github/workflows/build.yml | hosted Windows build/test/package, superseded PR runs canceled |

IPC is local message-mode, current SID plus SYSTEM/admin, remote rejected.
FFB wire version 2 (pipe name retains v1); Open/Constant/StopAll/SetRange/
Heartbeat/Close/Spring/Damper/Friction. Control version 1 includes attach,
status, profile, detach/emergency, InitializeNative (7) and ParkWheel (8).
Consult header rather than duplicating wire layouts. Broker device mutex
serializes HID operations across game/control; not a cross-process mutex.
Production output still synchronous; FFB server uses overlapped pipe I/O.
Provider heartbeat is 100 ms; broker active lease is 350 ms. Cancellation
request does not guarantee driver drain or physical stop within deadline.

## 4. What has been verified

- Stop sequence attempts all six reports even when some fail; preserve
  first failure. Fake-device private-pipe tests cover actual broker
  sessions, sticky faults, close failures, reconnect, parked state,
  idle health and no-force paths. Fault latch is process-local.
  Agent blocks relaunch/profile automation after fault; durable record
  prototype exists but is intentionally not integrated.
- Reference native discovery and explicit C294 to C29A switch validated
  with strict reference profile and USB-location verification, no blind
  retries. Broker-owned opt-in lab native initialization, attach/profile,
  park and deliberate reconnect demonstrated (9108d98); automatic native
  switch is not enabled in normal startup. Unexpected unplug blocked
  agent automation; the trace included a broker restart, so continuous
  process-latch persistence through that reconnect was not independently
  demonstrated.
- Watchdog lab disconnect and lease-expiry cleanup succeeded, with actual
  stop/range reports but simulated force and external motor power off.
  Sync and experimental overlapped WriteFile both worked. Expiry around
  375 ms in one coarse A/B sample; not proof of torque cessation.
- x86/x64 installed-runtime DirectInput inventory: native 046D:C29A,
  3 axes, 21 buttons, 1 POV, 1 actuator; 12 advertised types (1 constant,
  1 ramp, 5 periodic, 4 condition, 1 custom). Inventory does not acquire
  or create/start effects itself, but may load provider and open/stop/close
  broker. It describes installed registration, not review DLL.
- Isolated lab DLL: NODOWNLOAD accepted 12 parameter sets; invalid
  periodic and custom cases rejected; clean unload. Parameter validation
  is not effect fidelity or physical delivery. x64 physical no-force
  benchmark checks at 704f05f and 8fcc759; x86 ABI and earlier timing
  capture verified, latest parameter run x86 not physically repeated.

## 5. Performance evidence (reference PC)

Application-visible Raw Input: legacy three-run means 296.238 reports/s,
3.348 ms interval, p50 2.000, p95 2.030, p99 5.355 ms.
New single run at 68dee8a: 7299 reports/19.989 s, 365.146/s,
mean interval 2.461, p50 2.001, p95 4.002, p99 8.028, max 186.041 ms,
0.860% one-core probe CPU. Motion differs; not a controlled driver
speedup or physical latency measurement.

Synthetic private pipe (200 samples each): polling mean 12.642 ms,
p95 16.041; event-driven mean 0.005 ms, p95 0.005, p99 0.011.
Not production dispatch or motor latency.

| No-force x64 benchmark | Start mean ms | Stop mean ms | StopAll commands |
|---|---:|---:|---:|
| 704f05f synchronous | 18.029330 | 17.970627 | 69 |
| 704f05f overlapped | 12.032980 | 11.966620 | 69 |
| 8fcc759 overlapped baseline | 12.026357 | 11.973247 | 69 |
| 8fcc759 lab fast start | 0.029663 | 11.970200 | 37 |

StopAll processing mean 17.9448 ms sync vs 11.9491 ms overlapped,
six reports retained. About 33% reduction in isolated transport.
Fast-start p95 0.0365 ms; 33 logical nonzero constants both variants,
30 measured calls each, zero drops, 12/12 parameter checks and both
invalid rejections, unload true. The first unoptimized start is excluded
by warmup. Fast-start omits only redundant pre-start stop after
acknowledged idle StopEffect for the exact benchmark constant; real
nonzero HID output suppressed. No production or physical speedup proven.
Do not conflate broker microseconds for suppressed logical constants
with real stop path or motor response.

## 6. First task — validate idle scheduler, then move toward integration

0f7f981 introduces an opt-in lab idle scheduler (stop-token-aware wait
when no playing effects or cached outputs need reconciliation). Active
2 ms requested cadence stays unchanged; heartbeat unchanged. Pure
predicate checks do not prove all thread interleavings. New probe modes
compare five seconds of idle process CPU/cycles and observed natural
expiry of a 250 ms logical constant effect. Fast-start disabled in both.
No measurements yet.

First verify repo/branch, toolchain, CI and source/test scope; build and
run hardware-free regressions locally. Review idle wake and shutdown
races, output-cache reconciliation, failure handling and measurement
validity. If there is no current human confirmation of motor power
disconnection and test conditions, ask once before hardware tests.
After approval, use only the isolated no-force endpoint. Example,
from repo root (check commands and exit codes first):

```powershell
cmake --build .\ffb-driver\build-x64 --config Release --target DfgtFfbBroker DfgtFfbTimingProbe
.\ffb-driver\build-x64\Release\DfgtNativeModeProbe.exe --discover
```

Require unique native reference C29A; no auto-switch. Stop if unexpected
state. Check DfgtAgent/DfgtControl/DfgtFfbBroker processes first; coordinate
shutdown of any existing idle development instance. Do not stop a live
game session. Launch exactly one
`DfgtFfbBroker.exe --timing-no-force-overlapped` from build-x64/Release,
capture stdout/stderr, wait for actual timing-lab-ready. Run sibling
`DfgtFfbTimingProbe.exe --scheduler-baseline` then
`--scheduler-idle` sequentially, wait for readiness between sessions;
check exit status and broker summaries, stop on error. Use scoped process
handles, bounded supervision and clean shutdown after completed sessions;
do not retry uncertain HID operations. No tray agent in timing mode.
Repeat matched captures if needed for CPU measurement quality.
Report CPU time/cycles, idle seconds, observed logical expiry and broker
counts. Zero CPU time can be measurement granularity; cycles depend on
clock and scheduling. Probe process only, not broker/whole driver.
This is not a real-time expiry bound or physical motor stop.

## 7. Prioritized remaining engineering work

After the idle test, review code and plan a few coherent deliverable
milestones, not a series of benchmark-only commits.

1. Make effect-state and scheduler tests meaningful using inert/fake
   transport and deterministic time where feasible. Cover updates,
   overlapping effects, delayed starts, finite expiry, paused/off/reset,
   gain changes, condition ownership, shutdown/wakeup and failed transport.
   Audit provider synchronization and cleanup error propagation:
   DeviceID(end) currently ignores StopAll/Close results; Close discards
   reply; Matches checks can occur before state lock; heartbeat/state
   ordering and cached periodic output need review. Audit deadline
   overflow and iterations semantics. These are review targets, not
   assumed fixes. Do not weaken existing guards.
2. Generalize performance changes only with an effect-state model and
   evidence. Lab fast-start is deliberately hardcoded to one effect;
   do not just remove its guards. Review slot ownership, range-lock
   interaction, stop/restart behavior, update deduplication and
   uncertain transport outcomes. Default HID transport remains sync.
   Assess overlapped output for normal operation under bounded tests,
   not via blind promotion. No hardware deadline guarantee.
3. Validate input and games: axes, pedals, buttons/D-pad, center,
   linearity, 900-degree range and both bitnesses. Read-only input
   acquisition and representative game compatibility tests before
   any powered testing. OEM compatibility first.
4. Production integration of broker-owned native initialization,
   reliable device identity, safe explicit recovery, profiles and
   installer rollback. Review older docs (ARCHITECTURE currently
   describes automatic relaunch/recovery that differs from the draft
   sticky fault/one-shot behavior). Address persistent-fault design
   only if required by the agreed physical safety plan; existing durable
   prototype is parked, not a production safety guarantee.
5. Controlled physical validation by owner: separate approved plan,
   independent physical power cutoff, bounded force and duration,
   verification of stop, crash/disconnect, range, thermal/mechanical
   behavior and effect fidelity. Keep security enabled. No unattended
   powered tests. Then review integration, install/rollback,
   release notes and Alpha 3 candidate. Approval required for
   merge/install/release.

The agent should use local tests autonomously within the approved
workspace, investigate failures, and bring Kevin decisions rather than
repeated routine commands. Keep separate review of changes. When
hardware or safety evidence is missing, clearly label the blocker and
continue useful hardware-independent work instead of inventing results.

## 8. Local review update (2026-12-17, supersedes sections 1 and 6)

Review branch review/provider-scheduler-19a8c3e starts at 19a8c3e.
Build 116 passed on that base. The no-force idle comparison and initial
provider fault regressions are complete locally. See PERFORMANCE.md
and broker-failsafe-validation.md for measurements, failures and limits.
No approval to push, merge, install or release is implied.

Next, test concurrent condition and software effect ownership with
inert transport. In particular, inspect the broker's zero Constant
path (device StopAll) while a condition remains logically active.
Review delayed starts across pause/off, duration updates, infinite
iterations and range interaction before changing mixing semantics.
Keep scheduling and overlapped HID experiments isolated. Hosted CI
for the new code, game/input checks and physical gates remain open.

## 9. Mixed effect review (2026-12-17, supersedes section 8 next steps)

The review changes based on 8a1e3d1 fix condition loss after a successful
zero command, define slot arbitration, and guard gain, profile and detach
transitions. See ARCHITECTURE.md for ownership and agent behavior,
broker-failsafe-validation.md for tests and PERFORMANCE.md for idle
measurements. The earlier automatic broker relaunch description was
outdated. The process-local latch and one-shot launch policy remain.

A delayed-acknowledgement regression covers repeated zero crossings
and a competing gain update. Next, quantify active mixing timing tails,
range boundary restoration and game-specific expectations for shared
slots. Pause and actuator-off still use wall-clock deadlines. Profile
changes can wait for an idle interval. Keep full stops, current wire
contracts and conservative defaults. Review input acquisition and
x86/x64 game coverage before powered work. No hardware authorization
carries forward. Hosted CI, physical validation, packaging, rollback
and release gates remain open.

## 10. Active performance and steering review (2026-12-17)

Changes on bd259f4 integrate paced heartbeat wakeups, sequential IPC
event reuse, reduced mixer work, allocation-free validation of custom
sample buffers, lease-gated steering boundaries and bounded synchronous
fallback. See PERFORMANCE.md and broker-failsafe-validation.md. The
100 ms heartbeat, 350 ms lease, stop sequence and IPC layout remain.
The additional boundary force cannot rearm from an idle connection.

Active timing tails remain significant, particularly with delayed ACKs.
Preserve transaction ordering. Test foreground/game behavior and the
native input mapping on both architectures before considering a change
to scheduling defaults. The idle scheduler is the first candidate for
a controlled rollout after those gates. Keep fast start, report skipping
and overlapped output isolated. Physical validation of direction, force
and recovery requires a separate plan. No authorization carries over.
Do not infer Alpha 3 readiness from local tests. CI, installer rollback
and release qualification remain open.

### Provider status and integration follow-up to 99398a9

The provider serializes all writers through acknowledgement. Writers
take the state lock then the status lock. Both status APIs use only
the latter. Only the sole timer can release it early during a nonzero
to nonzero sample with unchanged ownership and no expiry. Readers must
never inspect render caches or wait for the pipe under this lock.
A rejected ACK still latches the first error and triggers cleanup.

Run provider-integration alongside provider-scheduler on both architectures.
It compiles the ordinary restart path without the lab shortcut and injects
only an inert endpoint and scheduler controls. Tests hold a sample reply
through both status calls, then accept or reject it. Both production DLL
behavior and the timing lab exclude the precise timer. The shipping DLL
also excludes idle gating. See PERFORMANCE.md for cost and timing.
Next validate mixed game workloads and delayed responses under contention
before considering idle enablement. Retain the separate physical approval
gate and compare with OEM behavior before claiming compatibility.

## 11. Independent review follow-up (2026-12-17)

Remote ac267c7 / build 117 is the confirmed starting point. Codex was
interrupted by its usage limit before completing the next task. The
subsequent browser-assisted change addresses status inconsistency and
missing/invalid provider replies using a shared transaction deadline and
disconnect on uncertain framing. Normal negative ACK cleanup retained.
See architecture and validation notes; CI required. Browser session has
no access to the live local worktree, so check for uncommitted changes
or local commits before synchronizing. Do not discard them. After CI,
measure active timings/CPU again and verify deadline budgets under
representative workloads. No physical or production readiness claim.
Idle scheduler, report deduplication and overlapped HID remain gated;
a blocked HID driver can still delay physical cleanup.

## 12. Active cadence comparison

Build 118 passed both architectures (13/13) and hosted installation
lifecycle. Add a test-only phase-aware next sample deadline and paired
hosted active measurements to distinguish relative wait overhead from
scheduler/ACK delay. No high-resolution clock, no catch-up queue and
no default scheduler change. Evaluate the hosted output before changing
anything further. If not materially useful, stop this experiment and
prioritize input mapping, OEM compatibility and controlled integration
of the already validated changes. No local worktree, motor or installer
access in this browser session; CI pending.

## 13. Close cadence experiment; qualify game-facing input

Hosted #119 passed all 13 tests per architecture and disposable
installation. Relative/deadline captures showed no convincing jitter
benefit, with more cycles in deadline mode; see PERFORMANCE.md.
Keep the experiment isolated and do not spend routine CI time on its
benchmarks. Extend existing DirectInput inventory with an explicit
nonexclusive input capture and hardware-free qualification checks.
Current installed registration only; no install, effect creation,
physical capture or game test in browser session. Next: review CI,
check the local worktree, obtain current motor-off approval and run
the input qualification on both architectures. Any missed manual
control is incomplete evidence, not automatically a defect. Plan
production integration and OEM/game comparison with rollback and
separate physical gates.

Hosted #120 (50058442232) failed during x64 compilation of
DirectInputInventory.cpp at the constexpr DIJOFS offset array (MSVC
C2131). Use a const array with the same SDK-defined offsets. No change
to capture policy, runtime provider, or regression assertions. Tests
and packaging did not run in #120; replacement CI required.

## 14. Input qualification follow-up

Hosted #121 (50059107542) passed 14/14 CTest targets per architecture
and disposable installation lifecycle. Owner fast-forwarded the local
review branch to 2eba0ac and compiled both inventory architectures and
the x64 broker. Native discovery succeeded. Both broker endpoints were
busy (231); the sample still enumerated reference capabilities but
failed the first unsuccessful range lookup with 0x80070002, before
acquisition. Exact failing axis and pipe owner unknown. Do not infer
a hardware defect or an actual sweep result. New diagnostic discovers
mapped standard axis slots and queries range by object ID; pedal roles
are established by separate sweeps. No shipping runtime changes.
Check CI and process ownership, obtain current motor-off confirmation
and use only one reviewed no-force broker before repeating capture.

## 15. First physical input sweeps

Hosted #122 passed 14/14 per architecture. The original busy pipes
belonged to the installed Alpha 2 agent/broker; owner ended them while
motor power was disconnected. Local updated diagnostic captured x64
and x86 sessions through the review no-force broker, all four IPC
messages acknowledged per session and no constants. Both architectures
expose X/Y/Rz; x64 isolated pedals qualify, x86 both pedal phases
changed Rz only. Steering span and button coverage insufficient in
both; initial neutral failed. No overall pass. Exact results recorded
in INPUT-MAPPING.md. New diagnostic adds bounded warmup, longer
capture windows and live feedback to separate manual coverage from
runtime discrepancies. No changed shipping code, no lowered thresholds.
Confirm actual control movements and inspect fresh output before
diagnosing architecture-specific defects. CI pending.

## 16. Guided input results

Hosted #123 passed 14/14 tests per architecture and disposable
installation. Local e73b999 guided captures confirm X steering,
Rz accelerator and Y brake, all independent and spanning 0..65535
on x64 and x86. D-pad coverage complete. Cumulative 20/21 buttons
per architecture; only index 11 unseen. Owner reports one known
nonworking button but has not identified it. Horn missed in the
latest x64 run due to late press, observed previously. x86 final
neutral saw button 6, so both strict overall results remain false.
Do not classify the button as a driver defect or known hardware
fault without clarification; retain criteria. Current x64 broker
session verified clean with zero constants; obtain latest x86 log.
This is evidence for the installed Alpha 2 input path, not physical
FFB or the uninstalled review provider. No code change in this
evidence update. Next: resolve remaining button observations and
review production integration and physical test gates.

## 17. First activation safety review

Hosted #124 (50139566756) passed 14/14 CTest targets per architecture
and disposable installation lifecycle. Guided physical results recorded
in 8be50a9; full knob/neutral qualification and current x86 broker log
still open. Review of the idle scheduler finds useful directional
cycle reduction, but physical effect/production validation gates remain
open under AGENTS.md; keep the idle, fast-start, precise tick, deadline
tick, dedup and overlapped HID experiments isolated for now.

Found a first-force deadline gap: the existing RunClient guard checked
only previously active leases. New fresh dispatch budget on an idle
activation covers lock acquisition and post-dispatch check before
success ACK/renewal. Test the real RunClient with inert device and
delayed first constant/condition; verify cleanup and unread queued
messages, plus expired predispatch and ordinary activation after
long idle. No physical or local Windows test in browser session.
CI pending; synchronous HID and physical stopping are not bounded.
No installation, merge, or release.

## 18. Tray control IPC hardening

Hosted #125 passed 14/14 CTest targets per architecture and disposable
installation. Review of blocked HID confirms the lab cancellation
drain is not a hard completion bound. Leave shipping HID transport
and optimization experiments unchanged. Found unbounded synchronous
tray control exchanges; reuse sequential overlapped pipe helper and
disconnect on timeout or framing uncertainty. Budgets: 1 s status,
2 s ordinary commands, 15 s explicit lab native initialization.
No new retries or launch path. Existing gate blocks automation on
failure; no claim that timeout stops the motor or broker command.
Private-pipe tests verify exact request, valid busy deferral, stop ACK,
short/incorrect reply, missing status/stop response and no reconnect.
Win32 release build list updated. CI pending; no installation or
physical test in this browser session.

## 19. Alpha 3 reference and Alpha 4 development

PR #39 on 67e1324 remains a draft. Hosted #126 passed. The owner
reports Alpha 3 RC installed and backed up, superseding older local
Alpha 2 references. Preserve that installation and the separate Alpha 2
rollback package. Button 11 has a known physical defect. Initial and
neutral readings require separate review. No physical force qualification
or complete rollback is established.

On review/alpha4-failsafe, MSVC 2022 Release with SDK 10.0.26100.0,
local CMake builds in ffb-driver/build-x64 and build-x86 passed 16/16
each. Run ctest --test-dir <build> -C Release --output-on-failure.
The sandbox returned Win32 2 on private WaitNamedPipe. Both broker-session
and control-client tests passed outside that restriction per architecture.
Both provider DLLs passed COM activation/unload on both architectures.
The new unpackaged rehearsal self-test covers seven private-pipe cases.
Only the self-test has run. See FFB-QUALIFICATION.md before any further
hardware work. No powered path, installation or physical test.

## 20. Setup preview

On review/alpha4-setup above b73245e, the separate WPF installer uses
the existing ownership/preflight scripts. See SETUP.md. Local .NET 10
Release build passed. With a synthetic payload, the single-file
--self-test and --verify succeeded and a modified x86 payload was
rejected. PowerShell 7 InstallPreflight.Tests.ps1 (12), UninstallOwnership.Tests.ps1
(10) and SetupRecovery.Tests.ps1 passed using temporary fixtures.
Windows PowerShell refused the fixture script under its execution policy.
No policy changes. No local UI, elevation, installation or registry tests.
The hosted-only lifecycle extension and real release packaging await CI.
Do not promote this preview on the strength of the synthetic checks.

## 21. Diagnostics, profile integrity and package checks

On review/alpha4-diagnostics above 31a27e2, the x64 active comparison
found no compelling scheduling improvement (PERFORMANCE.md). The five
targeted provider, raw statistics, input policy and report cache CTests
passed on both architectures. Dotnet Release build of the editor and
dotnet run --project ffb-driver/tests/ProfileChecks -c Release passed.
No live preview, hardware or game test was performed. The explicit
agent start in the editor is intentional. See CHANGELOG.md.

Build-Release.ps1 -Version 0.1.0-alpha.4.review2 -BuildSetup -SkipTests
was used only for local packaging after separate regressions, keeping
registry and installation tests off the reference PC. ZIP verification
and setup self-checks passed. A first attempt lacked NuGet audit access.
After a cached NU1900 warning, fresh audited restores with warnings as
errors passed for editor, setup and ProfileChecks. Synthetic checks
rejected a bad ZIP checksum and an extra traversal entry. Only the new
diagnostics branch is approved for hosted CI. Preserve draft #39.

## Current scope decision — 2026-12-18

Kevin explicitly removed version rollback, automatic version snapshots and general recovery frameworks from the personal-use installer scope. This supersedes earlier installer roadmap requirements, not historical test evidence or hardware safety gates. Keep existing backups untouched. Finish graphical install, upgrade, repair and uninstall, Windows Installed Apps registration, ownership/integrity checks, profile retention and clear failure logs. Remove rollback UI, implementation and dedicated tests together; retain lifecycle regression coverage. Prioritize physical FFB, actual games and measured performance after installer validation. Build #129 (cde8208) passed hosted Windows CI; live installation and physical FFB remain unverified.

## Local candidate verification (2026-12-19)

Windows, VS 2022 MSVC 14.44, CMake 4.5.1, .NET SDK 10.0.405.
Use cmake --build ffb-driver/build-{x64,x86} --config Release --parallel 1
(per architecture, x86 generator Win32). Parallel sandbox nodes stalled.
CTest Release passed 16/16 on each architecture including the corrected
early-disconnect fixture (x64 control-client repeated three times).
COM smoke passed on production and timing DLLs without hardware modes.
ProfileChecks and 138 fixture checks passed. Local DISM inventory required
elevation. Reserve DISM, scratch registry and full lifecycle for hosted CI.
The setup self-test covers UI state transitions without system changes.
After NU1900, fresh audited restores with warnings as errors succeeded.
Build-Release.ps1 -Version 0.1.1-rc.1 -BuildSetup -SkipTests packaged the
separately tested binaries. Embedded checks, archive verification and
sidecars passed. See PERFORMANCE.md for private-pipe measurements.
Authorization extends to this review branch and hosted CI only.

## Profile preservation and rc.2 (2026-12-19)

Hosted build #136 at 0bfe6cf passed both 16-test suites, archive checks,
legacy five-file upgrade, repair, Installed Apps metadata and launcher
preview under Windows PowerShell, removal and both profile sentinels.
The worker tests exclude interactive UAC and visible Settings integration.
A local inert WPF progress check used fixed JSON with no maintenance.
Read-only verification found an intact 0.1.0-ci installation.

Follow-up review found that agent startup could move a profile after a
transient read failure and overwrite it if quarantine failed. Removed
agent writes. Invalid startup data blocks automatic launch, failed updates
retain the previous in-memory document. Both readers enforce the 1 MiB
limit and unique IDs. MSVC Release builds of DfgtAgent and
DfgtAgentProfileTests and ctest -R agent-profile passed x64 and x86.
Editor Release and dotnet run --project ffb-driver/tests/ProfileChecks
-c Release passed. Repeated the packaging command above with 0.1.1-rc.2.
Setup verification and ZIP verification passed. This supersedes rc.1.
Do not install an earlier candidate or assume physical qualification.

Hosted build #137 at 2716898 passed 17 native tests per architecture,
package verification and the disposable Windows lifecycle. On Kevin's
Windows 11 PC, graphical upgrade from 0.1.0-ci, same-version repair,
Installed Apps removal and fresh 0.1.1-rc.2 installation succeeded.
USB and motor power remained disconnected. Installed hashes, Windows
version, x86/x64 COM, OEM registration and autostart matched expectations.
The profiles.json hash remained constant. The old broker survived agent
exit, so the owner approved temporarily removing the verified autostart
value and signed out. The new installer restored that value. A subsequent
agent start with the wheel absent launched its own broker. Tray Exit
closed both processes, verified independently. The owner observed Setup
immediately showing Repair after installation. The setup follow-up
provides a completion view. Local 0.1.1-rc.3 setup self-tests, embedded
payload validation, archive checks and ProfileChecks passed. The native
runtime hashes match rc.2. The rebuilt WPF editor executable has a new
hash with unchanged editor source. Local maintenance acceptance applies
to the installed rc.2. Both original upgrade registry exports remain.
