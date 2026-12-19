# Integration test for an empty, disposable GitHub-hosted Windows runner.
# No hardware, legacy driver package, broker process or motor is involved.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$PackageRoot,
      [Parameter(Mandatory)][switch]$DisposableHostedRunner)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if (-not $DisposableHostedRunner -or $env:GITHUB_ACTIONS -ne 'true' -or
    $env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or $env:RUNNER_OS -ne 'Windows' -or
    -not [Environment]::Is64BitProcess -or $PSVersionTable.PSVersion.Major -lt 7) {
    throw 'Lifecycle test requires an explicitly selected disposable GitHub-hosted x64 Windows runner.'
}
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Hosted integration requires administrator permissions.'
}
$package = [IO.Path]::GetFullPath($PackageRoot)
$install = Join-Path $package 'scripts\Install-DfgtFfb.ps1'
$uninstall = Join-Path $package 'scripts\Uninstall-DfgtFfb.ps1'
$installRoot = Join-Path $env:ProgramFiles 'DfgtControl'
$backupRoot = Join-Path $env:RUNNER_TEMP ('DfgtLifecycle-' + [guid]::NewGuid().ToString('N'))
$clsid = '{806A045D-E7E8-491E-A607-31495A7BF4A3}'
$legacy = '{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
$oemRoots = @(
    'HKLM:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A',
    'HKCU:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
)
$classes = @(
    "HKLM:\SOFTWARE\Classes\CLSID\$clsid",
    "HKLM:\SOFTWARE\Classes\WOW6432Node\CLSID\$clsid"
)
$legacyClasses = @(
    "HKLM:\SOFTWARE\Classes\CLSID\$legacy",
    "HKLM:\SOFTWARE\Classes\WOW6432Node\CLSID\$legacy"
)
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'DFGT Control.lnk'
function Assert-True {
    param([bool]$Condition,[string]$Message)
    if (-not $Condition) { throw "Lifecycle assertion failed: $Message" }
    Write-Host "PASS: $Message"
}
. (Join-Path $package 'scripts\UninstallOwnership.ps1')
function Assert-NoAutostart {
    Assert-True (!(Test-Path -LiteralPath $DfgtAppKey)) 'No Installed Apps registration'
    if (Test-Path -LiteralPath $runKey) {
        $key = Get-Item -LiteralPath $runKey
        Assert-True (-not ('DfgtFfbBroker' -in $key.GetValueNames()) -and
            -not ('DfgtControlAgent' -in $key.GetValueNames())) 'No DFGT autostart entries'
    }
}
function Assert-NoDevice {
    $devices = @(Get-PnpDevice -ErrorAction Stop)
    Assert-True ($devices.Count -gt 0) 'PnP inventory available'
    $hits = @($devices | Where-Object InstanceId -match '(?i)VID_046D&PID_(C29A|C294|C298)(?:&|\\|$)|^LogiDevice\\WmVirtualDevice|^ROOT\\LogiVirtualBus')
    Assert-True ($hits.Count -eq 0) 'No native or historical wheel devices'
}
function Assert-Installed {
    $manifest = Get-Content -LiteralPath (Join-Path $installRoot 'install-manifest.json') -Raw | ConvertFrom-Json
    Assert-True ($manifest.providerClsid -eq $clsid -and $manifest.installedBy -eq $identity.Name) 'Installed manifest identity'
    $owned = @(& {
        . (Join-Path $package 'scripts\UninstallOwnership.ps1')
        Get-VerifiedDfgtOwnedFiles -InstallRoot $installRoot -Manifest $manifest -Account $identity.Name
    })
    Assert-True ($owned.Count -eq 9) 'Five runtime and four maintenance files verified'
    $entry = Get-ItemProperty -LiteralPath $DfgtAppKey
    Assert-DfgtAppOwner $installRoot $entry
    Assert-True ($entry.DisplayVersion -eq $manifest.version -and $entry.NoModify -eq 1 -and
        $entry.NoRepair -eq 1 -and $entry.DisplayIcon -eq ('"' + $installRoot + '\bin\x64\DfgtControl.exe",0')) 'Installed Apps metadata'
    & (Join-Path ([Environment]::SystemDirectory) 'WindowsPowerShell\v1.0\powershell.exe') -NoProfile -STA -ExecutionPolicy RemoteSigned -File (Join-Path $installRoot 'maintenance\Remove-DfgtControl.ps1') -CheckOnly
    Assert-True ($LASTEXITCODE -eq 0) 'Installed launcher validates in Windows PowerShell'
    for ($i = 0; $i -lt $classes.Count; $i++) {
        $arch = if ($i -eq 0) { 'x64' } else { 'x86' }
        $key = Get-Item -LiteralPath (Join-Path $classes[$i] 'InProcServer32')
        Assert-True ($key.GetValue('') -ceq (Join-Path $installRoot "bin\$arch\DfgtDirectInputFfb.dll") -and
            $key.GetValue('ThreadingModel') -eq 'Both') "COM registration $arch"
    }
    foreach ($root in $oemRoots) {
        $ff = Join-Path $root 'OEMForceFeedback'
        $key = Get-Item -LiteralPath $ff
        Assert-True ($key.GetValue('CLSID') -eq $clsid) 'OEM provider CLSID'
        Assert-True ($key.GetValueKind('Attributes') -eq [Microsoft.Win32.RegistryValueKind]::Binary -and
            $key.GetValue('Attributes').Length -eq 12) 'OEM device attributes'
        $effects = @(Get-ChildItem -LiteralPath (Join-Path $ff 'Effects'))
        Assert-True ($effects.Count -eq 12) 'Twelve advertised effect registrations'
        foreach ($effect in $effects) {
            if ($effect.GetValueKind('Attributes') -ne [Microsoft.Win32.RegistryValueKind]::Binary -or
                $effect.GetValue('Attributes').Length -ne 20) { throw 'Malformed effect attributes.' }
        }
    }
    $run = Get-Item -LiteralPath $runKey
    $agent = Join-Path $installRoot 'bin\x64\DfgtAgent.exe'
    Assert-True ($run.GetValue('DfgtControlAgent') -eq ('"' + $agent + '"')) 'Autostart points to installed agent'
    $shell = New-Object -ComObject WScript.Shell
    Assert-True ((Test-Path -LiteralPath $shortcut -PathType Leaf) -and
        $shell.CreateShortcut($shortcut).TargetPath -eq (Join-Path $installRoot 'bin\x64\DfgtControl.exe')) 'Start menu shortcut target'
    $installedUi = Join-Path $installRoot 'bin\x64\DfgtControl.exe'
    $link = $shell.CreateShortcut($shortcut)
    Assert-True (($link.IconLocation -replace '\s*,\s*', ',') -eq "$installedUi,0") 'Start menu shortcut uses embedded application icon'
    Assert-True ($link.Description -eq 'Configure Logitech Driving Force GT') 'English shortcut description'
    $manifest
}

Assert-NoDevice
foreach ($path in @($installRoot,$backupRoot,$shortcut) + $oemRoots + $classes + $legacyClasses) {
    if (Test-Path -LiteralPath $path) { throw "Refusing nonempty initial lifecycle scope: $path" }
}
Assert-NoAutostart
$preview = & $install -BackupRoot $backupRoot -WhatIf | ConvertFrom-Json
Assert-True (-not $preview.changed) 'Install preview makes no changes'
foreach ($path in @($installRoot,$backupRoot,$shortcut) + $oemRoots + $classes) {
    if (Test-Path -LiteralPath $path) { throw "Install preview modified scope: $path" }
}
Assert-NoAutostart
$first = & $install -BackupRoot $backupRoot -Confirm:$false | ConvertFrom-Json
Assert-True ($first.changed) 'Fresh package installation'
$initialManifest = Assert-Installed
$repair = & $install -BackupRoot $backupRoot -Repair -Confirm:$false | ConvertFrom-Json
Assert-True ($repair.changed) 'Verified repair'
$repairedManifest = Assert-Installed
Assert-True ($repairedManifest.backup -eq $initialManifest.backup -and
    $repairedManifest.latestRegistrationBackup -ne $initialManifest.latestRegistrationBackup) 'Repair preserves first backup reference'
$preview = & $uninstall -WhatIf | ConvertFrom-Json
Assert-True (-not $preview.removed) 'Uninstall preview makes no changes'
$null = Assert-Installed
$removed = & $uninstall -Confirm:$false | ConvertFrom-Json
Assert-True ($removed.removed -and $removed.restoredRegistryBackups -eq 0) 'Uninstall completes without arbitrary registry import'
foreach ($path in @($installRoot,$shortcut) + $classes + $legacyClasses) {
    if (Test-Path -LiteralPath $path) { throw "Unexpected remaining installation artifact: $path" }
}
Assert-NoAutostart
foreach ($root in $oemRoots) {
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $root 'OEMForceFeedback'))) 'Owned force feedback registration removed'
    # Current uninstaller may leave the empty OEM parent; report this rather
    # than claiming exact registry rollback.
    if (Test-Path -LiteralPath $root) {
        $key = Get-Item -LiteralPath $root
        Assert-True ($key.ValueCount -eq 0 -and $key.SubKeyCount -eq 0) 'Remaining OEM parent is empty'
    }
}
Assert-NoDevice
Write-Host 'Hosted installation/repair/uninstallation lifecycle passed. No legacy driver restoration or hardware test performed.'

# Exercise the GUI's filesystem/registration worker separately from the UAC UI.
$fixture = Join-Path $env:RUNNER_TEMP ('DfgtSetup-' + [guid]::NewGuid().ToString('N'))
Copy-Item -LiteralPath $package -Destination $fixture -Recurse
foreach ($file in @('Maintenance.ps1')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot "..\ffb-driver\setup\$file") -Destination $fixture
}
$worker = Join-Path $fixture 'Maintenance.ps1'
$releasePath = Join-Path $fixture 'release-manifest.json'
$release = Get-Content -LiteralPath $releasePath -Raw | ConvertFrom-Json
$initialVersion = $release.version
$profileRoot = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'DfgtControl'
if (Test-Path -LiteralPath $profileRoot) { throw 'Refusing existing profile fixture.' }
$null = New-Item -ItemType Directory -Path $profileRoot
$profiles = foreach ($name in 'profiles.json','profiles.json.previous') {
    $file = Join-Path $profileRoot $name
    Set-Content -LiteralPath $file -Value ('{"fixture":"' + $name + '"}')
    Get-FileHash -LiteralPath $file
}
& $worker -Action Install
Assert-True ((Assert-Installed).version -eq $initialVersion) 'Setup fresh version'
# Reproduce the previous five-file layout before upgrading.
$legacyManifestPath = Join-Path $installRoot 'install-manifest.json'
$previous = Get-Content -LiteralPath $legacyManifestPath -Raw | ConvertFrom-Json
Assert-DfgtAppRegistration $installRoot $true
Remove-Item -LiteralPath $DfgtAppKey -Force
foreach ($name in $DfgtMaintenanceFiles) {
    Remove-Item -LiteralPath (Join-Path $installRoot "maintenance\$name")
}
Remove-Item -LiteralPath (Join-Path $installRoot 'maintenance')
$previous.PSObject.Properties.Remove('maintenanceFiles')
$previous | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $legacyManifestPath -Encoding utf8
$release.version = '0.2.0-ci'
$release | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $releasePath -Encoding UTF8
& $worker -Action Upgrade
Assert-True ((Assert-Installed).version -eq $release.version) 'Installed Apps updated before repair'
& $worker -Action Repair
Assert-True ((Assert-Installed).version -eq '0.2.0-ci') 'Setup upgraded version'
& $worker -Action Remove
Assert-NoAutostart
Assert-NoDevice
Assert-True (-not (Test-Path -LiteralPath $installRoot)) 'Setup removal'
foreach ($file in $profiles) {
    Assert-True ((Get-FileHash -LiteralPath $file.Path).Hash -eq $file.Hash) 'Profile fixture retained unchanged'
    Remove-Item -LiteralPath $file.Path
}
Remove-Item -LiteralPath $profileRoot
Write-Host 'Hosted setup worker lifecycle passed with synthetic version change.'


# Second lifecycle: actual installer and uninstaller against synthetic
# legacy metadata. This code is intentionally CI-only, not a restore tool.
. (Join-Path $package 'scripts\LegacyRegistryScope.ps1')
. (Join-Path $package 'scripts\LegacyRegistryRehearsal.ps1')
$originalRoots = Get-LegacyRegistryRoots
$fixtureFiles = @('dfgt-oem.reg','dfgt-oem-user.reg')
$installerExports = @('oem-before.reg','oem-user-before.reg')
$registryPath = 'SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
$hiveKinds = @([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryHive]::CurrentUser)

function Set-SyntheticSection {
    param([Microsoft.Win32.RegistryKey]$Hive,$Entry)
    # Fixed synthetic fixture paths only; no arbitrary backup data or roots.
    if ($Hive.Name -notin @('HKEY_LOCAL_MACHINE','HKEY_CURRENT_USER') -or
        $Entry.relativeKey -notin @('','Axes','Axes\1','Axes\2','Buttons','Buttons\0',
            'OEMForceFeedback','OEMForceFeedback\Effects','OEMForceFeedback\Effects\Fixture')) {
        throw 'Unexpected synthetic fixture section.'
    }
    $target = if ($Entry.relativeKey -eq '') { $registryPath } else { $registryPath + '\' + $Entry.relativeKey }
    $key = $Hive.CreateSubKey($target)
    try {
        foreach ($item in $Entry.values) {
            if ($item.kind -notin @([Microsoft.Win32.RegistryValueKind]::String,[Microsoft.Win32.RegistryValueKind]::Binary)) {
                throw 'Unexpected synthetic value type.'
            }
            $key.SetValue($item.name,$item.value,$item.kind)
        }
    }
    finally { $key.Dispose() }
}

# Clean lifecycle has already checked that any remaining OEM parent is empty.
Assert-NoDevice
Assert-NoAutostart
foreach ($path in @($installRoot,$shortcut) + $classes + $legacyClasses) {
    if (Test-Path -LiteralPath $path) { throw 'Synthetic lifecycle requires clean install scope.' }
}
$fixtureModels = @()
for ($i = 0; $i -lt 2; $i++) {
    $root = $originalRoots[$fixtureFiles[$i]]
    $text = @"
Windows Registry Editor Version 5.00

[$root]
"Fixture"="Synthetic scope $i"
"Flags"=hex:01,02,ff

[$root\Axes]

[$root\Axes\1]
@="Combined pedals"
"Attributes"=hex:03,04

[$root\Axes\2]
@="Accelerator"
"Attributes"=hex:05,06

[$root\Buttons]

[$root\Buttons\0]
@="Unchanged synthetic button"

[$root\OEMForceFeedback]
"CLSID"="$legacy"
"Attributes"=hex:01,02,03

[$root\OEMForceFeedback\Effects]

[$root\OEMForceFeedback\Effects\Fixture]
@="Synthetic legacy effect"
"Attributes"=hex:aa,bb,cc
"@
    $model = ConvertTo-LegacyRegistryModel -Text $text -ExpectedRoot $root
    $fixtureModels += $model
    $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hiveKinds[$i],[Microsoft.Win32.RegistryView]::Registry64)
    try {
        $existing = $hive.OpenSubKey($registryPath,$false)
        if ($null -ne $existing) {
            try {
                Assert-True ($existing.ValueCount -eq 0 -and $existing.SubKeyCount -eq 0) 'Synthetic fixture root empty'
            }
            finally { $existing.Dispose() }
        }
        foreach ($entry in $model.sections) { Set-SyntheticSection -Hive $hive -Entry $entry }
        $null = Assert-LegacyRehearsalMatch -Model $model -Hive $hive -Path $registryPath
    }
    finally { $hive.Dispose() }
}
$fixtureBackupRoot = Join-Path $env:RUNNER_TEMP ('DfgtFixtureLifecycle-' + [guid]::NewGuid().ToString('N'))
$first = & $install -BackupRoot $fixtureBackupRoot -Confirm:$false | ConvertFrom-Json
Assert-True ($first.changed) 'Install over synthetic legacy OEM metadata'
$initialManifest = Assert-Installed
Assert-True ($initialManifest.backup -eq $first.backup) 'Initial synthetic backup reference'
$originalHashes = @()
foreach ($file in $installerExports) {
    $originalHashes += (Get-FileHash -LiteralPath (Join-Path $first.backup $file) -Algorithm SHA256).Hash
}
$repair = & $install -BackupRoot $fixtureBackupRoot -Repair -Confirm:$false | ConvertFrom-Json
Assert-True ($repair.changed) 'Repair over synthetic legacy metadata'
$repairedManifest = Assert-Installed
Assert-True ($repairedManifest.backup -eq $first.backup) 'Repair preserves synthetic original backup'
for ($i = 0; $i -lt 2; $i++) {
    Assert-True ((Get-FileHash -LiteralPath (Join-Path $first.backup $installerExports[$i]) -Algorithm SHA256).Hash -eq $originalHashes[$i]) 'Original export unchanged by repair'
}
$removed = & $uninstall -Confirm:$false | ConvertFrom-Json
Assert-True ($removed.removed) 'Uninstall over synthetic legacy metadata'
Assert-NoAutostart
foreach ($path in @($installRoot,$shortcut) + $classes + $legacyClasses) {
    if (Test-Path -LiteralPath $path) { throw "Unexpected lifecycle artifact: $path" }
}
Assert-NoDevice

. (Join-Path $package 'scripts\LegacyOemRecovery.ps1')
$decodedModels = @(for ($i=0; $i -lt 2; $i++) {
    $export = Join-Path $first.backup $installerExports[$i]
    $decoded = ConvertTo-LegacyRegistryModel -Text (Get-Content -LiteralPath $export -Raw) -ExpectedRoot $originalRoots[$fixtureFiles[$i]]
    Assert-True ($decoded.sections.Count -eq $fixtureModels[$i].sections.Count -and $decoded.valueCount -eq $fixtureModels[$i].valueCount) 'Installer export contains full synthetic model'
    $decoded
})
$plan = Get-LegacyOemRecoveryPlan -MachineModel $decodedModels[0] -UserModel $decodedModels[1]
Assert-True (-not $plan.hasConflicts -and @($plan.scopes | Where-Object state -eq 'expected-after-uninstall').Count -eq 2) 'Exact expected uninstall state in both hives'
# A change to unrelated data in the second hive must prevent ALL writes,
# even to the otherwise eligible first hive.
$hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hiveKinds[1],[Microsoft.Win32.RegistryView]::Registry64)
try {
    $key = $hive.OpenSubKey($registryPath,$true)
    try { $key.SetValue('Flags',[byte[]](9,9,9),[Microsoft.Win32.RegistryValueKind]::Binary) }
    finally { $key.Dispose() }
    $conflict = Get-LegacyOemRecoveryPlan -MachineModel $decodedModels[0] -UserModel $decodedModels[1]
    Assert-True ($conflict.hasConflicts -and $conflict.scopes[0].state -eq 'expected-after-uninstall' -and $conflict.scopes[1].state -eq 'conflict') 'Detect unrelated binary change'
    $message = ''
    try { $null = Invoke-HostedLegacyOemRecovery -MachineModel $decodedModels[0] -UserModel $decodedModels[1] -DisposableHostedRunner }
    catch { $message = $_.Exception.Message }
    Assert-True ($message -match 'Unexpected OEM registry state') 'Recovery refuses conflict before writes'
    $unchanged = Get-LegacyOemRecoveryPlan -MachineModel $decodedModels[0] -UserModel $decodedModels[1]
    Assert-True ($unchanged.scopes[0].state -eq 'expected-after-uninstall') 'First hive untouched after second-hive conflict'
    $key = $hive.OpenSubKey($registryPath,$true)
    try { $key.SetValue('Flags',[byte[]](1,2,255),[Microsoft.Win32.RegistryValueKind]::Binary) }
    finally { $key.Dispose() }
}
finally { $hive.Dispose() }
$result = Invoke-HostedLegacyOemRecovery -MachineModel $decodedModels[0] -UserModel $decodedModels[1] -DisposableHostedRunner
Assert-True ($result.verified -and $result.recoveredScopes -eq 2) 'Shared scoped recovery restores both OEM scopes'
$again = Invoke-HostedLegacyOemRecovery -MachineModel $decodedModels[0] -UserModel $decodedModels[1] -DisposableHostedRunner
Assert-True ($again.verified -and $again.recoveredScopes -eq 0) 'Repeated recovery is a no-op'
for ($i=0; $i -lt 2; $i++) {
    $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hiveKinds[$i],[Microsoft.Win32.RegistryView]::Registry64)
    try {
        $null = Assert-LegacyRehearsalMatch -Model $fixtureModels[$i] -Hive $hive -Path $registryPath
        $null = Assert-LegacyRehearsalMatch -Model $decodedModels[$i] -Hive $hive -Path $registryPath
        $hive.DeleteSubKeyTree($registryPath,$true)
    }
    finally { $hive.Dispose() }
}

foreach ($path in $oemRoots + $legacyClasses) {
    Assert-True (-not (Test-Path -LiteralPath $path)) 'Synthetic fixture removed; shared COM absent'
}
Write-Host 'Hosted synthetic legacy metadata lifecycle passed. No vendor driver, COM activation or hardware test performed.'
