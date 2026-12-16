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
function Assert-NoAutostart {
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
    Assert-True ($owned.Count -eq 5) 'All five installed runtime files verified'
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
