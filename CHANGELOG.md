# DFGT Control changes

## Alpha 4 development preview — unreleased

- The broker can interrupt control-pipe waits during shutdown. A blocked
  response has a one-second wait budget. Synchronous HID remains a limit.
- A separate, unpackaged [no-force rehearsal](docs/FFB-QUALIFICATION.md)
  exercises a simulated lease. No powered test mode is included.
- [Windows setup](docs/SETUP.md) adds an experimental graphical workflow,
  version refresh, verified repair and Windows Installed Apps removal. It is
  separate from the normal ZIP. Keep the existing independent backups.
- Brokers launched by the agent follow its process lifetime. Manual
  brokers remain independent. Quitting cannot interrupt blocked HID I/O.
- Opening the profile editor no longer starts a stopped agent. Use **Start
  agent** deliberately after checking device safety. Existing logon
  registration is unchanged. An agent process alone cannot establish
  that the wheel is connected or safe.
- The tray agent reads profiles without moving or replacing files.
  Invalid or inaccessible startup settings block automatic broker launch.
  A failed reload keeps the previous settings in memory. Both components
  enforce a 1 MiB limit and unique profile IDs.
- Invalid profiles disable editing. A successful replacement retains
  the preceding file as `profiles.json.previous`. A saved profile can
  remain pending until active output stops.
- The optional WinMM input monitor shows steering and both pedals while
  the editor is active. It samples at most once per 50 ms and hides stale
  values. It cannot change Windows calibration or qualify input latency.
- Package checks verify the completed ZIP, manifest and checksums.
  The development CI definition also exercises setup maintenance on
  disposable Windows. Local fixture checks do not qualify a release.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| Agent stopped after an unexpected disconnect | Keep motor power disconnected. Review broker fault and stop evidence before considering a restart. |
| No matching input device | The preview requires exactly one native WinMM 046D:C29A with three full-range axes. Generic identifiers, compatibility mode or multiple wheels prevent display. |
| Non-neutral first sample | Allow warmup and compare released controls. A single sample is insufficient for calibration. WinMM and DirectInput pedal slots differ. |
| Editing disabled | Preserve the original and previous profile files. Inspect schema, access rights, IDs and parameter limits. Do not delete the original to bypass validation. |
| Setup declines repair or removal | Verify ownership and all five runtime hashes. Preserve recovery evidence and consult the [setup guide](docs/SETUP.md). |

## Roadmap and release gates

1. Review the broker shutdown change, rehearsal code and physical test
   plan independently. Validate the monitor and no-force sequence under
   separate motor-off authorization.
2. Exercise setup on disposable Windows, including interrupted operations,
   an actual previous version, per-user preservation and UAC refusal.
3. Establish an independent physical cutoff and verified recovery before
   any powered proposal. Keep idle gating, precise timing, report
   suppression and overlapped HID isolated until their gates are met.
4. Compare OEM behavior and representative x86/x64 games, measure input
   and force timing separately, then review the release checklist.

## Alpha 3 candidate reference

Commit `67e1324`, draft PR #39, hosted build #126. The owner reports a
verified installed candidate with the Microsoft HID stack. The physical
button 11 defect predates this work. Physical torque,
broker-crash stopping and game compatibility are open qualifications.
