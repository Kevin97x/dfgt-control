# DFGT force feedback qualification

**Review draft. Motor power must remain disconnected.** This is not
authority to test on hardware. Neither the old COM pulse/hold modes nor
a production broker are acceptable substitutes.

## Scope and evidence

The archived Alpha 3 candidate is a protected reference. Keep its
verified ZIP, five runtime hashes, Alpha 2 recovery package and profiles
separate. Restoring that package has not been demonstrated. Do not
modify the installation to run diagnostics. The last reported broker PID
and power state are stale. A running diagnostics-no-force broker is not
the isolated watchdog endpoint.

The unpackaged DfgtFfbRehearsal has no powered path. Its self-test uses
private pipes. Its other mode checks for one native reference device and
contacts only the isolated watchdog broker. The broker owns all HID
output. It simulates a single nominal 500/10000 constant in lease state,
suppresses the effect and independently restricts outgoing HID reports.
No arbitrary magnitude, duration, profile, heartbeat, range request,
condition, native transition or restart is exposed. Open, both stop
requests and close can cause real USB traffic in a hardware rehearsal.

The client requires a successful baseline stop. A kernel timer armed
before the simulated request covers both frames of activation and stop.
Stop is targeted at 100 ms from submission, with a shared 250 ms budget.
An invalid frame, failed result or timeout closes the connection without
replay. A disconnect relies on broker cleanup. An ACK is only evidence
of host processing. The timer can interrupt a pending pipe wait. It
cannot preempt a stalled HID driver, cancellation drain or suspended
process. No physical upper bound follows from this budget.

## Review checklist

| Incident | Expected response | Remaining limit |
| --- | --- | --- |
| Client exits or disconnects | Broker attempts all six stops and range cleanup | A blocked report can delay later attempts |
| Client remains silent | Active lease expires at 350 ms without renewal | Scheduler and synchronous HID can delay handling |
| Stale or missing reply | Disconnect, no replay, retain initial failure | Broker work may already have executed |
| Device disappears or stop fails | Latch failure, deny further activation | Process-local latch ends at broker exit |
| Control connection idle during exit | Wake pending connect/read/write and drain before freeing descriptor | Cannot interrupt command dispatch inside HID |
| Broker crashes or hangs | Treat output as unknown, isolate power independently | No in-process watchdog survives a crash |
| Restart after uncertain output | Keep power isolated and prevent automatic reactivation | Durable record is an isolated prototype only |

## Motor-off rehearsal gate

1. Obtain fresh owner approval for discovery and the specific no-force
   rehearsal. Confirm disconnected motor supply, secured wheel, clear
   travel, closed games and wheel clients, and no competing broker.
   Do not stop or replace installed processes automatically.
2. Review exact source and executable hashes, reference identity
   046D:C29A REV_1322, and the isolated broker mode. Refuse ambiguous
   devices, C294, a busy endpoint, unexpected output or changed wiring.
3. With power still disconnected, use one isolated session. Capture
   broker and client evidence independently. Require exactly Open,
   StopAll, simulated Constant, StopAll, Close in order, successful
   acknowledgements, suppression and clean exit. Record stop ACK time,
   errors, actual reports and any unexpected movement separately.
4. On uncertainty keep power disconnected, stop the test, preserve logs,
   verify client and broker exit, and inspect device state and ownership.
   Never auto-reconnect, clear a fault or repeat a command to obtain a pass.
   A restart cannot prove a safe physical baseline.

## Owner acceptance sequence

- After separate maintenance approval, verify package identity, installation,
  profile hashes, agent exit and automatic broker exit with USB and power
  disconnected. A manually started broker must remain independent.
- With fresh motor-off approval follow the gate above for changed hardware
  paths only. Confirm steering center, direction, travel and separate pedal
  ranges. Record input intervals (median, p95, p99, max), CPU time and
  private bytes separately from preview refresh. Note the existing button
  11 defect. Do not treat input intervals as physical latency.
- After clearing the powered gate below, submit a separate bounded proposal
  specifying the independently enforced cutoff, tested low limit, exact
  duration, single effect and supervisor. Stop on unexpected motion, sound,
  missed acknowledgement or residual force. Isolate power before review.
- Only after that passes, obtain separate approval for one named game at a
  time. Record game build, bitness, binding, range, gains and pedal mode.
  Start with force disabled, then qualify direction, neutral, boundaries,
  combined effects, pause, focus changes and exit under approved limits.
  Record observed stop, frame pacing and CPU alongside software timing.
  Never infer coverage for another game or compare by swapping drivers.

## Powered work remains blocked

Independent reviewers must evaluate the tool and procedure, including
single ownership, a crash-persistent interlock, explicit recovery,
bounded output and a separately enforced physical power cutoff that
works during process death, suspend or blocked I/O. Verify cutoff and
recovery without motor power first. Require new explicit authorization
for any powered action. No powered procedure is provided here.
