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

The shared stop-sequence helper is now exercised by `stop-sequence-fault-injection`: 64 combinations of successful/failed sends, exact report order, all six attempts, first-failure preservation and a non-failing HRESULT case. Its sender is an in-memory test double, with no HID access. This test is wired into both x64 and Win32 CTest builds; all seven local x64 Release CTest cases passed at b94073c on 2026-12-17 (0.59 s total). Hosted CI for that revision has not yet been confirmed here.

The next revision adds `broker-session-fault-injection`, using the actual broker session loop on private named pipes with an inert fake HID device. Eleven scenarios cover constant/stop/close failures, cleanup error precedence, control-client range handling, duplicate Open while force is active, successful session closure, and queued commands left unread after failure. The test verifies the original HRESULT and cleanup counters. This revision also rejects duplicate Open so it cannot clear an active lease. New build and test results are pending; cancellation during failure response, persistent fault latch and device recovery remain outstanding.

## Remaining safety gates before powered validation

- HID output calls currently use synchronous APIs. A renewable lease cannot interrupt a blocked HID call. Design and test bounded, cancellable I/O and distinguish request completion from verified physical stop.
- A failed cleanup currently ends the session but is not a persistent device-wide fault latch. Verify that a subsequent session or control command cannot reactivate the device until explicit safe recovery. Review repeat Open, range-lock maintenance, profile operations, detach and EmergencyStop.
- Review graceful shutdown separately from abrupt process termination. A watchdog inside a terminated broker cannot execute; do not assume closing a HID handle stops motor torque.
- Design an explicit, isolated, one-shot powered lab test with an independently enforced absolute deadline, fixed conservative force limit, no range-lock/condition effects or control endpoint, explicit recovery and an independent physical power cutoff.
- Only proceed with the wheel secured, its sweep unobstructed, and a readily accessible power disconnect. Do not hold the wheel or place hands within its travel during fault tests. Never rely on the software under test as the sole emergency stop.
- Record actual motor behavior separately from USB/IPC acknowledgement and cleanup timestamps. A successful HRESULT is not evidence that torque reached zero.

No powered test is authorized by this document. Do not merge or deploy this draft until code review and hardware-free regression checks are complete.
