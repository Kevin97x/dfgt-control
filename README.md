<p align="center">
  <img src="assets/dfgt-control.svg" width="112" height="112" alt="DFGT Control steering wheel icon">
</p>

# DFGT Control

Modern, HVCI-compatible force feedback and native profile control for the
Logitech Driving Force GT on Windows 10 and Windows 11.

DFGT Control removes the need for Logitech's legacy kernel filters. It keeps the
wheel on Microsoft's signed HID stack and implements DirectInput force feedback
in user mode. No custom kernel driver, browser, telemetry or network service is
used.

> Experimental community project. Not affiliated with or endorsed by Logitech.
> Keep a backup and read the migration steps before removing legacy drivers.

## Features

- x86 and x64 DirectInput force feedback;
- constant, ramp, periodic, spring, damper, inertia, friction and custom effects;
- 40–900° operating range with a bounded dynamic boundary;
- native tray agent and WPF profile editor;
- automatic profiles selected by exact game executable path;
- force fail-safe when a game disconnects or crashes;
- compatible with Windows Memory Integrity/HVCI;
- backup-first migration and manifest-guarded uninstall.

## Language

English is the default language for the application, tray agent, diagnostic
messages and project documentation. Keep stable profile IDs, protocol fields
and user-defined profile names unchanged. The original built-in desktop name
is recognized for compatibility with existing profile files. Windows-owned
system dialogs may follow the operating system language.

## Supported hardware

The first release supports the Logitech Driving Force GT:

```text
USB VID_046D&PID_C29A
```

Other wheels are not supported yet, even if they use similar Logitech
protocols.

## Install

1. Download the ZIP and `.sha256` file from the latest GitHub release.
2. Verify the checksum:

   ```powershell
   Get-FileHash .\DfgtControl-v0.1.0-win.zip -Algorithm SHA256
   ```

3. Install the .NET 10 Desktop Runtime (x64) for the WPF profile editor, if not already installed.
4. Extract the ZIP.
5. Open an elevated PowerShell in the extracted directory.
6. Back up the existing Logitech stack:

   ```powershell
   $backup = .\scripts\Backup-LogitechLegacyStack.ps1 |
     ConvertFrom-Json
   ```

7. Install DFGT Control:

   ```powershell
   .\scripts\Install-DfgtFfb.ps1 -Confirm:$false
   ```

8. Follow [the migration guide](docs/MIGRATION.md) before removing Logitech
   packages or enabling Memory Integrity.

The initial releases are unsigned community builds. Windows may show an
unknown-publisher warning. Never disable Memory Integrity or Secure Boot to run
DFGT Control.

## Build from source

Requirements:

- Visual Studio 2022 Build Tools with C++ desktop workload;
- Windows SDK;
- CMake 3.24 or newer;
- .NET 10 SDK.

```powershell
git clone https://github.com/Kevin97x/dfgt-control.git
cd dfgt-control
.\tools\Build-Release.ps1 -Version 0.1.0-dev
```

Build output and a redistributable ZIP are written to `artifacts`.

## Safety model

The broker is the only process that writes HID reports. Force and range values
are bounded, IPC is local and restricted to the current Windows user, and loss
of the DirectInput client triggers `StopAll`. See
[the architecture and threat boundaries](docs/ARCHITECTURE.md).

Physical effect tests are never run automatically. They require a person at the
wheel and explicit execution.

### Mixed effects and profiles in this development branch

A spring, damper or friction effect can remain active when a constant
or periodic effect ends. Damper and inertia share one hardware slot.
The most recently started eligible effect takes priority until it stops
or expires. A profile change can remain pending while force or the
steering boundary is active. The tray agent rechecks the foreground
application before applying a deferred profile. Exiting the agent
detaches the device and invalidates the current game session. Close
the game first. See [effect ownership](docs/ARCHITECTURE.md#effect-ownership)
for details and limitations.

The configured 40–900 degree range remains available. The additional
software boundary requires an active force lease. An idle game connection
alone cannot turn the boundary motor force back on after a stop. Physical
direction and feel still need validation on the reference wheel.

## Project status

The upstream project reports validation on a physical DFGT with:

- Microsoft `HidUsb`/`input.inf` binding;
- HVCI and VBS running;
- x86 and x64 DirectInput clients;
- client-crash fail-safe;
- dynamic operating range;
- independent periodic-effect gain;
- native UI, agent recovery and installed runtime.

These are upstream results, not validation of this fork. Fork builds require
independent Windows and hardware validation before release. Compatibility
reports are welcome.

## Contributing and security

Read [CONTRIBUTING.md](CONTRIBUTING.md) before opening a pull request. Report
security issues using [SECURITY.md](SECURITY.md), not a public exploit issue.

Protocol references are documented in
[PROTOCOL-SOURCES.md](PROTOCOL-SOURCES.md). No Logitech binaries, firmware or
SDK files are redistributed.

Licensed under the [MIT License](LICENSE).
