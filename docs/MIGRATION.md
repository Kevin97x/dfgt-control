# Migration from Logitech Gaming Software

**STOP:** The historical install/removal examples below are not authorization
for migration on the audited reference PC. Follow the isolated alpha gate
first. The original Logitech installation remains untouched.

Migration changes kernel driver packages and should be treated as a reversible
system operation.

## Current release gate: isolated physical alpha first

The reference PC has a native revision 1322 USB/HID parent-child pair.
Both nodes currently use Logitech 5.9.129.0. USB has the WmHidLo lower
filter; HID uses WmFilter and the Microsoft hidgamepad.inf extension.
PnPUtil reports Microsoft Windows as signer for these compatible nodes:

| Node | INF / section | Matching ID | Rank |
| --- | --- | --- | --- |
| USB | input.inf / HID_Inst | USB\\Class_03 | 0x00ff3205 |
| HID game controller | input.inf / HID_Raw_Inst | HID_DEVICE_SYSTEM_GAME | 0x00ff1003 |
| HID generic | input.inf / HID_Raw_Inst | HID_DEVICE | 0x00ff1005 |

The OEM rank is 0x00ff0001 for both nodes; candidate availability is not
proof that a rebind will work or persist. Secure Boot is enabled and VBS
is running, but HVCI is not running on the reference installation.
The cause of absent HVCI has not been established.

### Track A: clean Windows physical alpha (first)

1. Use a separate, explicitly disposable SSD in the same PC. Back up
   important data independently, retain any BitLocker recovery keys
   securely, and shut down before disconnecting existing storage.
   Physically disconnect all normal system/data drives for the experiment.
   Verify the target SSD identity and that its contents may be erased.
   Use official Windows installation media. Do not clear the TPM,
   disable Secure Boot, change storage controller mode, or bypass Windows
   requirements. Do not erase any disk without explicit operator approval.
2. Install a supported Windows 11 x64 build and trusted platform drivers.
   Record the exact OS build, USB port, driver versions and security state.
   Keep the wheel disconnected from USB and motor power initially.
   Do not install legacy Logitech software. Keep the environment separate
   from personal accounts, data and unnecessary software.
3. Before any driver experiment, confirm Secure Boot and VBS are active
   and Win32_DeviceGuard SecurityServicesRunning contains 2. If HVCI
   cannot be enabled through the supported Windows Security UI, stop and
   investigate incompatible drivers; do not weaken security to proceed.
   Save a recoverable image of the clean test SSD if possible. Verify
   the original system disk can still boot independently when testing ends.
4. With wheel motor power disconnected, if USB-only enumeration is
   supported by the device, inspect the present hardware and compatible
   inbox drivers using the existing read-only diagnostics. If it does
   not enumerate, stop for a separately approved controlled power-up.
   Do not assume a clean host exposes C29A without native-mode switching.
   If a compatibility PID, unexpected driver, filter, or ambiguous
   device pair appears, stop; no automatic mode switch or forced binding.
5. Confirm native Microsoft USB and game-controller HID bindings, parent
   relation, no legacy wheel filters, and persistent security state.
   Check axes, pedals and buttons without starting our broker. Record
   the result, including reconnect/reboot behavior.
6. Only after explicit approval and source/package verification, install
   the reviewed alpha on the disposable system with the wheel disconnected.
   Start with OEM behavior and all experimental force optimizations off.
   Review agent/broker startup before applying motor power. Make separate
   authorization checkpoints for powered calibration and low-force
   tests. Keep the wheel clear of obstructions and keep power disconnect
   accessible. Stop immediately for unexpected motion, abnormal sound,
   heat, input loss, driver faults or lease/stop failures.
7. Validate installed file ownership, COM registration in both bitnesses,
   HVCI status, input, 900-degree range and bounded force effects.
   Record actual timing and fail-safe behavior before increasing force
   or testing games. Test uninstall and recover the test SSD as needed.
   No physical pass or release is inferred from CI.

### Track B: package-preserving legacy migration (separate)

A clean alpha pass does not prove that the existing Logitech stack can
be migrated or restored. Validate the original stack and device-specific
binding on an independently recoverable Windows test installation, using
its own backups and trusted vendor media. Do not install blocked drivers
or disable security to create a baseline. If the original stack cannot
be reproduced under the test security policy, report that limitation.
Recheck old filters and services, USB/HID topology after each approved
change, persistence across unplug/reboot, and unrelated Logitech devices.
Existing package-removal refusal gates remain in force. Do not delete
historical C294 or virtual-device records to circumvent those gates.
Only a validated end-to-end migration/rollback and separate operator
approval can authorize reference-PC changes.

Official guidance:
- https://support.microsoft.com/en-us/windows/deployment/install-upgrade/reinstall-windows-with-the-installation-media
- https://support.microsoft.com/en-us/windows/security/encryption/find-your-bitlocker-recovery-key
- https://learn.microsoft.com/en-us/windows/security/hardware-security/enable-virtualization-based-protection-of-code-integrity

## Read-only inventory

Run the inventory before changing any driver packages, preferably with the wheel
connected and the normal peripherals present:

```powershell
.\scripts\Get-LegacyMigrationInventory.ps1
```

The report identifies wheel-bound OEM packages and possible legacy WmBEnum
root-bus packages separately from unrelated G HUB packages. OEM numbers vary
between machines. Shared bindings, ambiguous evidence and HidHide are
reported for manual review. The inventory never authorizes removal, and cannot
rule out unbound packages or indirect dependencies. Redact device instance
IDs before sharing the JSON publicly.

The existing removal script does not yet support automatic legacy bus removal;
do not add a bus package manually to its backup manifest.

## Legacy Virtual Bus diagnostic report

With the original wheel installation and normal peripherals still connected,
run from elevated 64-bit PowerShell:

```powershell
.\scripts\Get-LegacyBusDiagnostics.ps1 |
  Set-Content -LiteralPath "$HOME\DFGT-legacy-bus-report.json" -Encoding utf8
```

This report captures PnP relations, services, stacks, matching drivers,
legacy service configuration and direct dependents, and HID class filters.
Review errors and nonzero exit codes rather than treating them as evidence
that dependencies are absent. It does not modify the system and does not
authorize deletion. Do not publish unredacted device IDs or service paths.
Automatic bus removal remains disabled pending physical review and a tested
recovery procedure.

### Historical device and package evidence

A physical audit revealed disconnected C294 wheel identities and disconnected
WmVirHid children of the old root bus. CIM-based candidate enumeration alone
did not show these. The extended report includes historical identities and
raw global PnP and driver-store output (schema 2). Review locally and redact
unrelated device details before sharing.

- C294 is a shared compatibility PID, not exclusive proof of a Driving Force GT.
- Check all three original INF families: wmjoyhid.inf, wmvirhid.inf and wmbenum.inf.
  OEM numbers vary by machine.
- A zero service-dependent count does not rule out PnP child devices.
- Do not use the current wheel-only migration on a system with additional
  C294 bindings or legacy virtual HID children until scoped backup, recovery,
  and native-mode initialization have been validated.
- Keep the C29A-only removal scope; do not broaden it merely because C294
  records appear disconnected. Do not force package or device removal.

### Export all three legacy packages (experimental)

Run the package export from elevated 64-bit PowerShell 7. The DISM inventory
is executed in a separate, profile-free Windows PowerShell 5.1 process to
avoid PowerShell 7 module/COM registration compatibility failures. A failed
child process or invalid response stops the export before any package is
copied; no execution policy or security settings are changed.

The separate package-only export uses structured DISM inventory to identify
exactly one Logitech 5.9.129.0 package for each original INF family, including
packages without connected devices. It uses PnPUtil's export operation, checks
required files and the original INF hash, and records file lengths and SHA256
hashes in a separate package-export manifest. No removal or restore is
authorized by that manifest. Missing, duplicate or untested package identities
are refused. Keep this archive local; do not redistribute vendor binaries.

Recheck an existing package-only archive independently using
`Test-LegacyPackageExport.ps1 -BackupDirectory <archive path>` in PowerShell 7
on the same Windows computer, account and build. It checks all required
files, INF hashes, recorded file lengths and SHA256 hashes, and refuses
unexpected files or reparse points. It never uses manifest file paths as
filesystem inputs and never grants removal or restoration authorization.
A matching manifest is not proof of authenticity.

This export does not replace the existing wheel/registry backup or an
independent system backup. The real export and recovery must be verified
on Windows before migration; the current automated tests use synthetic files.

## Alternative: device-specific binding investigation (read-only)

The original wheel INF supports other Logitech wheel identities, including
C294 variants. Removing the shared package is not the preferred first
experiment. Investigate selecting the signed Windows inbox driver only
for the exact present C29A USB/HID nodes, while leaving original packages,
historical nodes and G HUB untouched. Microsoft documents device-specific
driver installation via DiInstallDevice; this investigation does not call
it or select a driver. See:
https://learn.microsoft.com/en-us/windows-hardware/drivers/install/using-device-installation-functions

Build the standalone DfgtDeviceBindingCandidates target (x64) and run it
with the native wheel connected. It enumerates local compatible driver
nodes using SetupAPI, including normally excluded PnP candidates, and
reports current INF/section/matching ID, candidate INF/section/provider
and rank. No instance suffixes are printed. It never calls installation,
removal, device restart, registry writes or HID output functions.
The temporary device information set is released. Exit code 2 means the
expected one USB plus one HID node was not observed; code 1 means an API
or inventory error. Neither a matching name/provider nor rank proves
signature, suitability, correct parent relation or future binding
persistence. CI runs only the no-wheel enumeration path on hosted Windows.

Before any actual rebind, establish exact physical USB/HID relationship,
signed candidate identity, filter cleanup, security policy compatibility,
reboot/replug persistence and a tested independent system recovery path.
A package-preserving rebind may still leave old services loaded or
reinstall the highest-ranked legacy driver when reconnecting. The current
HVCI verifier intentionally still rejects running legacy services.
Do not bypass the existing package removal gate or disable security.

## Before migration

- Confirm the device is exactly `VID_046D&PID_C29A`.
- Disconnect unrelated Logitech gaming devices.
- Create a Windows restore point or equivalent system backup.
- Run the project backup script from an elevated PowerShell.
- Keep keyboard and mouse access available.

```powershell
$backup = .\scripts\Backup-LogitechLegacyStack.ps1 |
  ConvertFrom-Json
```

Disconnect the wheel from USB and power. Use the extracted release ZIP with its
manifest and verify the published ZIP checksum through a trusted channel.
Preview installation before applying it:

```powershell
.\scripts\Install-DfgtFfb.ps1 -WhatIf
.\scripts\Install-DfgtFfb.ps1 -Confirm:$false
```

Reconnect only after installation completes. The installer accepts the default
Program Files location only and refuses to overwrite a nonempty directory.
The internal `-Repair` mode is reserved for an existing verified installation;
it preserves the initial registry backup reference. Custom paths and direct
installation from build folders are no longer supported. These checks are not
authentication of the publisher or proof of transactional rollback.

Test input and force feedback before removing anything.

## Remove only the audited legacy stack

The removal script now performs a conservative all-device PnP gate before
previewing removal and again before each deletion. Any present or historical
C294 USB/HID identity or legacy WmVirtualDevice child blocks wheel-only
migration, even when unplugged. A failed, empty or malformed inventory is
also a refusal. This gate intentionally does not distinguish whether a C294
record belongs to this physical wheel. Do not remove historical device
records just to pass the gate. The existing CIM package evidence checks
remain in place; this additional check does not establish exclusive
bindings for all possible devices or prove recovery. Actual migration on
the audited physical configuration remains blocked pending scoped recovery.


The removal script is deliberately narrow and still supports wheel-only
packages, not the legacy root-bus package. It validates the current published
INF against the backup hash, checks recorded and current device bindings,
checks backup and replacement files, and rechecks the wheel before deletion.
An absent or ambiguous binding causes a refusal, not a forced removal. These
checks do not prove that no indirect dependencies exist.

Disconnect the wheel before removal. The script refuses to continue while a
DFGT is present and refuses to remove a package shared by another device.
Use the read-only preview first. Windows may refuse deletion of a package still
in use; do not bypass the refusal with forced removal.

```powershell
.\scripts\Remove-LogitechLegacyStack.ps1 -BackupDirectory $backup.backupDirectory -WhatIf
```

```powershell
.\scripts\Remove-LogitechLegacyStack.ps1 `
  -BackupDirectory $backup.backupDirectory `
  -Execute `
  -Confirm:$false
```

Reboot, reconnect the wheel and verify that both nodes use Microsoft drivers:

```powershell
Get-PnpDevice -PresentOnly |
  Where-Object InstanceId -match 'VID_046D&PID_C29A'
```

## Enable Memory Integrity

Prefer the Windows Security user interface. The included script exists for
repeatable local testing, but changing security policy should be an explicit
administrator decision.

After reboot:

```powershell
.\scripts\Verify-HvciStack.ps1
```

## Verify backup before rollback

The backup script records the Windows build, account, computer, hashes of exported driver files, and both machine and per-user DFGT registry exports (or their recorded absence). It checks the export automatically. To repeat the read-only verification:

```powershell
.\scripts\Test-LegacyBackup.ps1 -BackupDirectory $backup.backupDirectory
```

A successful check establishes consistency with the recorded manifest only. It is not proof of authenticity, safe registry import, or a working restore. Keep an independent system backup. The legacy bus is still outside this procedure. Old backups without the new evidence must be recreated before migration. Never bypass Windows security policy to restore an incompatible driver.

## Rollback planning (read-only)

After both backup types have been captured, run
`Get-LegacyRecoveryPlan.ps1 -PackageBackupDirectory <package archive> -RegistryBackupDirectory <wheel snapshot>`
from elevated 64-bit PowerShell 7. Both existing verifiers must succeed.
The plan cross-checks the wheel package files across both archives and compares
the current structured driver store inventory and published INF hashes.
Changed OEM numbers are not a conflict when the original family, provider,
version and INF hash match. Missing packages are candidates for a separately
reviewed isolated recovery test; conflicting or duplicate families require
manual investigation. No driver is staged or removed and no registry key is
changed. The plan does not certify installed binary integrity or authorize
restoration.

Actual recovery must be tested separately, including root-device recreation,
filter bindings, COM registration and device input. Keep the original vendor
installer and a tested independent system recovery image. Do not weaken
Windows security settings to make old drivers load.

## Isolated package restaging (experimental)

The default invocation of `Restore-LegacyPackageStaging.ps1` with both backup
directories is read-only. It selects only missing original INF families and
validates exact archive INF paths. Matching installed packages are not
overwritten. Execution requires explicit Execute and IsolatedRecoveryTest
switches and confirmation; these are operator assertions, not proof that
the machine is isolated. Do not execute on the reference physical PC yet.
Use a disposable Windows test environment with its own verified backups
and independent recovery image. The script rechecks the complete plan
after confirmation, requires the wheel disconnected and uses the fixed
System32 PnPUtil path with /add-driver only, without /install, force or reboot.
Verify the resulting published INF and stop on error or changed evidence.
Staging may affect future driver selection. It is not complete rollback:
root device recreation, device/filter bindings and scoped registry recovery
remain unimplemented. No old driver is loaded by CI. The fixture tests
exercise candidate selection and path validation, not actual staging.

## Registry recovery scope audit (read-only)

Use `Test-LegacyRegistryScope.ps1 -BackupDirectory <wheel snapshot>` to
verify the existing snapshot and inspect its four original registry exports.
The audit requires reg.exe UTF-16LE exports, exact allowlisted roots and
supported statement syntax. It rejects deletion directives, unrelated
sections, duplicate values and malformed continuations. Only counts and
type summaries are emitted; no registry values are published or imported.
This is structural validation, not semantic approval of values or COM
server paths. The original Logitech CLSID may be shared by other devices.
Actual restoration and post-restore checks remain separate, and the
arbitrary registry import remains disabled.
The parser validates wrapped hex data one line at a time, limits line counts
and lengths, uses explicit regex timeouts and a per-export parsing budget.
Use -Verbose to identify the current file and stage if the audit fails.
A physical report of a stalled audit prompted this change; its exact cause
has not yet been established.

### Typed live comparison and isolated registry API test

The optional -CompareLive switch on Test-LegacyRegistryScope.ps1 decodes
only the single-line REG_SZ and REG_BINARY values observed in the
reference backup and compares exact types and data against current
allowlisted registry roots. All access to real roots is read-only.
Use native 64-bit registry view with explicit WOW6432Node for the x86
COM export. Reports contain only counts of matching, missing, changed
and extra values/keys, not actual values. An absent backup root is
reported as absent, not a deletion instruction. The comparison is not
atomic and does not validate COM target DLLs or authorize restoration.

CI exercises the typed decoder, actual SetValue/GetValue round-trip,
empty keys and conflict detection in a unique temporary HKCU Software
test key using synthetic data, then removes only that test key.
No production OEM/COM registration is written. The typed comparison
intentionally refuses other registry types or wrapped values; it is not
a general REG importer. Actual scoped recovery and rollback testing
remain separate.

### OEM metadata recovery rehearsal

The reference PC's typed comparison matched all 88 sections and 163
values in the four original exports. The two OEM exports comprise 84
sections and 157 values; the shared Logitech COM exports remain untouched.

Test-LegacyRegistryRecovery.ps1 defaults to a read-only preparation.
With explicit -Execute and ShouldProcess approval it reconstructs the
two verified OEM models in a unique inert HKCU Software test branch,
simulates deletion of OEMForceFeedback and the known installer pedal
label changes, restores only those fields and compares the entire
reconstructed trees byte-for-byte for supported values. The test branch
is removed in finally. It never writes to the actual OEM or COM roots,
installs a driver, or starts a broker. CI uses synthetic fixtures; the
reference backup rehearsal requires explicit user approval. A rehearsal
is not full rollback, nor proof that an old kernel driver can load.
A disposable Windows VM with a tested snapshot is still required for
installation/removal/recovery integration.

### Hosted installation lifecycle with synthetic legacy metadata

The reference PC's isolated OEM rehearsal restored all 84 keys and 157
values exactly. Hosted CI additionally exercises the actual packaged
installer, repair and uninstaller against a synthetic legacy OEM
fixture in both registry hives. It checks the original export remains
unchanged after repair, checks the exact expected differences after
uninstall, then restores the affected metadata from the installer-generated
exports and verifies typed equality with the synthetic baseline.
This test is restricted to disposable GitHub-hosted Windows with no
wheel or pre-existing legacy registrations. The test-only write code
is not part of the redistributable package and must not be used on a
personal machine. It does not activate COM, load vendor drivers,
restore device bindings or implement production rollback.

### Exact OEM recovery state planning

Get-LegacyOemRecoveryPlan.ps1 -BackupDirectory <verified wheel snapshot>
is read-only. It distinguishes exact original metadata, exact expected
post-uninstall metadata, and conflict, separately for both hives.
It compares data and types, not only counts; both scopes must be eligible
before the hosted test implementation writes anything. The expected
post-uninstall state removes OEMForceFeedback and changes only the
two default pedal labels. Original vendor CLSID is required.
The hosted-only recovery implementation restores that subtree and labels,
does not delete keys or write shared COM registrations, and verifies
the full models. CI exercises refusal on an unrelated binary change in
the second hive before any first-hive writes, and idempotent recovery.
It is not a production restore command. Environment flags are not proof
of isolation; do not invoke the hosted helper locally. Changes are not
transactional; concurrent changes or errors can leave partial state.
Driver staging, root-device creation, filter bindings, ACLs and actual
hardware remain separate validation requirements.

## Rollback

Disconnect the wheel from USB and power before uninstalling. The uninstaller
checks the account, runtime manifest, hashes, extra files, COM server paths,
autostart values and shortcut target before cleanup. If ownership is ambiguous
or runtime evidence is damaged, stop and use a reviewed recovery procedure.
The previous arbitrary .reg import option is deliberately disabled until a
scoped registry restoration mechanism has been validated. Uninstall is not
equivalent to restoring Logitech Gaming Software.

Preview cleanup before execution:

```powershell
.\scripts\Uninstall-DfgtFfb.ps1 -WhatIf
```

After reviewing the result:

```powershell
.\scripts\Uninstall-DfgtFfb.ps1 -Confirm:$false
```

Installer registry backups are stored under `%PROGRAMDATA%\DfgtControl\backups`.
Legacy driver exports and their registry evidence are under `%PROGRAMDATA%\DfgtControl\legacy-backups`. Restore only the exact backup created for
the affected machine. Windows Update or a vendor installer may be safer than
restoring an old package on a different Windows build.
