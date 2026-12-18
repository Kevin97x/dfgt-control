# Broker fail-safe validation (draft)

## Scope and evidence

The isolated no-force watchdog endpoint must remain separate from any powered test. In the reference-wheel run at develop commit 9e3ee18, client disconnect (Win32 109) and lease expiration (1460) both logged successful stop/range cleanup. The expiry probe reported 390 ms from acknowledgement until pipe closure; this is not a measurement of motor torque or a hard timing bound. The configured renewable lease is 350 ms.

This change addresses failed force/stop requests and close-result propagation. It does not establish a hardware safety guarantee. Do not connect motor power for these regression checks.

## Hardware-free acceptance checks

- Build the broker and run the existing CTest suite in Release. Repeat for supported build architectures.
- Repeat the isolated no-force disconnect/expiry probe; verify the separate endpoint, absence of force-producing reports, cleanup results, and reconnection behavior.
- Add a fake HID transport or an equivalent deterministic fault-injection seam before approving the new error paths. Inject failure for each stop report and confirm that all stop reports are attempted and the first failure is retained.
- Inject failed nonzero and zero constant commands, explicit StopAll, and failed Close (stop failure, range failure, both). Confirm a cleanup retry, original failure in the reply if the reply can be delivered, session closure, and no subsequent heartbeat or effect processed on that session.
- Inject pipe cancellation/response timeout during failure handling. Verify bounded response wait and no command replay.
- Check normal Open, Constant, StopAll, Heartbeat and Close on a successful fake transport; ensure IPC ABI and existing no-force watchdog behavior are unchanged.

The initial error-handling changes at 91a218d passed hosted Windows CI (build, existing tests, packaging and disposable installation lifecycle; run 49916501771) and a fresh local x64 Release build with all six existing CTest cases passing on 2026-12-17. These results do not cover the new fault paths.

The shared stop-sequence helper is now exercised by `stop-sequence-fault-injection`: 64 combinations of successful/failed sends, exact report order, all six attempts, first-failure preservation and a non-failing HRESULT case. Its sender is an in-memory test double, with no HID access. This test is wired into both x64 and Win32 CTest builds; all seven local x64 Release CTest cases passed at b94073c on 2026-12-17 (0.59 s total). Hosted Windows CI for b94073c also passed (run 50003162749).

The next revision adds `broker-session-fault-injection`, using the actual broker session loop on private named pipes with an inert fake HID device. Eleven scenarios cover constant/stop/close failures, cleanup error precedence, control-client range handling, duplicate Open while force is active, successful session closure, and queued commands left unread after failure. The test verifies the original HRESULT and cleanup counters. This revision also rejects duplicate Open so it cannot clear an active lease. At 759110b, the local x64 Release build and all eight CTest cases passed on 2026-12-17 (0.59 s total); hosted Windows CI passed (run 50003736301).

The next revision adds a broker-process-wide sticky fault latch, protected by the same device mutex as FFB and control operations. Output faults, cleanup faults and EmergencyStop latch the first failure (a successful emergency stop records ERROR_OPERATION_ABORTED). Subsequent Open, force, range, heartbeat, attach, profile and detach commands are rejected while latched; status and stop commands remain available. Range-lock maintenance is suppressed. A successful retry or status request does not clear the latch. Ordinary disconnect/lease expiry with successful cleanup does not latch by itself. Two additional in-memory interlock scenarios extend the eleven session cases. The local x64 Release build at d37e323 passed all eight CTest cases on 2026-12-17 (0.77 s total). Hosted CI also passed (run 50004939288).

This is a process-lifetime interlock, not persistent across broker restart, and has no in-protocol reset. The following revision adds a one-shot agent startup policy. A broker may be launched only during initial startup, after ERROR_FILE_NOT_FOUND. Connection loss, reported fault, failed attach/profile and EmergencyStop block subsequent automatic launches and profile application for that agent process. Status is checked before initial attach and periodic profile reload. A failed EmergencyStop explicitly tells the user to disconnect motor power; acknowledgement is not proof of physical stop. `agent-broker-safety-gate` exercises the policy without starting processes or opening HID. At a2716f3, the local x64 Release build and all nine CTest cases passed on 2026-12-17 (0.34 s total); hosted Windows CI passed (run 50005461930).

This policy does not persist across agent restart, UI relaunch, or direct broker launch. The next revision adds two actual private-pipe reconnect scenarios sharing one fake broker state: normal Close allows a new session, while a failed output leaves subsequent Open/Constant/Heartbeat rejected and stop requests available. At 1095912, the local x64 Release build and all nine CTest cases passed on 2026-12-17 (0.58 s total), including both reconnect scenarios. Hosted Windows CI passed (run 50006387134). Actual agent integration, explicit recovery, concurrent interleavings and failure-response cancellation still require validation. Keep motor power disconnected.

## Cross-process recovery design (prototype, not integrated)

A process-local fault flag is insufficient after unexpected termination. Before any potentially energizing operation, a future implementation should durably record an armed/uncertain state, fail closed if that record cannot be stored or read, and prevent automatic reactivation when a prior run left it set. Recovery should require explicit user action with motor power disconnected, a verified safe baseline, and an exclusive broker owner. A successful USB write is not evidence that the physical motor is stopped. Do not clear the record automatically after a crash, agent relaunch or successful IPC acknowledgement. Test crash-before-write, crash-after-write, corrupt/missing storage, concurrent launchers and recovery failure with an inert transport first. The isolated `DurableSafetyRecord` prototype now consumes an explicitly provisioned clean record, opens it exclusively, rejects missing/malformed/read-only or already armed storage, and writes and flushes an armed record before returning success. It deliberately has no reset/provisioning API. The new hardware-free `durable-safety-record` test uses temporary fixtures, a competing handle and a child process that exits without running the record destructor. It does not launch a broker or touch installed state. Both x64 and Win32 CTest builds include it. Hosted Windows CI passed at 29bde41 (run 50007043945); no additional local build was requested.

The prototype is not wired into the production broker, agent or installer. It assumes a trusted local path and filesystem; directory identity, ACLs, canonicalization, cross-user ownership, write/flush failure injection, power-loss behavior and explicit recovery remain to be designed and tested. An exclusive file handle does not stop a motor, and a flushed marker is not a hardware safety guarantee. Do not treat this prototype as an implemented production safeguard.

## Final-review fixes and HID transport boundary

The next revision bundles three concrete review findings: a successful short HID write now returns an explicit failure instead of relying on stale GetLastError; device close drains canceled input I/O before releasing its buffers/event; and Spring input is clamped before signed arithmetic. Both no-force diagnostic modes now enforce a final exact report allowlist at the HID output boundary (six stop/disable reports and range 900 only); range-lock maintenance cannot create force in these modes. The no-force mode restriction is intentional, including when a control client is connected. Existing tests now include report allowlist, short-write status and extreme Spring input cases. Hosted Windows CI passed at 42617e2 (run 50008280329). Input cancellation drain may still wait for the HID driver; this does not establish a hard time bound. No production transport selection or force magnitude was changed.

The next HID transport milestone should compare overlapped WriteFile with the existing HidD_SetOutputReport path on the reference device, with motor power disconnected first. A timeout must not replay an uncertain write through a second transport. Keep buffers alive until cancellation completes and measure actual cancellation latency; Windows cancellation is not a hardware safety guarantee. See [Microsoft HID output guidance](https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/sending-hid-reports) and [CancelIoEx](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-cancelioex).

## Experimental overlapped HID output (no-force only)

The `--diagnostics-watchdog-overlapped` broker argument selects overlapped WriteFile only on the existing isolated watchdog-test pipe, with no control endpoint and the exact no-force report allowlist. It requires an eight-byte output report descriptor and keeps the existing native VID/PID check. Each request uses a reusable event and a 100 ms cancellation-request deadline. Late completion is a failure, even if cancellation loses a race. No fallback or replay through another transport occurs; the existing stop-sequence cleanup remains separate. The implementation drains cancellation before releasing the I/O buffer; the driver can delay that drain or submission, so this is not a guaranteed wall-clock bound or physical stop. No production transport default is changed.

The new `overlapped-hid-output-smoke` CTest exercises actual overlapped output through a private named pipe: argument validation, exact bytes, event reuse and disconnected peer failure. It does not test HID compatibility or the cancellation path with a stalled HID driver. Those require further tests. Both build architectures include this test; hosted Windows CI passed at 3d334ce (run 50009478670), including build/package and disposable installation lifecycle. A local x64 Release build also succeeded. For hardware comparison, use the existing WatchdogProbe disconnect/expiry scenarios with motor power disconnected and all installed agent/broker/game processes stopped. Compare only IPC/USB results and elapsed times, not torque or hard timing bounds. Do not enable this mode for gameplay.

### Reference-wheel no-force A/B evidence (2026-12-17)

Local revision: 3d334ce; native HID VID 046D / PID C29A. Both isolated broker modes successfully opened the physical reference wheel, acknowledged StopAll and the simulated lease, and closed the pipe on disconnect (109) or lease expiry (1460). All stop and range results were S_OK (0); the expiry probes reported Win32 233 and closedByBroker=true. Motor power was instructed to remain disconnected; the logs prove simulated force mode, not physical torque or power state.

| Metric (GetTickCount64, ms) | Synchronous | Overlapped WriteFile |
| --- | ---: | ---: |
| Disconnect: acknowledgement to cleanup start | 0 | 16 |
| Disconnect: cleanup start to end | 31 | 16 |
| Disconnect: acknowledgement to cleanup end | 31 | 32 |
| Expiry: acknowledgement to cleanup start | 359 | 359 |
| Expiry: cleanup start to end | 16 | 16 |
| Expiry: acknowledgement to cleanup end / probe closure | 375 | 375 |

Each transport had one run per scenario. Tick resolution, scheduling and batching make these observations unsuitable for a performance claim. The 350 ms lease and 100 ms experimental cancellation-request deadline are distinct. No output timeout occurred in these runs; physical force, actual HID cancellation and hard timing guarantees remain unverified.

The next revision extends the existing overlapped-output test with a private named pipe that is not drained, bounded filling attempts, actual pending-write cancellation (ERROR_OPERATION_ABORTED), and reuse of the event on a fresh session after the canceled operation drains. It checks the original timeout result rather than treating late completion as success. Optional per-attempt evidence distinguishes cancellation from an ordinary late write. This tests Windows pipe I/O, not cancellation behavior in a HID driver. No transport default or production force behavior changes. CI run 50011895185 (#104) compiled successfully but failed `overlapped-hid-output-smoke` (10/11 tests passed). The generic backpressure failure did not identify the failing stage. The following test-only revision tears down the old pipe and creates a distinct fresh server for event reuse, avoiding assumptions about reconnecting a disconnected server handle. Each stage now reports its error or mismatch; the pending-write timeout and ERROR_OPERATION_ABORTED assertions are retained. Hosted CI #105 (50012632566) passed 11/11 x64 and 11/11 x86 tests, including the strict backpressure cancellation test. This validates the revised test path; the exact original failure stage was not logged.

## Remaining safety gates before powered validation

- HID output calls currently use synchronous APIs. A renewable lease cannot interrupt a blocked HID call. Design and test bounded, cancellable I/O and distinguish request completion from verified physical stop.
- Validate the new process-wide latch, including actual reconnect and control/FFB concurrency. It is not persistent across process restart. Design explicit safe recovery and prevent automatic agent restart from silently rearming an unsafe device.
- Review graceful shutdown separately from abrupt process termination. A watchdog inside a terminated broker cannot execute; do not assume closing a HID handle stops motor torque.
- Design an explicit, isolated, one-shot powered lab test with an independently enforced absolute deadline, fixed conservative force limit, no range-lock/condition effects or control endpoint, explicit recovery and an independent physical power cutoff.
- Only proceed with the wheel secured, its sweep unobstructed, and a readily accessible power disconnect. Do not hold the wheel or place hands within its travel during fault tests. Never rely on the software under test as the sole emergency stop.
- Record actual motor behavior separately from USB/IPC acknowledgement and cleanup timestamps. A successful HRESULT is not evidence that torque reached zero.

No powered test is authorized by this document. Do not merge or deploy this draft until code review and hardware-free regression checks are complete.

## Native-mode lab verification (separate from powered testing)

The reference compatibility profile is now shared with offline tests: exact VID 046D / PID C294 / revision 1322, desktop joystick, eight-byte input/output reports, no feature reports, one output value capability with report ID zero, and a plain HID instance. The existing opt-in NativeModeProbe adds read-only `--discover` output and verification after the two existing switch reports. It requires a unique candidate and an obtainable physical USB location (via the USB ancestor's DEVPKEY_Device_LocationPaths); it rechecks the target set before writing, releases the old handle, and polls fresh enumeration for the sole reference C29A at the same location. No retry or attach is performed. A second write with uncertain completion still returns failure even if native identity is subsequently observed. Already native reference wheels cause zero writes. Unknown or ambiguous candidates are refused. The location check correlates a USB port, not cryptographic device identity; other wheels must remain disconnected during lab verification. The five-second enumeration window is not a hard bound on Windows enumeration calls. This is still a lab tool, not agent/installer automation. Hosted CI #106 (50014006439) passed 11/11 x64 and 11/11 x86 tests. Local x64 NativeModeProbe build passed. On 2026-12-17 the reference wheel was detected twice (USB remained connected, as subsequently clarified): 046D:C29A REV_1322, referenceNative=yes, referenceSwitch=no, one collection, identical USB location, zero output reports attempted. In those initial observations no PID transition was exercised. A subsequent genuine USB reconnect produced C294, and the explicit switch at f3cbb84 successfully verified C29A REV_1322 at the same USB location (USB(1)); both reports were confirmed. Read-only discovery afterward reported C29A and zero output reports.

Microsoft references: [device location paths](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/devpkey-device-locationpaths), [device relations](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/retrieving-device-relations).

## Shared discovery and agent first attachment

The next revision extracts the lab probe's read-only enumeration into a shared module, used by the agent as well. A pure discovery policy rejects ambiguous or invalid collections, distinguishes the reference compatibility candidate from native-ready hardware, and retains support for other native C29A firmware revisions with valid joystick/gamepad/multi-axis report shape. The agent reports the discovery state in its tray tooltip and waits for first attachment on its existing maintenance timer; it does not apply profiles before successful attachment. Once attached, broker-reported disconnect blocks automation rather than automatically rearming. Discovery does not perform native-mode writes. The existing lab switch is still explicit; the normal agent does not perform it. The startup/first-attachment integration requires real Windows validation; CI exercises the shared no-wheel enumeration and nine new policy checks, not an actual connected-device agent session. No installer, IPC ABI, HID transport default or force algorithm changes. Hosted CI #107 passed 11/11 x64 and 11/11 x86. Local agent/broker compilation and initial native attach/profile acknowledgements passed. A later run with USB disconnected showed the disconnected tray state and only successful GetStatus polls. Connecting USB returned the reference C294 profile; the tray correctly reported compatibility mode and did not attach or apply a profile. External motor power remained disconnected. Delayed native attachment itself is not yet demonstrated.

## Opt-in agent native-mode transition

The next revision shares the transition implementation between the probe and agent. The explicit `DfgtAgent.exe --lab-native-switch` option requires an already running idle broker and consumes at most one switch attempt per agent process. It checks the reference C294 profile and USB location before writing, performs the same two reports via the experimental overlapped writer (2000 ms cancellation-request deadline), releases the old handle, and verifies the sole reference C29A at the same location. Unconfirmed writes or failed verification block agent automation; there is no retry or fallback. A final fresh discovery and broker-status check precede ordinary attachment/profile handling. Normal startup does not switch automatically. The agent's one-shot gate tests cover opt-in, readiness, idle requirement and repeated attempt rejection. No new IPC commands, default output transport or installer changes. Hosted CI #108 (50017821004) passed 11/11 x64 and 11/11 x86, including installation lifecycle. On 2026-12-17 the local x64 build and opt-in agent test with the no-force broker showed 17 successful GetStatus requests, AttachDevice and ApplyProfile at sequences 18/19 (S_OK), and nine further successful status polls. Final read-only discovery: one native 046D:C29A REV_1322 at USB(2), zero output reports from discovery. Delayed native attachment is demonstrated in the reported test sequence; the trace does not independently record the initial C294 PID or the two transition writes in this run. Earlier explicit switch validation at f3cbb84 remains separate. Keep motor power disconnected and games/other wheel utilities closed; this lab flag does not enforce exclusive ownership against external processes or a hard timing bound. The lab transition runs on the agent thread and can delay UI handling. Production auto-switch needs further integration review, including serialization with the broker and recovery after process restart.

## Idle HID health monitoring and control transfer handling

A broker handle may stay open after USB removal. The next revision checks the pending input operation during existing GetStatus polling when a device is attached and no FFB client is active. The check suppresses range-lock force output, retains the first failure in the process-wide latch, attempts StopAll once, and exposes the fault through the normal status response. The handle is deliberately not treated as proof of device presence or closed/reopened automatically; the existing agent blocks automation on Faulted. Active FFB maintenance is unchanged. The new fake-device scenario covers disconnected, ready, active-game, failed-input, failed-stop and subsequent blocked requests. A pending read is not proof of device health, so actual USB removal detection and latency still require physical validation. This is not an independent hardware watchdog. The control client also rejects short successful writes/reads explicitly instead of reading stale GetLastError values. No additional polling timer, IPC ABI, default transport, installer or normal native-switch policy changes. CI #109 (50022695286) passed 11/11 x64 and 11/11 x86. Local x64 build and no-force USB removal test: native C29A attached, profile acknowledged, tray blocked after USB loss. Reconnected hardware independently reported C294 REV_1322 while the agent remained blocked. Console includes a broker restart, so continuous broker-process latch persistence across reconnect is not independently established. No powered or active-game USB removal test.

## Broker-owned native initialization and deliberate idle reconnect

The agent no longer sends transition reports. Add control commands InitializeNative (7) and ParkWheel (8), keeping existing wire layouts, versions and command numbers intact; older brokers reject unknown commands, so the lab agent requires the matching broker build. The native command accepts the previously discovered compatibility path, rechecks a unique reference device/location, serializes the two reports, fresh native verification and opening under the broker device mutex, and consumes at most one attempt per broker process. It is still limited to an explicitly selected lab agent and a no-force broker; ordinary startup does not switch automatically. The device mutex serializes our own IPC operations, not unrelated software or physical USB changes; a stalled driver can still delay this operation. Existing broker/agent sticky faults are not cleared.

New tray actions permit a deliberate idle disconnect (ParkWheel closes the device with the existing stop/range cleanup and blocks FFB Open until successful explicit control attach) and reconnect. Active game sessions refuse park, and an unsuccessful close latches its error. The agent pauses discovery after successful park, then resumes only on explicit reconnect. A parked broker stays parked even if the agent exits; a subsequent agent startup may attach it via the existing normal control attach path. Faults or emergency stops show recovery instructions, not a reset. Repeated compatibility-mode transitions remain refused within the same lab broker/agent process. This is planned idle disconnect/reconnect, not recovery of a possibly energized or faulted wheel. New hardware-free fake-device tests exercise native opt-in refusal, busy refusal, one-shot attempts, fault persistence, park/attach and blocked game/profile requests. Added control diagnostics deviceState/lastResult/connected. No installer changes, default force transport or FFB ABI changes. CI #110 (50026723882) passed 11/11 x64 and 11/11 x86 including package and installation lifecycle. Local no-force test at 9108d98: read-only discovery before startup confirmed reference C294 REV_1322 at USB(2); InitializeNative (command 7) S_OK at sequence 3 with connected=1, ApplyProfile S_OK at 5. ParkWheel (8) S_OK at 24 with connected=0, status polls 25–32 stayed disconnected, AttachDevice and ApplyProfile S_OK at 33/34, polls 35–43 remained connected. All 43 results and lastResult values were zero. Broker-owned native transition and planned reconnect without restarting were demonstrated in this reported lab test; no physical force or active-game behavior measured.

## Game-facing DirectInput diagnostics

Add DfgtDirectInputInventory for x86 and x64. Explicit --inspect enumerates attached game controllers via DirectInput8Create/EnumDevices, requires one matching native VID/PID, checks DIPROP_VIDPID, capabilities, objects and advertised effect categories. It does not acquire the device or create, download or start effects, and does not modify registration. DirectInput itself may load the installed provider; keep motor power disconnected, games closed and a no-force broker running. The inventory describes the currently installed Windows registration/runtime, not an uninstalled provider DLL from the review tree; absence of advertised FFB is reported rather than silently assumed. Hosted --expect-no-wheel runs exercise runtime initialization and enumeration only. Existing COM smoke now fails if any of twelve NODOWNLOAD effect validations or two invalid-input rejections fail, and propagates cleanup failures in open-only/validate modes. CI also explicitly runs the hardware-free DLL ABI check on both architectures without a device path. No new diagnostic is packaged or automatically executed on a physical wheel. Hosted CI #111 (50029132631) passed 11/11 x64 and x86 tests, both runtime no-wheel checks, COM activation/unload and packaging/installation lifecycle. Local installed-runtime inventories returned identical native 046D:C29A, 3 axes, 21 buttons, 1 POV, 1 FFB actuator and 12 advertised effects (1 constant, 1 ramp, 5 periodic, 4 condition, 1 custom); broker logs showed two clean four-message sessions with no constant commands. Actual x86/x64 input polling, explicit NODOWNLOAD parameter checks, real game compatibility and physical effect delivery remain separate validation gates.

## Isolated no-force timing experiment

Record the December 17 Raw Input and synthetic IPC measurements in PERFORMANCE.md. Add a separate no-force timing endpoint and unpackaged provider variant compiled against that endpoint only. Use existing restricted watchdog commands and output allowlist; no control server or automatic native switch. Add bounded COM StartEffect/StopEffect call sampling using a finite logical constant effect, and tag broker timing summaries as suppressed. Hosted tests cover both DLL ABI checks and fake-device no-force session behavior. No powered test, production output transport or effect arithmetic change. See PERFORMANCE.md for restrictions and measurement boundaries. CI pending.

## Stop-path measurement and isolated transport comparison

CI #112 (50032099601) passed 11/11 x64/x86 tests, both regular/lab DLL
ABI checks and packaging/install lifecycle. Local e077d78 x86/x64
timing capture passed 30/30 start and stop samples each, 33 logical
constants and 69 StopAll commands per broker session, no dropped
samples and successful unload. See PERFORMANCE.md for exact timing.
Add paired stop-command distributions and isolated overlapped A/B
timing mode; reuse the NODOWNLOAD validation helper in both probes.
No stop-report reductions, default transport changes or physical
force tests. Fake session verifies separate stop and force timing
counts; CI and physical A/B validation pending.

## Overlapped transport result and lab-only fast start

Local 704f05f synchronous and overlapped x64 runs both passed; exact
results in PERFORMANCE.md. StopAll mean 17.9448 versus 11.9491 ms,
all 69 stop commands retained, all 12 effect parameter checks and
both invalid rejections passed. Initial duplicate broker launch was
confirmed by user and corrected. Readiness now follows pipe creation.
Add lab-only single-use fast-start gate after a successful idle
StopEffect, narrowly scoped to the benchmark constant effect; all
explicit stops and cleanup unchanged. Policy regression checks and
physical no-force A/B comparison required; normal provider, broker
force transport and effect scheduling unchanged. CI pending.

## Fast-start result and idle timer experiment

Local 8fcc759 x64 no-force A/B passed: 12.026357 to 0.029663 ms mean
StartEffect, 11.973247 to 11.970200 ms mean StopEffect, 69 to 37
StopAll, 33 logical constants both, 12 valid effect sets and two
invalid rejections, no dropped samples. Warmup excludes first slow
start. CI #114 passed both architectures. See PERFORMANCE.md.

Add lab-only stop-token-aware idle wait, keeping active cadence and
all force/stop paths intact, plus a five-second process CPU/cycle
measurement and logical 250 ms expiration check. No ordinary
provider, broker, installer, watchdog or transport behavior change.
Pure policy tests check playing and cached outputs, physical no-force
worker timing and full concurrency regression still pending.

## Provider session and idle worker regression (2026-12-17)

Local review based on 19a8c3e. Hosted builds 115 and 116 passed
11/11 per architecture and hosted lifecycle checks before these edits.
The new private-pipe test reproduced a masked Close failure and automatic
resubmission of a failed constant on the original provider logic.

Provider changes serialize external identity checks with effect state,
reject duplicate initialization, clear both output caches on stop and
bound deadline conversion to the steady clock. Lease activity changes
under the transport lock. The first failed exchange blocks further
force commands in that session. Failed force/heartbeat exchanges trigger
best-effort stop cleanup. End attempts StopAll and Close and reports
the first failure. This does not persist across sessions or replace the
broker fault latch. Synchronous pipe calls still have no hard deadline.

The new test compiles the provider with a preconnected process-specific
message pipe. It cannot reach a broker or HID endpoint. Both scheduler
modes exercise finite expiry, delayed spring, overlapping constants,
updates, gain, pause, actuator commands, reset, periodic cache cleanup,
large duration products, heartbeat, shutdown and transport failures.
Timing tests use real threads and bounded observation, not exhaustive
interleaving coverage. See PERFORMANCE.md for toolchain and device data.

From the review root, for each of x64 and x86 with the existing VS 2022
build folders, ran the following PowerShell sequence (x64 shown).

```powershell
$d = 'ffb-driver/build-x64'
cmake -S ffb-driver -B $d
cmake --build $d --config Release -- /nr:false /v:quiet
ctest --test-dir $d -C Release --repeat until-fail:3 --timeout 30 --output-on-failure
foreach ($dll in 'DfgtDirectInputFfb','DfgtDirectInputFfbTimingLab') {
    & "$d/Release/DfgtFfbComSmoke.exe" (Resolve-Path "$d/Release/$dll.dll").Path
}
```

All 12 targets passed three times per architecture and all four DLL
activation/unload checks passed without device arguments. An initial
parallel build stalled and was stopped. Serial builds completed.
Ran the corresponding ffb-driver/tests/*.Tests.ps1 scripts individually.
VerifyHvciStack, LegacyMigrationInventory, LegacyRemovalEvidence,
LegacyBackupVerification (after retry with CIM access), UninstallOwnership,
InstallPreflight, LegacyBusDiagnostics and LegacyRecoveryPlan passed.
LegacyPackageExport stopped at the live DISM inventory with insufficient
privileges even outside the sandbox. LegacyRegistryScope and
LegacyRegistryRehearsal write scratch keys and were left for hosted CI.
No local installer, full release packaging or powered validation.

## Mixed effect ownership and session transitions (2026-12-17)

Base 8a1e3d1. A private endpoint first reproduced the original failure
with an infinite spring still playing after a finite constant reached
zero, no replacement spring and no subsequent heartbeat. The expanded
test failed before the provider fix. The final regression uses actual
provider calls, a private message pipe and the real broker ProcessMessage
dispatcher with an inert device. Separate broker tests exercise RunClient,
including disconnect and unread queued messages after a failed condition.

- Verified spring, damper and friction together after constant expiry,
  restored lease and heartbeats, periodic expiry, zero and combined gain,
  shared damper/inertia ownership, parameter update priority, delayed
  takeover, expiry fallback, destruction and solo playback.
- Repeated custom waveform transitions through zero with a requested
  12 ms acknowledgement delay, a competing gain update and at least five
  zero crossings per mode. Verified one spring restoration per acknowledged
  zero plus the expected explicit renders, continued lease and final cleanup.
- Checked shortened lifetime, zero duration with infinite iterations,
  pause/continue, disabled delayed output, reset and explicit cleanup.
  A failed zero acknowledgement must not restore conditions. A failed
  restore triggers cleanup and retains the original error.
- Checked lease timeout after restoration, busy profile deferral, actual
  profile write failure, detach revocation, idle range maintenance and
  blocked commands after failed condition I/O.
- Exercised the opt-in lab fast start after one acknowledged stop and
  verified mixed playback retains the full stop. No production shortcut.

Repeated the Release command sequence above on Windows 11 build 26300,
MSVC 19.44.35230, Windows SDK 10.0.26100.0 and CMake 4.4.4. All 12 CTest
targets passed three times on x64 and x86. Both provider DLLs passed COM
activation and unload on each architecture. No device arguments, physical
HID operations, installed runtime changes or registry tests. The command
test does not exercise USB, real foreground switching or physical timing.
See PERFORMANCE.md for the separate idle captures. CI pending.

## Active scheduling, range and synchronous HID review (2026-12-17)

Local review on bd259f4. See PERFORMANCE.md for toolchain, source blobs
and measurements. Repeated the Release CMake, CTest and no-device COM
commands from the provider session section. All 12 targets passed three
times each on x64 and x86, with four successful DLL activation/unload
checks. Hosted CI and packaging for these changes remain pending.

- The provider checks a continuously changing ramp for heartbeat flooding,
  continued lease traffic and silence after a confirmed stop. Tests also
  exercise full custom-effect capacity, sample ownership, the invalid
  final sample, oversize rejection and no-download validation.
- The broker session test covers sequential request/response reuse
  (128 exchanges in CTest). A pending read after a completed write must
  cancel and drain cleanly. The existing completion-race tests still run.
- Thirteen steering checks cover degree and axis bounds, both edges,
  hysteresis, opposite-edge jumps, delayed restoration, saturation,
  zero and latest base, stop clearing and 900-degree release. Broker
  callbacks verify idle, leased, expired and stopped polling. Direction,
  physical range, force and timing require separate validation.
- Injected unsupported-function errors permit one synchronous alternate.
  Ambiguous errors cannot silently replay the report. Range and profile
  requests rejected before output remain separate from identical error
  codes returned by a device after validation. The latter latch.
  A device requiring a different fallback code may now refuse output.
  Investigate that device before changing the error policy.

After explicit owner confirmation of disconnected external motor power,
clear travel, closed games and clients and no other broker, local process
checks were clear. From build-x64/Release, `DfgtNativeModeProbe.exe --discover`
reported one native 046D:C29A REV_1322 with zero output attempts. Started
one `DfgtFfbBroker.exe --timing-no-force` (synchronous), verified ready,
suppression and no control endpoint. Ran `DfgtFfbTimingProbe.exe` with
`--scheduler-baseline` then `--scheduler-idle`, waiting for both summaries
and ready between sessions. Both probes exited successfully, validated
12 parameter sets, rejected both invalid cases and unloaded cleanly.
Each sent two logical constants (one nonzero 500), four explicit stops
and three heartbeats. No samples dropped. Real stop and range cleanup
were allowed. The waiting lab broker was terminated by its process handle
after the last ready event and exit was verified. The summaries identify
synchronous transport but do not distinguish individual Windows APIs.
There was no USB switch, powered output, game test or physical fault test.

### Pre-push review of 19a8c3e..53d0f5f

Recheck the active lease under the device mutex before dispatch. An expired
request must not renew the lease or submit force after waiting for the lock.
Stop and close remain available. Broker session tests cover expired traffic
and stop. The explicit Win32 release target list now builds the scheduler
test as well. A clean Win32 build with that list passed all 12 CTests.
Release x64 and Win32 each passed all 12 CTests and both local COM smoke
checks (no pulse). No additional hardware or installation was used.

### Status and scheduler follow-up

After 99398a9, MSVC 2022 Release x64 and Win32 passed 13/13 via
`ctest --test-dir ffb-driver/build-<arch> -C Release --timeout 30 --output-on-failure`.
Both DLLs passed COM activation and unload per architecture without pulse.
The explicit Build-Release Win32 target list also passed 13/13.
The inert endpoint held a nonzero timer response until both status reads
returned, then covered accepted and rejected replies and cleanup. No
wheel, installation, registry or system timing changes were involved.

## Provider transaction timeout and status consistency

At ac267c7, hosted #117 (50052194007) passed 13/13 x64 and x86 tests,
four COM activation/unload checks, and disposable installation lifecycle.
Independent review found GetForceFeedbackState did not propagate the
latched transport error and synchronous provider IPC could wait
indefinitely. Add identical error propagation to both status APIs,
overlapped sequential transactions with shared deadlines, and disconnect
on transport/protocol ambiguity (no replay, broker cleanup remains).
Extend both provider test configurations with missing constant ACK,
wrong sequence, short reply and missing Close ACK cases. Verify first
failure, disconnect, no new frames or rearm, and status error agreement.
Retain existing well-framed rejected-ACK cleanup tests. Fake server
dispatches actual broker command logic but does not model physical
torque or full stalled HID behavior. Time bounds are test guardrails,
not an OS real-time guarantee. CI pending; no local or powered test
performed for this revision.

## Deadline-based scheduler comparison

Hosted #118 passed 13/13 targets per architecture and disposable
installation lifecycle. Add a test-only deadline cadence using the
normal condition-variable wait, with deterministic skip/phase arithmetic
checks and the full existing provider integration scenarios in a fourth
configuration. Two paired hosted active benchmarks per mode use only
the inert device and normal restart logic. No production timer or HID
changes. No physical or performance claim before validation. CI pending.

## First activation dispatch deadline follow-up

Inspection at 8be50a9 found that the post-dispatch expiry guard applied
only if force was active before the request. The first activation
could therefore finish after the lease interval and then receive a
full new lease. Start a fresh 350 ms dispatch budget after reading
an activation request while idle. Enforce it under the device lock
and before ACK/renewal, preserve existing active deadline and
unconditional stop path. Expired activation terminates the session
with stop/range cleanup and no queued follow-up dispatch. A late
success receives no success ACK. Tests cover predispatch refusal,
periodic-only constant, slow first constant and spring, and successful
activation after idle exceeding the previous lease. The fake device
does not measure physical output. Synchronous HID remains a known
blocking limitation; no hard physical stop-time claim. CI pending.

## Tray control transaction timeout

Hosted #125 (50141880252) passed 14/14 tests per architecture and
disposable installation lifecycle, including the first activation
deadline scenarios. Review found the existing lab HID writer drains
cancellation synchronously and cannot guarantee completion or torque
cessation. Do not promote it yet. The tray's synchronous IPC could
also hang behind a stalled broker. Reuse overlapped pipe exchanges
for ControlClient with one budget across both frames, disconnect on
transport/framing ambiguity, no automatic replay/reconnect. Keep
the existing safety gate and valid busy deferral. Native transition
uses a longer budget to account for its bounded verification loop.
New tests use the actual client against private message pipes for
valid status/busy/stop, short/wrong-sequence reply, missing status
and missing stop ACK. No HID or real broker involved. CI pending.
A client timeout does not cancel a broker-side command or establish
physical stop. Control server and synchronous HID remain separate
limitations.

## Control shutdown and one-shot rehearsal after 67e1324

Hosted #126 (50143727641) passed 15/15 tests per architecture, packaging
and both disposable lifecycle checks. This closes the pending CI note for
tray IPC. The server still had synchronous connect/read/write and could
outlive the security descriptor when creation of the FFB pipe failed.
The development branch uses an event signalled by the stop token, drains
cancelled pipe operations and joins before freeing security data. Idle
connections have no polling timeout. A blocked response gets 1 second.
This does not cancel already dispatched commands or synchronous HID.
See [qualification and recovery](FFB-QUALIFICATION.md).
