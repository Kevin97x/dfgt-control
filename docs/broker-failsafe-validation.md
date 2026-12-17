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

This policy does not persist across agent restart, UI relaunch, or direct broker launch. The next revision adds two actual private-pipe reconnect scenarios sharing one fake broker state: normal Close allows a new session, while a failed output leaves subsequent Open/Constant/Heartbeat rejected and stop requests available. At 1095912, the local x64 Release build and all nine CTest cases passed on 2026-12-17 (0.58 s total), including both reconnect scenarios. Hosted CI run 50006387134 was still in progress at the time of this record. Actual agent integration, explicit recovery, concurrent interleavings and failure-response cancellation still require validation. Keep motor power disconnected.

## Cross-process recovery design (prototype, not integrated)

A process-local fault flag is insufficient after unexpected termination. Before any potentially energizing operation, a future implementation should durably record an armed/uncertain state, fail closed if that record cannot be stored or read, and prevent automatic reactivation when a prior run left it set. Recovery should require explicit user action with motor power disconnected, a verified safe baseline, and an exclusive broker owner. A successful USB write is not evidence that the physical motor is stopped. Do not clear the record automatically after a crash, agent relaunch or successful IPC acknowledgement. Test crash-before-write, crash-after-write, corrupt/missing storage, concurrent launchers and recovery failure with an inert transport first. The isolated `DurableSafetyRecord` prototype now consumes an explicitly provisioned clean record, opens it exclusively, rejects missing/malformed/read-only or already armed storage, and writes and flushes an armed record before returning success. It deliberately has no reset/provisioning API. The new hardware-free `durable-safety-record` test uses temporary fixtures, a competing handle and a child process that exits without running the record destructor. It does not launch a broker or touch installed state. Both x64 and Win32 CTest builds include it; results are pending.

The prototype is not wired into the production broker, agent or installer. It assumes a trusted local path and filesystem; directory identity, ACLs, canonicalization, cross-user ownership, write/flush failure injection, power-loss behavior and explicit recovery remain to be designed and tested. An exclusive file handle does not stop a motor, and a flushed marker is not a hardware safety guarantee. Do not treat this prototype as an implemented production safeguard.

## Remaining safety gates before powered validation

- HID output calls currently use synchronous APIs. A renewable lease cannot interrupt a blocked HID call. Design and test bounded, cancellable I/O and distinguish request completion from verified physical stop.
- Validate the new process-wide latch, including actual reconnect and control/FFB concurrency. It is not persistent across process restart. Design explicit safe recovery and prevent automatic agent restart from silently rearming an unsafe device.
- Review graceful shutdown separately from abrupt process termination. A watchdog inside a terminated broker cannot execute; do not assume closing a HID handle stops motor torque.
- Design an explicit, isolated, one-shot powered lab test with an independently enforced absolute deadline, fixed conservative force limit, no range-lock/condition effects or control endpoint, explicit recovery and an independent physical power cutoff.
- Only proceed with the wheel secured, its sweep unobstructed, and a readily accessible power disconnect. Do not hold the wheel or place hands within its travel during fault tests. Never rely on the software under test as the sole emergency stop.
- Record actual motor behavior separately from USB/IPC acknowledgement and cleanup timestamps. A successful HRESULT is not evidence that torque reached zero.

No powered test is authorized by this document. Do not merge or deploy this draft until code review and hardware-free regression checks are complete.
