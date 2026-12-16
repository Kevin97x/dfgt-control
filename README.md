<p align="center">
  <img src="assets/dfgt-control.svg" width="128" height="128" alt="DFGT Control logo">
</p>

<h1 align="center">DFGT Control</h1>

<p align="center"><strong>A modern Windows force-feedback stack for the Logitech Driving Force GT.</strong></p>

<p align="center">
  <a href="https://github.com/Kevin97x/dfgt-control/releases"><img alt="Releases" src="https://img.shields.io/github/v/release/Kevin97x/dfgt-control?include_prereleases&amp;label=release&amp;color=35b88b"></a>
  <img alt="Development status: Alpha" src="https://img.shields.io/badge/status-alpha-orange">
  <img alt="Windows 10 and 11" src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D4">
  <img alt="Architecture: x86 and x64" src="https://img.shields.io/badge/DirectInput-x86%20%7C%20x64-64748b">
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-35b88b"></a>
</p>

<p align="center">
  <a href="https://github.com/Kevin97x/dfgt-control/releases">Downloads</a> ·
  <a href="#getting-started">Getting started</a> ·
  <a href="#development">Development</a> ·
  <a href="https://github.com/Kevin97x/dfgt-control/issues">Report an issue</a>
</p>

---

## Overview

DFGT Control gives the Driving Force GT a modern, local Windows control stack without requiring Logitech's legacy kernel filters. It uses Microsoft's signed HID stack and a user-mode DirectInput force-feedback implementation, with a native tray agent and profile editor.

This community-maintained fork focuses on safer driver migration, compatibility with modern Windows security features, predictable force feedback and reproducible testing. It is an experimental alpha project, not an official Logitech product.

## Features

| Area | Capability |
| --- | --- |
| Force feedback | DirectInput x86/x64; constant, ramp, periodic, spring, damper, inertia, friction and custom effects |
| Steering | Adjustable 40–900° operating range and dynamic boundary |
| Profiles | Desktop and per-game profiles matched by executable path |
| Windows integration | Native tray agent and WPF profile editor |
| Security | Designed for Memory Integrity (HVCI); no custom kernel driver, telemetry or network service |
| Migration | Backup-first workflow and manifest-guarded uninstall |
| Safety | Local broker, bounded command values and client-loss stop handling |

These describe implemented or intended capabilities of the project, not a guarantee of compatibility with every game, system or wheel.

## Supported hardware

| Device | USB hardware ID | Status |
| --- | --- | --- |
| Logitech Driving Force GT | `VID_046D&PID_C29A` | Target device (native mode) |

Other wheel models are not currently supported. Windows 10 and Windows 11 are the target operating systems; individual Windows builds and games require validation.

## Getting started

> [!WARNING]
> Alpha software. Back up the existing Logitech stack before changing driver packages. Do not disable Secure Boot or Memory Integrity to install this project. Read the migration and rollback instructions before removing any legacy drivers.

1. Open [GitHub Releases](https://github.com/Kevin97x/dfgt-control/releases) and choose an available build. Read its release notes and requirements.
2. Download its ZIP and corresponding SHA-256 checksum file, if provided.
3. Verify the archive using PowerShell (replace the example path with the downloaded ZIP name).

   ```powershell
   Get-FileHash -LiteralPath ".\DfgtControl-v0.1.0-win.zip" -Algorithm SHA256
   ```

   Compare the result against the published checksum. Do not proceed if the values differ.
4. Install the .NET Desktop Runtime required by that release, if necessary.
5. Extract the archive and open an elevated PowerShell in its directory.
6. Back up the legacy installation before making changes:

   ```powershell
   $backup = .\scripts\Backup-LogitechLegacyStack.ps1 | ConvertFrom-Json
   ```

7. Follow [the migration guide](docs/MIGRATION.md) and the release-specific instructions. The installation entry point is:

   ```powershell
   .\scripts\Install-DfgtFfb.ps1
   ```

Initial community builds may be unsigned and Windows may display an unknown-publisher warning. Test input and recovery before removing any existing driver packages.

## Architecture

```text
Game / DirectInput
        |
        v
User-mode FFB provider ---- local IPC ---- FFB broker ---- Windows HID ---- DFGT
                                              ^
                                              |
                                  Tray agent / profiles
```

See [Architecture](docs/ARCHITECTURE.md) for the design and trust boundaries. Physical effect tests require explicit execution, a person present at the wheel and an independent means of disconnecting motor power. A successful software stop response does not prove that the physical motor stopped.

## Development

The [main branch](https://github.com/Kevin97x/dfgt-control/tree/main) is the default project landing page. [Develop](https://github.com/Kevin97x/dfgt-control/tree/develop) contains ongoing engineering and may differ from packaged releases.

### Build from source (develop)

Requirements:

- Visual Studio 2022 Build Tools with the Desktop development with C++ workload
- Windows SDK
- CMake 3.24 or newer
- .NET 10 SDK for this branch

```powershell
git clone --branch develop https://github.com/Kevin97x/dfgt-control.git
cd dfgt-control
.\tools\Build-Release.ps1 -Version 0.1.0-dev
```

Build output and redistributable ZIPs are written to `artifacts`. Follow the requirements of the checked-out branch, not those of a different release.

### Fork development status

| Workstream | Status |
| --- | --- |
| English UI, agent and shared icon | Integrated on develop |
| .NET 10 migration | Integrated on develop |
| Isolated software watchdog | Disconnect and lease-expiry scenarios exercised on a reference wheel with motor force suppressed |
| Broker stop-error handling | In review |
| Physical fail-safe and broker-crash validation | Pending |
| Game compatibility and release qualification | Ongoing |

Upstream validation is useful prior evidence, but is not independent validation of this fork. Track ongoing work in [pull requests](https://github.com/Kevin97x/dfgt-control/pulls) and [issues](https://github.com/Kevin97x/dfgt-control/issues).

### Language

English is the default for the application, tray agent, diagnostics and documentation. Preserve stable profile IDs, protocol fields and user-defined names. Existing desktop profile names remain recognized for compatibility; Windows-owned dialogs may follow the OS language.

## Documentation

| Resource | Purpose |
| --- | --- |
| [Migration guide](docs/MIGRATION.md) | Backup, installation, legacy migration and rollback |
| [Architecture](docs/ARCHITECTURE.md) | Components, IPC and trust boundaries |
| [Protocol sources](PROTOCOL-SOURCES.md) | Research and protocol references |
| [Contributing](CONTRIBUTING.md) | Development and contribution guidelines |
| [Security policy](SECURITY.md) | Responsible reporting of security issues |

## Credits and license

DFGT Control is a fork of the [original DFGT Control project by tears-mysthrala](https://github.com/tears-mysthrala/dfgt-control). Thanks to the original author and all upstream and fork contributors. The original copyright and MIT license are retained.

Maintained in this fork by [Kevin97x](https://github.com/Kevin97x) and community contributors.

No Logitech binaries, firmware or SDK files are redistributed. Logitech and Driving Force GT are trademarks of their respective owners; this project is not affiliated with or endorsed by Logitech.

Licensed under the [MIT License](LICENSE).

<p align="center"><sub>Community maintained · Open source · Built for the Driving Force GT</sub></p>
