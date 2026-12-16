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
