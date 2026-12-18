# AGENTS.md — DFGT Control

## Mission and durable requirements

Develop a modern, secure, stable, efficient Windows 11 replacement for the
obsolete Logitech Driving Force GT stack. Keep the native USB identity
046D:C29A, signed Microsoft HID binding, Secure Boot, VBS and HVCI/Memory
Integrity. No custom kernel driver, virtual wheel identity, cloud dependency,
telemetry, or external runtime network service. Preserve original hardware
capabilities, 40–900 degree range, x86/x64 DirectInput FFB and OEM-compatible
default behavior. Maintain MIT licensing and upstream attribution; do not
redistribute Logitech proprietary binaries, SDKs or firmware. UI, code,
diagnostics and public documentation are English; communicate with Kevin in Dutch.

Quality, correctness, stability, security and measured performance take
precedence over speed of delivery. Avoid speculative features, unnecessary
abstractions, and a long series of tiny commits. Prioritize a working,
validated milestone, not endless lab prototypes.

## Personal-use scope and acceptance criteria

The primary target is Kevin's own DFGT and Windows 11 PC, not an enterprise
or commercial driver platform. Professional engineering quality is mandatory;
unnecessary engineering complexity is not. Prefer idiomatic C++, C# and
PowerShell, RAII, explicit ownership, modular interfaces, deterministic cleanup,
strict error handling and minimal justified dependencies. Avoid arbitrary sleeps,
benchmark shortcuts, duplicated logic and speculative frameworks.

A responsive graphical configuration application and graphical installer AND
uninstaller are mandatory. Retain the existing WPF architecture unless a
replacement has a demonstrated benefit. Require install, upgrade, repair,
removal, UAC, Windows Installed Apps registration, progress,
clear errors, persistent maintenance logs, integrity checks and profile retention.
Normal use must not require manual PowerShell. These are requirements, not claims
that all features already work. Reject connected C294/C29A devices and active
runtime processes during maintenance; never forcibly terminate them as a shortcut.

Prioritize measured input and FFB latency, jitter, CPU and memory efficiency.
Use reproducible baselines and median/p95/p99 where meaningful; compare with
legacy Logitech software only when safe and feasible. Keep diagnostics and
experimental optimizations opt-in until validated. Never trade safety or
correctness for latency. Avoid generic transaction frameworks, speculative
hardware support and public release infrastructure without a concrete need.

Do not implement version rollback, automatic version snapshots, uninstall reversal,
or a general recovery framework. Keep scoped ownership checks, safe failure handling,
profile retention and existing migration evidence; never delete existing backups.
Remove the obsolete rollback UI, implementation and dedicated tests together.
Retain normal install, upgrade, repair and graphical uninstall tests.

Roadmap: finish simple graphical maintenance; approved physical
FFB validation; actual owner game compatibility; measured performance tuning;
code review and regression tests; stable personal-use build. Completion requires
reliable input and FFB, tested games, measured performance, secure Windows
configuration, graphical maintenance, preserved profiles and no known critical
safety or stability defects. Existing hardware approval gates remain mandatory.

## Feature completeness

Do not ship half-finished features, placeholder controls, dead menu entries,
stub implementations or unsupported promises. Finish each retained feature
end to end, including error handling, UI integration, documentation and relevant
regression tests. Remove abandoned features and their obsolete code, resources,
tests and documentation together. Experimental work must remain isolated from
normal use until validated. A green build alone is not feature acceptance.
Incomplete development work may exist on the review branch but must not be
presented as a finished personal-use build. Prefer fewer complete features
and coherent milestones over a larger unfinished feature set.

## Read before working

Read docs/DEVELOPMENT_HANDOFF.md for current status and next tasks, then
README.md, CONTRIBUTING.md, SECURITY.md, PROTOCOL-SOURCES.md,
docs/ARCHITECTURE.md, docs/PERFORMANCE.md, docs/broker-failsafe-validation.md,
docs/VERIFICATION_TESTS.md and relevant source/tests. Review MIGRATION.md
and PUBLIC_RELEASE.md before touching installation or release paths.
Current source and actual logs override outdated prose; explicitly identify
discrepancies. PR #39 contains the detailed dated evidence.

## Workspace and Git

Repository: Kevin97x/dfgt-control. Active draft PR #39 into develop from
fix/broker-failsafe-hardening. Work only in the selected review workspace;
the original checkout and installed reference build must remain untouched. Review
checkout may be detached. Inspect git status, HEAD, worktrees, remote and
branch tip before modifying anything. Do not discard local changes, reset
hard, clean untracked files, force push, or silently change branches.
If a local branch is already checked out elsewhere, do not move it; use
the current review worktree with an explicit, reviewed branch strategy.
Keep existing user changes separate. Never edit main/develop directly or
merge, tag, publish, release, install or deploy without explicit approval.
Make coherent local commits only within approved scope. Obtain approval
before push (or use a specific user-approved push policy limited to this
feature branch); never force push. Recheck remote tip to avoid overwriting
concurrent work. Keep PR draft until gates are met. Do not include generated
build files, binaries, private device paths, secrets or personal logs.

## Independent local development workflow

Use native Windows PowerShell, MSVC 2022 Build Tools, CMake 3.24+, Windows
SDK and .NET 10 SDK. Read source first, implement a coherent change,
run targeted tests and review the diff, then run relevant x86 and x64
regressions before a grouped commit/push. Fix build/test failures locally
rather than repeatedly consuming hosted CI. Do not ask Kevin to copy
terminal output that you can read yourself. Ask only for meaningful
decisions, approval gates, inaccessible hardware or physical observations.
Be transparent about failures, assumptions, and untested behavior.
No unrelated refactors. Keep test assertions strict and do not skip tests
to obtain a green build. Verify CI conclusion AND relevant log evidence.

From repository root, typical full non-installing validation:
```powershell
git status --short --branch
cmake -S .\ffb-driver -B .\ffb-driver\build-x64 -A x64
cmake -S .\ffb-driver -B .\ffb-driver\build-x86 -A Win32
.\tools\Build-Release.ps1 -Version 0.1.0-local
```
Check exit codes. Build-Release runs native tests, PowerShell regression
tests, COM smoke activation and package staging. No-wheel checks are
hosted-runner-only. Test-InstallLifecycle.ps1 is for disposable hosted
Windows, not Kevin's live PC. Verify test definitions before running any
unfamiliar executable. Never run old hardware pulse/hold smoke modes.
Use targeted CMake builds/CTest in iteration; full build before push when
appropriate. No local installation required for normal development.

## Hardware and system authority — hard gates

The user granted local development assistance, not uncontrolled operation
of a motor or modification of Windows. Read-only inspection, source edits,
hardware-free builds/tests in the project are normal work. Do not request
administrator permissions or expand sandbox scope merely for convenience.
Never disable Secure Boot, HVCI/VBS, Defender or other protections, alter
driver signing policy, change system-wide timer resolution/real-time priority,
or modify unrelated drivers/apps (including G HUB). No registry writes,
driver migration/removal, installation, service changes or persistent
configuration changes without separately scoped explicit approval and a safe recovery plan.

Before ANY test that opens or writes to the physical wheel, obtain
current-session human confirmation that external motor power is disconnected,
the steering sweep is clear, games/other wheel clients are closed, and no
other broker is running. Read-only native discovery is allowed with scope
approval. Do not infer the power state from USB presence, software flags
or old logs. Do not automatically switch USB mode, unplug/replug, kill
unrelated processes, or replay uncertain output. Use only reviewed,
isolated no-force modes for approved hardware diagnostics. No-force
permits real stop/range reports; it is not electrical isolation.
Do not start a normal broker or use --timing / --diagnostics as a substitute
for no-force. No powered FFB, unattended motor motion, physical crash tests
or force limit increases. A separate human-approved physical test plan with
independent physical power cutoff, conservative limits and bounded duration
is required before powered validation. Never bypass these requirements
for performance or convenience.

## Engineering boundaries

Keep broker as sole HID writer; preserve exact IPC version/layout,
sequence/ack semantics and SID access restrictions unless a deliberate
versioned design is approved. Treat device data, IPC and game effects as
untrusted. Preserve stop/cleanup, cancellation drain, sticky fault latch,
lease (350 ms), heartbeat (100 ms), range bounds, and no-force allowlist.
Do not weaken stop semantics or silently retry ambiguous writes. Distinguish
host acknowledgement from physical response; process-local fault state is
not persistent. Do not claim release readiness from hosted tests alone.
Keep experimental fast-start, idle scheduler and overlapped HID transport
isolated until correctness, security, effect fidelity and hardware gates
are satisfied. Avoid optimizing a benchmark-specific shortcut into a
production path without general semantics and regression coverage.

## Evidence and completion

Record commit, architecture, toolchain, actual commands, results, errors,
hardware conditions and limitations in existing documentation/PR.
Update docs/DEVELOPMENT_HANDOFF.md at major milestones, not every tiny
change. Separate synthetic IPC, application-visible input, provider COM
calls, broker processing/ACK, HID completion and physical response.
No false performance or game-compatibility claims. Explain incomplete
tests explicitly. Maintain public-facing documentation and release notes
when behavior actually changes. Present a short summary in Dutch, with
next concrete step and any human approval needed.
