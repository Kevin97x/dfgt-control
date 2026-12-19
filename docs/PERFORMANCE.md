# Latency and performance engineering

Lower latency than Logitech Gaming Software 5.10 is a hypothesis, not a
claim until measured. Preserve security, compatibility, effect fidelity and
fail-safe behavior while minimizing latency, jitter and resource usage.

## Baseline and metrics

- Record legacy and replacement measurements with the same physical wheel,
  USB port, Windows build, workload and power settings. Record differences in
  security configuration rather than disabling security for a benchmark.
- Separate input-to-application latency from force-feedback submission,
  broker queue/dispatch, USB output completion and physical motor response.
  A completed HID write does not prove that the motor has responded.
- Use QueryPerformanceCounter for software timing, with bounded opt-in
  sampling, no per-command disk writes, and measured instrumentation overhead.
- Report median, p95, p99, maximum, sample count, deadline misses, CPU and memory.
- Use repeatable hardware-free x86/x64 IPC tests and controlled physical tests.
  Never send motor commands automatically in hosted CI.

## Optimization backlog

- Replace broker PeekNamedPipe/Sleep(5) polling with bounded event-driven
  overlapped I/O. Preserve range-lock checks, lease expiration, cancellation,
  disconnect handling and stop-all behavior.
- Measure synchronous IPC and lock contention before changing request/response
  semantics. Preserve sequencing and acknowledgments; do not silently drop commands.
- Audit the 2 ms effect timer. Prefer deadline-driven scheduling where useful.
  Avoid global timer resolution changes and real-time priority by default.
- Compare HID output paths with measured completion and correctness. Hardware
  report interval and motor response are independent constraints.
- Preserve the 100 ms heartbeat and 350 ms lease semantics unless independent
  fail-safe tests justify changes. Test overload, disconnect, malformed messages,
  process failure and shutdown.

## Provisional engineering targets

Remove the deliberate 5 ms idle polling delay. Aim for p95 software-only
broker dispatch overhead below 1 ms on the reference PC, excluding USB and
physical motor response; this is a target, not a measured result.
Measure and publish comparable original and replacement distributions before
claiming a speedup. Maintain 900-degree support, effect fidelity, x86/x64
compatibility, Secure Boot and Memory Integrity. Do not disturb G HUB or
other devices. No hardware migration or main release is authorized by this plan.

## Order of work

1. Capture the original driver baseline before migration.
2. Implement opt-in software timing and a hardware-free IPC benchmark.
3. Replace polling and compare software distributions.
4. Validate effect scheduling, overload and fail-safe behavior.
5. Perform controlled physical comparison and report remaining limitations.

## First physical input baseline (read-only)

Build the standalone target from a trusted checkout:

```powershell
cmake -S ffb-driver -B ffb-driver/build-benchmark -A x64
cmake --build ffb-driver/build-benchmark --config Release --target DfgtRawInputBaseline
.\ffb-driver\build-benchmark\Release\DfgtRawInputBaseline.exe
```

With the original driver still installed, close games and other wheel test
programs, keep the same USB port and normal power/security settings, and
gently move the wheel left and right for the 20-second capture. Repeat three
times using comparable movement. The tool registers a shared Raw Input
subscription in its own process, filters a single native 046D:C29A generic
desktop joystick/gamepad/multi-axis collection, and never opens a HID output
handle or acquires DirectInput. No motor commands or persistent changes.
If the collection is absent or ambiguous, or capture is invalid, stop and
report the error; do not change drivers or security settings to get a result.

The JSON reports application-visible Raw Input message intervals and report
counts (including batching) and this diagnostic process's CPU time. It does
not measure USB bus polling, DirectInput game latency, driver-wide CPU cost,
or physical input/motor latency. Message intervals include Windows delivery
and scheduling jitter; multiple reports may share one message. No device
instance IDs or raw button/axis values are recorded. The self-test covers
percentile calculations only; CI never runs physical capture.

## Provisional legacy reference capture

Physical validation of the read-only x64 Raw Input tool succeeded on
Windows 11 build 26300 with Logitech legacy driver 5.9.129.0 and native
046D:C29A, generic desktop joystick usage 4. Three approximately 20-second
captures used the same rear motherboard USB port. The earlier front-port
capture was excluded because movement began about five seconds late.
It is not a valid front-versus-rear USB comparison.

| Metric | Run 1 | Run 2 | Run 3 | Mean of runs |
|---|---:|---:|---:|---:|
| Reports/s | 269.666 | 294.644 | 324.403 | 296.238 |
| Message interval mean (ms) | 3.679 | 3.390 | 2.976 | 3.348 |
| p50 (ms) | 2.000 | 2.000 | 2.000 | 2.000 |
| p95 (ms) | 2.029 | 2.040 | 2.022 | 2.030 |
| p99 (ms) | 6.009 | 6.036 | 4.019 | 5.355 |
| Maximum (ms) | 1364.072 | 770.051 | 592.052 | 908.725 |
| Benchmark CPU (% one core) | 0.625 | 0.390 | 0.781 | 0.599 |

Report counts: 5394, 5895, 6487; no batched messages observed. Percentile
averages are descriptive averages across runs, not pooled percentiles.
Report rate depends on motion, and long gaps may reflect movement or
delivery behavior. These values establish an application-visible reference
only; they do not measure USB bus rate, driver-wide CPU cost, physical
input latency or force-feedback response. A controlled repeat with comparable
motion and documented security configuration is needed after migration.

## Isolated IPC experiment

`DfgtIpcLatencyBenchmark` compares a 5 ms polling receiver with an
overlapped event-driven receiver on a separate local test pipe, using the
same message size as the FFB request. It records QPC time from immediately
before client write to receiver completion, with warmup and 200 samples per
mode. No device handle, real broker, game, force command or driver change
is involved. Results include OS scheduling and cannot be equated to actual
production dispatch or end-to-end motor latency. The CI smoke test checks
transport correctness, not a timing threshold. Compile and run on the same
reference PC before changing production IPC.

## Wheel experience backlog

- Audit effect fidelity (constant, spring, damper, friction, periodic effects,
  envelopes and gain), with bounded output and safe stop behavior.
- Validate steering center and linearity, 900-degree range, pedal mapping,
  deadzone and calibration repeatability before offering optional tuning.
- Prefer game-specific profiles, predictable gain settings and clear
  connection/error status. Avoid excessive filtering that adds input delay.
- Evaluate clipping, oscillation, abrupt torque transitions and sustained
  force under controlled physical testing. Do not overdrive the stock motor
  or raise electrical limits; mechanical refurbishment is not proof of
  increased safe torque or thermal capacity.
- Test sleep/resume, USB disconnect/reconnect, game crash, profile changes
  and concurrent G HUB use. Preserve fail-safe, security and compatibility
  requirements before increasing performance.

## OEM compatibility first

Preserve the native DFGT identity (046D:C29A), original axis/button mapping,
DirectInput behavior and supported range. Do not impersonate a newer wheel
or alter its capabilities merely to match a game preset. OEM behavior is
the reference, not a claim that the replacement already achieves parity.

Plan an OEM Classic default profile and an optional DFGT Enhanced profile.
Additional compensation, response curves, filtering and other behavior
changes must be independently configurable and reversible, default off
until validated. Transport, reliability and security improvements may be
shared by both profiles after regression testing. Compare existing game
recognition, bindings, effect behavior and Logitech SDK dependencies
before claiming compatibility. No increase to electrical or torque limits.

Prioritize repeatable effect mixing and slot ownership tests, clipping
telemetry, redundant HID report elimination without dropping stop or
heartbeat semantics, calibration and opt-in minimum-force compensation.
Validate physical behavior on the refurbished wheel rather than assuming
its friction or safe force limits. Preserve a safe rollback path.

## Reference PC IPC results and first production transport change

Three x64 synthetic runs of 200 samples per mode on the reference PC
produced polling medians of 15.866, 15.872 and 15.860 ms; event-driven
medians were 0.004 ms in all three. Polling p95: 16.060, 16.272, 16.275 ms;
event-driven p95: 0.006, 0.006, 0.007 ms. These are isolated one-way
local pipe measurements, not FFB dispatch, game or motor latency.
The polling experiment deliberately exercises the idle-poll path;
do not generalize its speedup to every production request.

The first production transport change uses overlapped read/write on the
FFB pipe only. Keep the protocol and synchronous client acknowledgements
unchanged. Wait for I/O completion rather than Sleep(5); maintenance checks
remain before/after successful I/O and at requested 5 ms wait intervals.
Windows scheduling can exceed that interval. Preserve the active 350 ms
lease and stop-all on error; intentionally disconnect on lease expiration
or a cancellation/completion race instead of risking a stale command.
Idle reads remain pending. Bound response waits with the existing lease
and a 350 ms response deadline. Drain cancelled I/O before releasing
buffers. No changes to the control pipe, HID protocol or effect arithmetic.

This draft is not proof of end-to-end fail-safe timing: synchronous HID
writes, lock contention, cancellation completion and process failure can
still delay a stop. The isolated tests cover valid exchange, short input,
pending-read cancellation and disconnect, not a physical motor or all
broker state transitions. Additional tests and physical authorization
are required before migration. No claim of production speedup yet.

### Additional lease and transfer regression checks

Check active lease expiration after acquiring the device mutex and before
range-lock maintenance can send force. If an active lease expires while
processing a command, stop and disconnect instead of renewing it after
the command returns. This does not preempt a synchronous HID call.
Additional isolated pipe checks cover pre-submission refusal, refusal
after completion, oversized messages, a completion/cancellation race
and rejection after writing a response. These tests are not a full
broker or HID fault-injection suite; a truly stalled response and
physical stop timing still need independent validation.

## Opt-in production broker timing

The separate `--timing` broker mode enables bounded QPC statistics without
per-command diagnostic logging. It does NOT suppress motor writes and is
not an instruction to run the broker against the original driver.
Only successful constant, spring, damper and friction requests with
successful response transfers are sampled. Processing starts after
pipe read and maintenance have completed, and ends after ProcessMessage;
throughAck additionally includes lease handling, response write and
maintenance. It excludes time before server read completion and cannot
measure motor response. Processing includes locks and synchronous HID
calls, not software-only dispatch. Results are in QPC ticks; convert to
milliseconds by multiplying by 1000 and dividing by frequencyHz.
The first 4096 valid paired samples per connection are retained;
overflow and invalid clock readings count as dropped. Failed commands
and failed response transfers are excluded, so these distributions
do not characterize faults. Sorting and output occur at session exit.
No sampling by default. Hosted CI validates statistics only; overhead
and physical measurements remain to be established. Do not start a
second broker alongside the installed instance.

## Experimental constant-force report deduplication

The broker already deduplicates some logical effect updates in the client,
but different requested forces can quantize to the same eight-byte HID
report. The opt-in broker flag `--experimental-constant-dedup` permits
skipping an identical nonzero base constant-force report only within 20 ms
of the last successful actual write. A skipped report does not extend
this window. Other output attempts, including failed writes, stops, range
changes, conditions and range-lock transitions, invalidate the cache.
Device close/open also invalidates it. No change to force arithmetic,
protocol, heartbeat or lease. The refresh window is checked on incoming
commands; it is not an autonomous periodic motor refresh.

Disabled by default in OEM and normal operation. This is a conservative
experiment, not established OEM-equivalent behavior: a successful host
write is not confirmation of the motor state, and repeated reports may
have hardware-specific semantics. Validate against actual DFGT behavior,
fault handling and HID report counts before considering default use.
Do not start this mode on the legacy setup or without physical test
authorization. The isolated cache tests do not exercise hardware or
prove end-to-end equivalence. Stop commands are never cached.

## December 17 reference PC capture

At 68dee8a the x64 read-only Raw Input capture reported 19.989 s, 7299
messages/reports, no batching, 365.146 reports/s and 7298 intervals.
Mean/p50/p95/p99/max intervals: 2.461/2.001/4.002/8.028/186.041 ms.
Diagnostic CPU: 0.860% of one core. This is one run, not a controlled
comparison with the three legacy runs above; motion affects report rate.

The private-pipe synthetic comparison (200 samples each) produced:

| Metric (ms) | Polling | Event-driven |
|---|---:|---:|
| Mean | 12.642 | 0.005 |
| p50 | 15.847 | 0.004 |
| p95 | 16.041 | 0.005 |
| p99 | 16.099 | 0.011 |
| Max | 24.067 | 0.019 |

These measurements are consistent with previous private-pipe runs. They
are not production dispatch, USB polling, physical latency or force results.

## Isolated no-force provider/broker timing

The explicit broker mode `--timing-no-force` uses only the distinct timing
pipe, no control endpoint and the existing watchdog command allowlist
(Open, StopAll, Heartbeat, Close, constant 0 or 500 with zero auxiliary).
Logical constant commands are acknowledged with output suppressed; the
exact no-force HID output allowlist still permits actual stop and 900-degree
range reports. The timing summary identifies suppression and retains the
existing bounded QPC force-command processing/throughAck distributions.
The broker's close summary reports logical commands without per-command
diagnostic logging.

`DfgtFfbTimingProbe --run` loads its unregistered sibling
DfgtDirectInputFfbTimingLab.dll (same provider source, compile-time fixed
isolated endpoint, never the installed provider), requires a unique native
reference wheel and measures three warmup plus thirty successful
StartEffect/StopEffect pairs for a finite constant logical effect. Both
call distributions include the COM/provider, IPC and actual stop-report
overhead where applicable; the logical constant command never goes to the
motor. The broker distribution excludes earlier client work. No timing
threshold, speed claim, physical force or production effect latency claim.
The test binaries are not packaged. Close games/other wheel utilities,
stop any existing DFGT broker/agent, disconnect external motor power and
keep the steering sweep clear. The isolated test has no automatic native
switch; the wheel must already be native. Run x86 and x64 sequentially;
stop on failure, do not retry an uncertain operation. Timing is bounded in
sample count, not a hard wall-clock guarantee against driver stalls.
Hosted CI builds both variants, verifies DLL activation/unload and exercises
the restricted real broker session loop with a fake device, not physical
timing capture. CI pending.

## Reference PC isolated timing capture and stop-path experiment

At e077d78, native C29A REV_1322, x64 broker and sequential x64/x86
lab providers, both captures returned 30/30 samples per operation, zero
dropped and successful DLL unload. Motor force was suppressed.

| COM call (ms) | x64 mean | x64 p95 | x86 mean | x86 p95 |
|---|---:|---:|---:|---:|
| StartEffect | 18.027313 | 18.050500 | 18.029760 | 18.048000 |
| StopEffect | 17.971997 | 17.986900 | 17.969830 | 17.986100 |

Broker QPC frequency 10 MHz. Each session acknowledged 33 logical
nonzero constants (500), 69 StopAll commands and clean Close. Constant
processing mean 1.36364 ticks (0.136364 us) in both sessions; throughAck
mean 53.2121/55.6364 ticks (5.32121/5.56364 us), x64/x86. There were
no dropped broker samples. These broker samples exclude the real stop
reports; they cannot explain the entire COM call. Source inspection
identifies RenderEverythingLocked issuing a six-report stop sequence
on both start and stop. This is the leading hypothesis for ~18 ms,
not an isolated HID measurement yet.

The next revision records StopAll processing and throughAck separately
from force-command statistics (4096 samples per distribution), and adds
`--timing-no-force-overlapped` on the same restricted timing endpoint.
It uses the previously isolated overlapped WriteFile transport, with
a 100 ms cancellation-request deadline per write and mandatory drain.
Both variants retain every stop report, no-force allowlist, watchdog
lease and actual range cleanup. No fallback/replay of an uncertain
overlapped write. The ordinary broker transport is unchanged.
The timing probe now additionally checks all 12 NODOWNLOAD parameter
sets and two invalid inputs before measured calls, reusing the smoke
test helper. This validates parsing, not effect fidelity or physical
output. CI and physical A/B validation pending. Keep external motor
power disconnected and stop any other wheel broker before either run.

## Reference PC A/B results and single-effect fast-start experiment

CI #113 (50035255088) passed all 11 CTest targets on both architectures.
Local 704f05f x64 runs at native 046D:C29A REV_1322:

| Metric (ms) | Synchronous | Overlapped WriteFile |
|---|---:|---:|
| StartEffect mean | 18.029330 | 12.032980 |
| StartEffect p95 | 18.046100 | 12.058200 |
| StopEffect mean | 17.970627 | 11.966620 |
| StopEffect p95 | 17.984200 | 11.981200 |
| StopAll processing mean | 17.9448 | 11.9491 |
| StopAll throughAck mean | 17.9564 | 11.9595 |

Both runs: 30/30 samples per COM call, 33 logical nonzero constants,
69 full StopAll commands, zero dropped samples, 12 accepted NODOWNLOAD
effect parameter sets, two invalid cases rejected, unload successful.
The roughly 33% reduction is measured in this isolated no-force setup
with real stop reports, not a production or physical torque measurement.
The initial B attempt failed with pipe busy (231) due to user-confirmed
duplicate broker launch; the successful rerun is recorded above.
Move timing-lab readiness output after successful pipe creation.

The next opt-in `DfgtFfbTimingProbe --run-fast-start` uses a deliberately
narrow lab-only optimization. A single stopped, finite constant effect
matching the benchmark (magnitude 500, gain 10000, positive direction,
no envelope/delay, duration 250 ms, one iteration) may omit the
pre-start full stop only after an acknowledged idle StopEffect. This
permission is consumed once and invalidated by intervening mutations.
All actual StopEffect calls, explicit StopAll, close and failure cleanup
retain their original full stop behavior; failure of a fast start
attempts stop cleanup without replaying the force command. Baseline
`--run` explicitly disables the opt-in. The installed DLL is compiled
without this branch, and the isolated broker still suppresses nonzero
force output. No change to production behavior or timer scheduling.
Hardware-free policy checks cover failure, disabled mode, non-idle,
ineligible consumption, invalidation and one-shot use. Expected
lab result for unchanged workload: 33 constants and 37 StopAll
commands (first start unoptimized; 32 later redundant pre-start
stops omitted), to be confirmed from broker logs. Neither a successful
host stop nor this simulation proves physical motor state. No
production promotion without independent effect-state, range-lock,
session failure, timing and powered validation. CI pending.

## Reference PC fast-start result and idle scheduling experiment

CI #114 (50037360237) passed 11/11 x64 and x86 targets. Local 8fcc759
x64 isolated overlapped timing, two sequential sessions:

| Metric | Baseline | Fast start |
|---|---:|---:|
| Start mean (ms) | 12.026357 | 0.029663 |
| Start p95 (ms) | 12.048700 | 0.036500 |
| Stop mean (ms) | 11.973247 | 11.970200 |
| Stop p95 (ms) | 12.015900 | 11.982900 |
| StopAll commands | 69 | 37 |
| Logical constants | 33 | 33 |

All 30 measured pairs, zero dropped samples, 12 parameter validations,
both invalid inputs rejected, unload true. The opt-in omitted exactly
32 pre-start stops. The actual StopEffect path was not shortened. The
first unoptimized start is among three warmup cycles, not measured.
No physical force or production improvement is established.

Next, `--scheduler-baseline` and `--scheduler-idle` on the isolated
probe select otherwise identical five-second idle captures and a
single 250 ms logical constant effect allowed to expire naturally.
Both disable fast start. Measure elapsed time, probe-process CPU time
and cycles, check playing status immediately after start and poll
until logical expiration (reject early or missing expiry). Polling
observation includes start call and OS scheduling; not a precise motor
stop time. The existing restricted broker permits constant 0/500
without auxiliary and suppresses physical nonzero output; zero/stop
cleanup behavior remains unchanged. Keep external motor power off.

The lab-only idle scheduler waits on the existing effect-state mutex
with a stop-token-aware condition variable while no effect is playing
and no cached constant/periodic output needs reconciliation. All
playing effects (including paused or delayed) retain existing active
2 ms rendering cadence; both start paths notify the idle worker.
This does not change ordinary provider behavior, timer resolution,
heartbeat or lease. CPU/cycle counts include the entire probe process
and its provider threads, not the broker or the driver stack. CPU time
is coarse, and cycles depend on clock/scheduling. Four pure policy
checks cover idle/playing/cache states, not full worker wake races.
CI and physical no-force comparison pending.

## 2026-12-17 idle scheduler validation

Windows 11 build 26300, MSVC 19.44.35230, SDK 10.0.26100.0,
CMake 4.4.4, Release x64. Local review based on 19a8c3e,
provider Git blob cdd93e67ed1403950e0f0d85a355e357bb574877.
This supersedes the pending comparison above. The provider includes
the session fault handling described in broker-failsafe-validation.md.

With motor power disconnected and the owner confirming clear travel
and no other clients, process inspection was clear and
`DfgtNativeModeProbe.exe --discover` found one native 046D:C29A
REV_1322. No mode switch. Ran one `DfgtFfbBroker.exe --timing-no-force-overlapped`
and sequential `DfgtFfbTimingProbe.exe --scheduler-baseline` and
`--scheduler-idle` after each ready signal. Both used fast start off.
Real stop/range traffic was allowed. Force writes were suppressed.

| Mode | Idle seconds | Process CPU ms | Process cycles | Observed 250 ms expiry (ms) | Mean StopAll processing (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Baseline | 5.001866 | 0 | 20603600 | 257.0713 | 11.6292 |
| Idle wait | 5.006343 | 0 | 2765640 | 250.1138 | 11.3593 |

Both sessions returned 11 messages, two logical constants (one nonzero,
maximum 500), four StopAll and three heartbeats. No dropped samples.
All 12 valid parameter sets passed, both invalid cases were rejected
and the DLL unloaded each time. The broker has no graceful exit command.
The supervisor terminated only its own waiting broker after the second
Close, both summaries and the next ready signal, then verified exit.

Three separate x64 `DfgtProviderSchedulerTests.exe --measure` pairs
with an in-process fake endpoint gave baseline/idle cycles of
22410120/2771340, 20770420/2064920 and 21118500/2137120 over 5.00–5.02 s.
Observed expiry was 262.934–269.364 ms and 252.255–263.880 ms respectively.
These figures include the fake server thread. CPU time read zero in all
runs at this resolution. The cycle reduction is directional evidence
only. A single device pair cannot establish a latency or CPU guarantee.
No powered response, production transport improvement or game behavior
was measured. The scheduler remains opt-in in the timing DLL.

## Mixed effect regression, 2026-12-17

Local changes on 8a1e3d1, provider blob 94f26d026bdb4b4df244d13710fecbef506977ba
and broker blob f6fa4e5ae3cadba9bd72af7e799f379aa234e65b. Same x64 Release
toolchain as above. Ran `DfgtProviderSchedulerTests.exe --measure` three
times with a private pipe, real broker command dispatch and an inert device.
The capture precedes the additional fast-start and custom waveform cases. Fast start
was disabled during measurement.

| Pair | Baseline seconds | Idle wait seconds | Baseline cycles | Idle wait cycles | Baseline expiry ms | Idle wait expiry ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 5.00878 | 5.00374 | 19847020 | 2704840 | 270.939 | 263.958 |
| 2 | 5.01330 | 5.00957 | 19972420 | 2713960 | 270.878 | 263.976 |
| 3 | 5.00069 | 5.01204 | 18541340 | 2519780 | 257.169 | 269.563 |

Idle wait used 86.4% fewer aggregate process cycles across these matched
windows. CPU time read 0 ms at the available resolution in all six runs.
Each expiry test received two constants, three explicit stops and three
heartbeats. These idle measurements do not quantify active mixing cost,
HID throughput, torque, input latency or physical stop latency. Rebuilding
conditions after an acknowledged zero can require up to three additional
condition commands. Measure transient gaps under realistic workloads
before considering production performance changes.

## Active effects and broker dispatch, 2026-12-17

Local Release review based on bd259f4. Windows 11 build 26300,
MSVC 19.44.35230, Windows SDK 10.0.26100.0, CMake 4.4.4.
Final provider blob e2974055c96b3a1302505bce5f6a9ae7b05e7ac9 and broker
blob dfa95a57d33874812ec0fe9a017b1e65bf22ed44. Tests run from
`ffb-driver/build-x64/Release` and repeated once from build-x86.

### Provider and command dispatcher

`DfgtProviderSchedulerTests.exe --active` uses the real provider, a
private synchronous test pipe and broker ProcessMessage with an inert
device. Fast start and idle wait are off. A 3 s ramp from 100 to 1600
runs alongside spring, damper and friction for a 2 s observation window.
A competing thread calls GetEffectStatus with a requested 5 ms sleep.
The second case adds Sleep(1) before each constant reply. This requests
a delay and cannot guarantee one millisecond. Bounded steady-clock samples
capture arrival gaps and caller-visible status duration including lock
wait. Process cycles include the caller, timer, heartbeat and test server.
There is no physical I/O. Statistics include observer overhead.

Three x64 runs per case. The baseline uses the original provider with
the measurement harness. The paired change paces heartbeats and skips
software evaluation of native conditions and muted samples. The final
rerun also includes the capacity test before measurement. Percentiles
below are medians of per-run percentiles in microseconds. Max is the
worst single sample. Counts sum across runs.

| Case | Gaps | p50 | p95 | p99 | Max | Status calls | Status p95 | Status p99 | Status max | Beats |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Baseline | 709 | 6947 | 15614 | 18866 | 27714 | 691 | 53 | 60 | 93 | 712 |
| Paced | 669 | 6962 | 15763 | 20915 | 29428 | 634 | 54 | 84 | 163 | 56 |
| Final | 695 | 6952 | 15693 | 15833 | 22659 | 688 | 53 | 76 | 96 | 55 |
| Baseline delayed | 347 | 14126 | 27796 | 28088 | 34771 | 537 | 13936 | 15843 | 20108 | 349 |
| Paced delayed | 360 | 18003 | 27803 | 28205 | 35053 | 497 | 13982 | 15771 | 19860 | 55 |
| Final delayed | 308 | 20844 | 27894 | 28117 | 35153 | 482 | 14003 | 15779 | 20833 | 55 |

All observed gaps exceeded the requested 2 ms wait. That wait excludes
render and response time. Gap distributions include Windows scheduling
and sampling effects. Delayed responses still block state queries.
The synchronous lock protects acknowledgement ordering. These runs
show no consistent active jitter improvement. No timer resolution or
priority changes were made.

In the paired no-delay runs, aggregate process cycles fell from
217924680 to 142690380 (34.5% fewer over similar windows with different
sample counts). CPU time was 0–15.625 ms per window. Private bytes at
the end of each window were 860160–868352 before and 856064–864256
after. Final x64 snapshots across both loads varied from 819200 to
1110016 bytes, CPU time 0–31.25 ms. These are neither peak usage nor
evidence of a leak. The final x86 no-delay capture had 226 gaps, p50
6958 us, p95 15466 us, p99 20891 us, max 20911 us and 18 beats.
With delay, 120 gaps had p50 13993 us, p95 27813 us, p99 28075 us,
max 28111 us and 18 beats.

At unity profile gain 656 of 695 adjacent final x64 ramp pairs encoded
identically. The test only compares predicted bytes. It does not measure
writes avoided by a 20 ms refresh policy. Keep report suppression off
until physical refresh semantics are verified.

### Broker session and allocations

`DfgtBrokerSessionFaultTests.exe --dispatch` drives RunClient with
4096 alternating nonzero messages per run and exact response checks.
It includes both ends of a private pipe with an inert device. Five
x64 runs before and after event reuse gave median per-run p50/p95/p99
round trips of 17.3/26.3/34.2 us and 14.8/19.9/27.5 us respectively.
Worst samples were 185.4 and 86.8 us. Aggregate process cycles fell
from 1340577680 to 1074566280. One session event replaces two event
allocations per successful exchange. A later five-run repeat showed
9.4/13.3/20.9 us with a 141.3 us maximum. The x86 repeat gave
9.8/14.3/21.7 us and a 166.8 us maximum. Machine variability precludes
a latency guarantee. No samples were dropped.

The active test also validates 10000 maximum-length custom forces
without download. Median x64 duration over three adjacent before/after
runs fell from 20682 to 16656 us. The old path copied 16384 bytes per
validation. Actual downloads still own and validate a snapshot, bounded
to 16 effects with up to 4096 LONG samples each (256 KiB of sample data
plus transient storage and container overhead).

### Synchronous no-force check

One approved x64 pair used a native 046D:C29A REV_1322 with motor power
disconnected. See broker-failsafe-validation.md for procedure. Both
sessions returned 11 messages including four explicit stops and three
heartbeats with no dropped samples. Logical expiry includes polling.

| Mode | Idle seconds | Process cycles | CPU ms | Observed expiry ms | Mean StopAll processing ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Baseline | 5.003037 | 17418440 | 0 | 270.9200 | 17.2994 |
| Idle wait | 5.003260 | 121220 | 0 | 257.1466 | 17.0139 |

Idle wake suppression remains the strongest integration candidate.
Keep it isolated pending active workload and game validation. Fast
start still omits a pre-start stop under narrow assumptions. Overlapped
HID still needs independent cancellation, device and force validation.
No default promotion is justified by these measurements.

### Status contention and active cadence after 99398a9

Release x64, MSVC 2022. Run DfgtProviderSchedulerTests.exe --active
three times and alternate with --active-precise. Both use a private
pipe and inert dispatcher. Each two-second ramp includes three native
conditions. Sleep(1) before reply is a scheduling perturbation with
variable duration, not a calibrated 1 ms transport.

For delayed replies, GetEffectStatus p95 was 13981–15657 us before
separating status reads and 1–3 us in the first three runs after.
Baseline sample timing varied between runs. The following three paired
runs compare clocks with the same reader changes in both modes.

| Requested wait | Delay | Sample gap p95 (ms) | Process cycles (millions) |
| --- | --- | ---: | ---: |
| 2 ms default | none | 16.05–16.08 | 32–35 |
| 2 ms private one-shot with idle wait | none | 2.56 | 116–118 |
| 2 ms default | Sleep(1) | 31.73–31.89 | 22–24 |
| 2 ms private one-shot with idle wait | Sleep(1) | 16.17–16.38 | 33–35 |

The precise mode is confined to test executables and falls back to the
ordinary wait if unavailable. No tick accumulates behind an outstanding
reply. In the undelayed precise runs 837–841 adjacent computed constant
reports matched out of 850–854 intervals. This is a byte comparison
before device processing. It cannot establish that writes are redundant
on hardware or that skipping them preserves range and watchdog behavior.
The CPU and traffic increase rules out enabling this clock by default.
No game, physical latency or force fidelity inference follows.

## Provider acknowledgement deadline follow-up

Following ac267c7 (hosted build 117 passed 13/13 CTest targets per
architecture), replace the provider's synchronous pipe request/reply
with the already-tested sequential overlapped pipe helper and one
deadline for both frames. 250 ms for ordinary commands and 1000 ms
for non-force Open are conservative engineering starting budgets,
not measured hardware guarantees. Cancellation is drained; no new
frame follows an uncertain transfer. This addresses an unresponsive
IPC peer, not the underlying synchronous HID call. Normal ACKs retain
serial ordering; valid negative ACKs retain explicit stop cleanup.
No timer cadence, HID report deduplication or production idle scheduler
change. Measure active interval tails, status-call latency and CPU
again after CI; no speedup is claimed for this correctness change.

## Hosted comparison of relative and deadline-based sample waits

Hosted #118 (50054466835) passed 13/13 CTest targets per architecture and
disposable installation lifecycle. This validates the new provider IPC
failure cases, not physical stop timing. The next comparison addresses
the full 2 ms wait added after each completed sample/ACK.

The normal restart-path provider integration executable accepts
`--active-deadline`. It uses the same ordinary timer primitive as
`--active`, anchors the next requested tick to the preceding actual
sample start, subtracts elapsed processing and skips missed periods.
It does not enqueue old samples or change effect deadlines, output,
lease/heartbeat or global Windows timer resolution. An exact boundary
advances to the next tick. Both active benchmark modes disable the idle
scheduler and lab fast-start. This option is compiled only into provider
test executables, not either packaged DLL or the timing lab DLL.
Explicit start notifications retain their existing semantics.

Hosted Windows runs relative/deadline/deadline/relative (two observations
each), each with undelayed and Sleep(1)-perturbed inert ACKs. Output
includes cycle counts, CPU time, memory snapshot, heartbeat and sample
counts, predicted identical report bytes, and p50/p95/p99/max interval
and status latencies. Compare only matched cases; shared VM scheduling
and differing sample counts confound CPU and timing. No timing threshold
or claim of hardware benefit. Pure arithmetic checks and a fourth
integration regression configuration cover the new option. Keep the
production scheduler unchanged unless evidence justifies a rollout;
if no clear benefit, do not pursue this scheduling experiment further.
CI pending.

### Result: close the deadline scheduling experiment

Hosted #119 (50056802948) passed all 13 CTest targets per architecture
and disposable installation lifecycle. Two captures per mode, mean
of per-run p95 values, not pooled percentiles:

| Inert workload | Relative p95 gap (ms) | Deadline p95 gap (ms) | Relative mean cycles (million) | Deadline mean cycles (million) |
| --- | ---: | ---: | ---: | ---: |
| No injected delay | 16.1255 | 16.0770 | 13.921965 | 14.682328 |
| Sleep(1) before ACK | 31.6255 | 31.5670 | 9.935415 | 10.821563 |

No material jitter reduction; cycle counts increased. Shared runner
timing is indicative only. Do not promote this scheduler. Retain the
test-only mode for reproducibility but remove repeated automatic
performance runs from ordinary builds. Further work prioritizes
compatibility and product integration over speculative scheduling.

### Active comparison with idle gating, 2026-12-18

Local MSVC 2022 x64 Release after 31a27e2. Three pairs of
`DfgtProviderIntegrationTests.exe --active` and `--active-idle` with
the second pair reversed. Same normal restart logic, relative 2 ms
wait and private pipe. Two-second ramp, three conditions, with and
without Sleep(1) before ACK. Ranges of individual run percentiles,
not pooled samples. CPU time resolution gave 0 or 15.625 ms.

| Idle gate | Injected wait | Gap p95 ms | Gap p99 ms | Worst ms | Process cycles M |
| --- | --- | ---: | ---: | ---: | ---: |
| Off | None | 15.712–15.825 | 20.910–22.635 | 27.786 | 45.36–46.61 |
| On | None | 15.717–15.787 | 20.593–22.664 | 30.187 | 45.16–46.93 |
| Off | Sleep(1) | 22.839–27.830 | 27.913–34.852 | 36.010 | 29.48–31.73 |
| On | Sleep(1) | 22.965–27.925 | 27.925–29.553 | 35.096 | 29.99–31.38 |

All status query p95 values were at most 1 us, p99 at most 2 us,
worst 52 us. Undelayed ramp runs predicted 201–211 adjacent identical
constant byte sequences over 214–224 intervals. No HID traffic was
captured. The prediction omits physical state and profile transforms.
Do not enable output suppression or change the shipping timer from this.

Three `DfgtBrokerSessionFaultTests.exe --dispatch` runs each sampled
4096 private round trips (10 MHz QPC). Per-run p50 was 14.7–14.8 us,
p95 18.9–20.4 us, p99 28.1–29.3 us, worst 125.2 us. These exclude
HID and real input. End-to-end game latency is still unknown.

## Agent-owned lifetime checks (2026-12-19, x64 Release)

On top of f2bb04e the inert endpoints include a live process handle.
Three DfgtBrokerSessionFaultTests --dispatch runs (4096 exchanges each)
measured RTT p50 16.4–16.8 us, p95 21.3–22.0 us, p99 29.1–31.1 us,
maximum 60.9 us. The older measurements above used a different session.
Do not attribute the entire median difference to the new checks.

DfgtProviderIntegrationTests --active and --active-idle in ABBA order,
two seconds per ramp with three conditions. Per-run ranges in ms:

| Mode | Injected wait | Gap p50 | p95 | p99 | Worst |
| --- | --- | --- | --- | --- | --- |
| Relative | None | 11.834–15.286 | 16.036–18.463 | 17.098–29.310 | 30.305 |
| Idle lab | None | 7.742–15.431 | 17.145–17.468 | 20.589–20.801 | 22.833 |
| Relative | Sleep(1) | 20.783–21.695 | 32.256–33.891 | 34.614–36.166 | 36.166 |
| Idle lab | Sleep(1) | 20.848–25.297 | 31.631–34.096 | 34.990–36.079 | 36.079 |

Status p95 <=3 us, p99 <=23 us, maximum 27 us. The test process used
954368–1138688 private bytes and 26.3–51.7 million cycles per interval.
CPU accounting returned 0–31.25 ms in 15.625 ms steps, too coarse to
rank these modes. Sleep(1) is a requested wait, not a calibrated delay.
Predicted adjacent repeat counts were 134–203 without added delay.
High variability and no physical evidence preclude changing the timer or
suppressing reports. These are private pipe and scheduler observations,
not wheel input, physical response or game performance.
