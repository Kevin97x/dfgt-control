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
