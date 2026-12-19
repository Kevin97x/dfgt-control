# Architecture and trust boundaries

DFGT Control restores DirectInput force feedback for the Logitech Driving Force
GT without replacing Logitech's legacy kernel filters with another kernel
driver.

```mermaid
flowchart LR
    Game["Game (x86 or x64)"] --> DI["DirectInput provider DLL"]
    DI -->|"FFB pipe · same SID"| Broker["Broker · sole HID writer"]
    Agent["Tray agent"] -->|"Control pipe · same SID"| Broker
    UI["WPF settings UI"] --> Profiles["Validated LocalAppData profiles"]
    Profiles --> Agent
    Agent -->|"Exact foreground executable path"| Profiles
    Broker -->|"Bounded 8-byte reports"| HID["Microsoft HID stack"]
    HID --> Wheel["Driving Force GT"]

    subgraph UserBoundary["Interactive user boundary"]
      Game
      DI
      Agent
      UI
      Profiles
      Broker
    end
```

| Component | Privilege | Input considered untrusted | Failure behaviour |
|---|---:|---|---|
| DirectInput provider | User | Game effect parameters | Clamp or reject, attempt stop on failure, block further force after a transport fault |
| Broker | User | Both local IPC protocols, HID input | Reject malformed messages; `StopAll` |
| Agent | User | Profiles and foreground process path | Keep last valid profile, block automation on broker loss |
| UI | User | Human-entered profile data | Bounded validation and atomic save |
| Migration scripts | Administrator | Local driver/registry state | Backup first; stop on mismatched state |

## Runtime state

```mermaid
stateDiagram-v2
    [*] --> Disconnected
    Disconnected --> Ready: DFGT discovered and attached
    Ready --> ProfileActive: valid profile applied
    ProfileActive --> GameActive: DirectInput client opens
    GameActive --> ProfileActive: clean client close
    GameActive --> FailSafe: timeout or client loss
    FailSafe --> ProfileActive: StopAll succeeds
    Ready --> Faulted: HID or IPC failure
    ProfileActive --> Faulted: HID or IPC failure
    GameActive --> Faulted: output failure or emergency stop
    FailSafe --> Faulted: cleanup failed
    Ready --> Disconnected: device removed
```

Faults latch for the lifetime of the broker. The agent may launch the
broker once at startup. Losing the broker after startup blocks automation.
A new process has no persistent proof of safe hardware state.

On automatic launch the agent checks the control server PID against its
child. The broker uses --agent-owned, verifies its sibling parent image
and creation time and holds a synchronization handle. Parent exit wakes
an idle pipe accept. Active sessions check ownership during maintenance
and before dispatch under the device mutex. Loss cancels the session,
drains pending pipe I/O and runs stop cleanup. The main thread joins the
control server before final device close. A manual broker has no owner
handle. Neither path forcibly terminates another process. A blocked
synchronous HID operation can still delay shutdown indefinitely.

## Effect ownership

**What players can expect in this development branch**

A spring can remain active after a vibration ends. Damper and inertia
share a slot, so one can resume when the other ends. If a profile
change is pending, let the current effects and steering boundary
finish. Close the game before exiting the tray agent. Exiting detaches
the wheel and invalidates the game session.

The configured 40–900 degree range remains available. Connecting a
game alone cannot activate the additional software boundary. Physical
direction and feel still require validation on the reference wheel.

### Slot selection and recovery

The provider mixes constant and periodic contributions separately for
slot 1. The device combines them using profile gains. A boundary force
can temporarily take over that slot. Spring uses slot 2, damper and
inertia share slot 3, and friction uses slot 4. Each condition slot has
one owner. The latest eligible scheduled start wins, with start request
order breaking ties. Updating parameters or gain preserves priority.
The other effects keep their logical timelines and can regain ownership
on expiry, stop or destruction of the winner. Solo start stops all other
logical effects. DirectInput playing status is logical and does not
measure torque or imply exclusive ownership.

In FFB protocol v2, `Constant(0,0)` means a full stop. On a successful
reply the provider clears acknowledged owners, rechecks deadlines and
sends only eligible conditions. This also arms the heartbeat again.
An explicit stop of all effects clears playback, so it cannot restore
an owner. A failed transfer blocks further force in the session.
The 100 ms heartbeat and 350 ms lease do not guarantee physical stop
timing. HID calls, scheduling and synchronous acknowledgements can delay
the transition. A brief interruption during a full stop is possible.

The broker rejects profile changes with `ERROR_BUSY` before writing if
game output or a range boundary is active. The agent keeps the previous
profile and rechecks the current foreground match on maintenance after
a confirmed busy refusal. A HID failure still latches. A control detach
revokes the current game session, including permission to send cached
outputs. A new game session must open before force can resume.

## Scheduling and steering limits

The transport mutex covers each request, its acknowledgement and the
lease state update. The heartbeat worker waits while inactive. Activation
can wake it, then a stop-aware 100 ms wait separates beats even during
continuous rendering. The broker still renews its 350 ms lease on
successful active force messages. The session reuses one event for
sequential pipe transfers. Each transfer resets its event and OVERLAPPED
state after completion or a cancellation drain. Any transfer error ends
the session. Production HID output remains synchronous.

Only an open game with a live force lease can engage software boundary
force. Idle polling still checks input. A stop clears both the boundary
and the stored base, even if the configured degree setting remains.
Before each potential boundary write the broker checks the deadline.
An in-progress HID operation can still finish late.

The native X domain is 0–16383 (see [input mapping](../INPUT-MAPPING.md)).
An out-of-domain value faults the session. Below 900 degrees the left
boundary engages at or below 256 and releases at or above 1024. The right
boundary engages at or above 16127 and releases at or below 15359.
Only transitions emit a boundary report. Base changes during a boundary
update the cached mix, restored on release. A direct jump to the opposite
edge stops slot one first and awaits another valid sample. The sign
convention is unchanged. At 900 degrees no software boundary is applied.

The synchronous HID path permits a secondary WriteFile call only on
explicit unsupported-function errors. Other failures propagate to the
fault latch and cleanup, including ERROR_INVALID_PARAMETER after
successful profile or range validation. Stop cleanup attempts every
report and preserves the first error.

## Persistent data

`%LOCALAPPDATA%\DfgtControl\profiles.json` uses schema version 1. It contains at
most 256 profiles. Each profile has a safe identifier, display name, optional
absolute executable path, range of 40–900 degrees, overall/effect gains of
0–10000 and boundary force of 0–5000. Saves use a temporary file followed by an
atomic replacement. Only the editor writes profiles. Both readers enforce
a 1 MiB limit and case-insensitive ID uniqueness. The agent uses an
in-memory desktop default only when the file is absent on first load.
Unreadable or invalid startup data blocks automatic broker startup.
Reload commits the complete document and its handle timestamp together.
A failed reload keeps the last validated settings and timestamp.

No profile or device information leaves the machine.

## IPC contracts

Both protocols use fixed-size versioned messages and message-mode named pipes.
The security descriptor grants the current user read/write access and SYSTEM
and administrators full access. Remote clients are rejected.

- FFB pipe: game/provider lifecycle, force rendering, conditions, range and
  heartbeat.
- Control pipe: attach/detach, profile application, status and emergency stop.

## Failure analysis

| Failure | Detection | Required result |
|---|---|---|
| Game crashes | Pipe disconnect/heartbeat loss | Attempt the complete stop sequence and record failures |
| Agent crashes | Control disconnect | Game force remains bounded; broker lives |
| Broker crashes | Agent status poll fails | Block automation and require investigation |
| Wheel disconnects | HID operation fails | Latch failure, attempt cleanup and block automatic recovery |
| Invalid profile | Schema/range validation fails | Do not apply unbounded values |
| Malformed IPC | Magic/version/size validation fails | Reject command and attempt cleanup if force was active |
| UI is closed | No dependency | Agent and FFB continue normally |
| HVCI is enabled | No custom kernel code | Runtime remains compatible |

## Release test matrix

| Scenario | Input | Expected | Type | Priority |
|---|---|---|---|---:|
| Protocol vectors | Known valid/invalid frames | Exact reports; invalid rejected | Unit | P0 |
| x64 provider | COM load and DirectInput open | Provider loads and broker responds | Integration | P0 |
| x86 provider | COM load and DirectInput open | Provider loads and broker responds | Integration | P0 |
| Client loss | Active bounded effect then process kill | Immediate `StopAll` | Physical | P0 |
| Broker loss | Terminate broker under agent | Agent blocks automatic relaunch | E2E | P0 |
| Profile bounds | Values outside documented ranges | Save/apply rejected | Unit | P0 |
| Range boundary | 40° and 900° | Correct inward resistance and restoration | Physical | P0 |
| Periodic gain | Same sine at 100% and 25% | Approximately fourfold difference | Physical | P1 |
| Clean install | Microsoft HID-bound DFGT | Input and x86/x64 FFB available | E2E | P0 |
| Upgrade | Previous project release | Settings retained; binaries replaced | E2E | P1 |
| Uninstall | Valid install manifest | Owned files/keys removed only | E2E | P0 |

Physical tests are release evidence but are never run unattended in CI.

## Performance engineering

See [latency and performance engineering](PERFORMANCE.md) for measurement criteria, optimization targets and safety constraints.

### Provider transaction deadlines

The game-side provider uses a sequential overlapped named-pipe exchange
under its existing transport mutex. The request and matching response
share one 250 ms budget (1000 ms for the non-force Open handshake).
These are host-side cancellation-request budgets, not hard realtime
guarantees. A transfer error, short frame, or invalid response header/
sequence invalidates the connection after pending I/O is drained; no
subsequent frame or force replay is permitted on that uncertain stream.
The broker's existing disconnect/lease cleanup handles uncertain
device state. A well-framed negative HRESULT instead retains the
existing explicit StopAll cleanup policy. Both status APIs surface the
first latched transport failure. No wire protocol, lease, heartbeat
interval, HID transport or output sequence change. Synchronous HID
calls and cancellation drain may still block physical cleanup;
software acknowledgement is not proof of torque cessation.

### First activation dispatch deadline

Previously the broker checked the existing deadline only when force
was already active. A first nonzero constant (including periodic-only)
or condition command after idle could wait for the device mutex or
finish a slow synchronous HID call, then receive a fresh full lease.
The broker now starts a 350 ms dispatch budget after reading such a
request on an idle connection, checks it under the device mutex, and
checks again after dispatch before acknowledging/renewing the lease.
Long idle connections remain valid; existing active lease and stop
commands retain their rules. On late activation, attempt complete
cleanup and terminate the session; a late successful dispatch is
not acknowledged as success. This is not a bound on a synchronous
HID call or on physical torque: in-flight HID and cleanup can still
block. Hardware-free tests exercise expired predispatch, periodic-only
activation, slow first constant/condition and normal reactivation
after idle longer than the old lease. CI pending.

### Tray control transaction deadlines

The tray previously used synchronous control-pipe reads and writes.
If the broker was blocked in HID or device-lock acquisition, a status
poll or stop request could indefinitely block the window thread.
The client now uses the existing sequential overlapped pipe operation,
with a shared request/response cancellation budget of 1000 ms for
status, 2000 ms for ordinary commands and 15000 ms for the separately
isolated native transition (which has its own verification window).
These are conservative initial engineering budgets, not measured
physical bounds. Cancellation drains before buffers are released.
Uncertain replies close the connection without retry or implicit
reconnect; the agent's existing failure gate blocks automation.
A valid busy response remains distinguishable from a failed transfer.
A timed-out stop is not evidence that the broker or motor stopped.
The production HID path and experimental output mode remain unchanged.
This bounds the request for cancellation, not completion of all
Windows I/O; no independent physical stop guarantee. CI pending.

### Alpha 4 review boundaries

The control server waits on its overlapped event and a manual-reset
shutdown event. Idle reads do not poll. A pending response waits up
to one second before cancellation. The main thread requests stop and
joins the control worker before releasing the pipe security descriptor
on endpoint creation failure. No lock is held for a control-pipe wait.
Neither cancellation drain nor an ongoing synchronous device operation
has a hard completion bound.

The optional editor monitor reads WinMM only while expanded and the
window is active. It never writes HID, calls the broker, changes the
axis map, or creates an effect. It rejects missing or ambiguous identity
and out-of-range data. This preview is distinct from DirectInput
qualification. The user must explicitly request agent startup when
it is stopped. Normal Windows logon registration is unchanged.

The editor validates the profile schema and limits before presenting
or committing a document. Invalid input disables edits for that session.
Successful replacement preserves the previous document. Profile content
is never staged by the setup worker. See [setup](SETUP.md) for elevated
operation boundaries and recovery limitations.
