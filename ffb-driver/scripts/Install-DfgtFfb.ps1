[CmdletBinding(SupportsShouldProcess, ConfirmImpact = 'High')]
param(
    [string]$InstallRoot = (Join-Path $env:ProgramFiles 'DfgtControl'),
    [string]$BackupRoot = (Join-Path $env:ProgramData 'DfgtControl\backups'),
    [switch]$Repair
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run the installer from an elevated PowerShell process.'
}

if (-not [Environment]::Is64BitProcess -or [Runtime.InteropServices.RuntimeInformation]::OSArchitecture -ne [Runtime.InteropServices.Architecture]::X64) {
    throw 'Use 64-bit PowerShell on x64 Windows.'
}
. (Join-Path $PSScriptRoot 'MaintenanceSafety.ps1')
Assert-DfgtMaintenanceSafe

. (Join-Path $PSScriptRoot 'InstallPreflight.ps1')
. (Join-Path $PSScriptRoot 'UninstallOwnership.ps1')
$InstallRoot = [IO.Path]::GetFullPath($InstallRoot).TrimEnd('\')
Assert-DfgtInstallTarget -InstallRoot $InstallRoot -ExpectedRoot (Join-Path $env:ProgramFiles 'DfgtControl') -Repair:$Repair

$previousManifest = $null
if ($Repair) {
    $previousManifest = Get-Content -LiteralPath (Join-Path $InstallRoot 'install-manifest.json') -Encoding UTF8 -Raw | ConvertFrom-Json
    $null = @(Get-VerifiedDfgtOwnedFiles -InstallRoot $InstallRoot -Manifest $previousManifest -Account $identity.Name)
}

$driverRoot = Split-Path -Parent $PSScriptRoot
$runtime = @(Get-VerifiedReleaseRuntime -PackageRoot $driverRoot)
$provider64, $provider32, $broker, $agent, $ui = $runtime
$release = Get-Content -LiteralPath (Join-Path $driverRoot 'release-manifest.json') -Raw | ConvertFrom-Json
if ($release.version -notmatch '^\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$') { throw 'Invalid release version.' }
Assert-DfgtAppRegistration $InstallRoot $Repair.IsPresent
$maintenance = foreach ($name in $DfgtMaintenanceFiles) {
    $source = Join-Path $PSScriptRoot $name
    $record = @($release.files | Where-Object path -eq "scripts\$name")
    if ($record.Count -ne 1 -or (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $record[0].sha256) {
        throw "Unverified maintenance script: $name"
    }
    [ordered]@{ path = Join-Path $InstallRoot "maintenance\$name"; sha256 = $record[0].sha256 }
}

$clsid = '{806A045D-E7E8-491E-A607-31495A7BF4A3}'
$oemRoot = 'HKLM:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
$ffRoot = Join-Path $oemRoot 'OEMForceFeedback'
$userOemRoot = 'HKCU:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
$userFfRoot = Join-Path $userOemRoot 'OEMForceFeedback'
$class64 = "HKLM:\SOFTWARE\Classes\CLSID\$clsid"
$class32 = "HKLM:\SOFTWARE\Classes\WOW6432Node\CLSID\$clsid"
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$legacyRunName = 'DfgtFfbBroker'
$runName = 'DfgtControlAgent'

# Do not replace registrations or shortcuts owned by another installation.
$expectedClasses = @(
    @{ Path = $class64; Dll = (Join-Path $InstallRoot 'bin\x64\DfgtDirectInputFfb.dll') }
    @{ Path = $class32; Dll = (Join-Path $InstallRoot 'bin\x86\DfgtDirectInputFfb.dll') }
)
foreach ($class in $expectedClasses) {
    if (Test-Path -LiteralPath $class.Path) {
        $inProc = Join-Path $class.Path 'InProcServer32'
        if (-not $Repair -or -not (Test-Path -LiteralPath $inProc) -or
            (Get-Item -LiteralPath $inProc).GetValue('') -ne $class.Dll) {
            throw "Existing COM registration ownership conflict: $($class.Path)"
        }
    }
}
$expectedRunTargets = @{
    DfgtFfbBroker = (Join-Path $InstallRoot 'bin\x64\DfgtFfbBroker.exe')
    DfgtControlAgent = (Join-Path $InstallRoot 'bin\x64\DfgtAgent.exe')
}
if (Test-Path -LiteralPath $runKey) {
    $key = Get-Item -LiteralPath $runKey
    foreach ($name in $expectedRunTargets.Keys) {
        if ($name -in $key.GetValueNames()) {
            $actual = [string]$key.GetValue($name)
            if (-not $Repair -or ($actual -ne $expectedRunTargets[$name] -and
                    $actual -ne ('"' + $expectedRunTargets[$name] + '"'))) {
                throw "Existing autostart ownership conflict: $name"
            }
        }
    }
}
$shortcutPath = Join-Path ([Environment]::GetFolderPath('Programs')) 'DFGT Control.lnk'
if (Test-Path -LiteralPath $shortcutPath) {
    if (-not $Repair -or -not (Test-Path -LiteralPath $shortcutPath -PathType Leaf)) {
        throw 'Existing start menu shortcut ownership conflict.'
    }
    $shell = New-Object -ComObject WScript.Shell
    if ($shell.CreateShortcut($shortcutPath).TargetPath -ne (Join-Path $InstallRoot 'bin\x64\DfgtControl.exe')) {
        throw 'Existing start menu shortcut ownership conflict.'
    }
}
$legacyClsid = '{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
foreach ($root in @($ffRoot, $userFfRoot)) {
    if (Test-Path -LiteralPath $root) {
        $current = Get-ItemPropertyValue -LiteralPath $root -Name CLSID -ErrorAction SilentlyContinue
        if ($current -and $current -ne $legacyClsid -and (-not $Repair -or $current -ne $clsid)) {
            throw "Unexpected force feedback provider: $root"
        }
    }
}

function New-EffectAttributes {
    param(
        [uint32]$Id,
        [uint32]$Type,
        [uint32]$StaticParameters,
        [uint32]$DynamicParameters,
        [uint32]$Coordinates
    )
    $result = [byte[]]::new(20)
    $values = @($Id, $Type, $StaticParameters, $DynamicParameters, $Coordinates)
    for ($index = 0; $index -lt $values.Count; $index++) {
        [BitConverter]::GetBytes([uint32]$values[$index]).CopyTo($result, $index * 4)
    }
    return ,$result
}

function Set-DefaultRegistryValue {
    param([string]$Path, [string]$Value)
    Set-Item -LiteralPath $Path -Value $Value
}

# Implemented parameter contract:
# software effects: duration, gain, axes, direction, envelope, type params,
# start delay; conditions: the same except envelope.
$softwareParams = [uint32]0x000003E5
$customParams = [uint32]($softwareParams -bor 0x00000002)
$conditionParams = [uint32]0x00000365
$cartesian = [uint32]0x00000010
$effects = @(
    @{ Guid = '{13541C20-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Constant';       Id = 0;  Type = 0x00008601; Params = $softwareParams },
    @{ Guid = '{13541C21-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Ramp Force';     Id = 1;  Type = 0x00008602; Params = $softwareParams },
    @{ Guid = '{13541C22-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Square Wave';    Id = 2;  Type = 0x00008603; Params = $softwareParams },
    @{ Guid = '{13541C23-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Sine Wave';      Id = 3;  Type = 0x00008603; Params = $softwareParams },
    @{ Guid = '{13541C24-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Triangle Wave';  Id = 4;  Type = 0x00008603; Params = $softwareParams },
    @{ Guid = '{13541C25-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Sawtooth Up';    Id = 5;  Type = 0x00008603; Params = $softwareParams },
    @{ Guid = '{13541C26-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Sawtooth Down';  Id = 6;  Type = 0x00008603; Params = $softwareParams },
    @{ Guid = '{13541C27-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Spring';         Id = 7;  Type = 0x0000D804; Params = $conditionParams },
    @{ Guid = '{13541C28-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Damper';         Id = 8;  Type = 0x0000D804; Params = $conditionParams },
    @{ Guid = '{13541C29-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Inertia';        Id = 9;  Type = 0x0000D804; Params = $conditionParams },
    @{ Guid = '{13541C2A-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Friction';       Id = 10; Type = 0x0000D804; Params = $conditionParams },
    @{ Guid = '{13541C2B-8E33-11D0-9AD0-00A0C9A06E35}'; Name = 'Custom Force';   Id = 0x100; Type = 0x00008605; Params = $customParams }
)

$timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$backup = Join-Path $BackupRoot ($timestamp + '-' + [guid]::NewGuid().ToString('N'))
$bin64 = Join-Path $InstallRoot 'bin\x64'
$bin32 = Join-Path $InstallRoot 'bin\x86'
$installedProvider64 = Join-Path $bin64 'DfgtDirectInputFfb.dll'
$installedProvider32 = Join-Path $bin32 'DfgtDirectInputFfb.dll'
$installedBroker = Join-Path $bin64 'DfgtFfbBroker.exe'
$installedAgent = Join-Path $bin64 'DfgtAgent.exe'
$installedUi = Join-Path $bin64 'DfgtControl.exe'

$changed = $false
if ($PSCmdlet.ShouldProcess($InstallRoot, 'Install DFGT user-mode FFB stack and registry')) {
    Assert-DfgtMaintenanceSafe
    New-Item -ItemType Directory -Path $backup, $bin64, $bin32 -Force | Out-Null

    if (Test-Path -LiteralPath $oemRoot) {
        & reg.exe export 'HKLM\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A' (Join-Path $backup 'oem-before.reg') /y | Out-Null
        if ($LASTEXITCODE -ne 0) { throw 'Could not back up the DFGT OEM registry branch.' }
    }
    if (Test-Path -LiteralPath $userOemRoot) {
        & reg.exe export 'HKCU\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A' (Join-Path $backup 'oem-user-before.reg') /y | Out-Null
        if ($LASTEXITCODE -ne 0) {
            throw 'Could not back up the per-user DFGT OEM registry branch.'
        }
    }

    New-Item -ItemType Directory -Path (Join-Path $InstallRoot 'maintenance') -Force | Out-Null
    foreach ($entry in $maintenance) {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot (Split-Path -Leaf $entry.path)) -Destination $entry.path -Force
        if ((Get-FileHash -LiteralPath $entry.path -Algorithm SHA256).Hash -ne $entry.sha256) {
            throw 'Maintenance copy integrity failure.'
        }
    }
    Copy-Item -LiteralPath $provider64 -Destination $installedProvider64 -Force
    Copy-Item -LiteralPath $provider32 -Destination $installedProvider32 -Force
    Copy-Item -LiteralPath $broker -Destination $installedBroker -Force
    Copy-Item -LiteralPath $agent -Destination $installedAgent -Force
    Copy-Item -LiteralPath $ui -Destination $installedUi -Force

    foreach ($class in @(
        @{ Path = $class64; Dll = $installedProvider64 },
        @{ Path = $class32; Dll = $installedProvider32 }
    )) {
        $inProc = Join-Path $class.Path 'InProcServer32'
        New-Item -Path $inProc -Force | Out-Null
        Set-DefaultRegistryValue -Path $class.Path -Value 'DFGT Control DirectInput FFB Provider'
        Set-DefaultRegistryValue -Path $inProc -Value $class.Dll
        New-ItemProperty -LiteralPath $inProc -Name ThreadingModel -Value Both -PropertyType String -Force | Out-Null
    }

    foreach ($forceFeedbackRoot in @($ffRoot, $userFfRoot)) {
        $effectsRoot = Join-Path $forceFeedbackRoot 'Effects'
        New-Item -Path $forceFeedbackRoot -Force | Out-Null
        # DIFFDEVICEATTRIBUTES: reserved flags, 2 ms FFB sample period, 2 ms
        # minimum time resolution. This matches the provider's mixer timer.
        New-ItemProperty -LiteralPath $forceFeedbackRoot -Name Attributes `
            -Value ([byte[]](0,0,0,0,208,7,0,0,208,7,0,0)) `
            -PropertyType Binary -Force | Out-Null
        New-ItemProperty -LiteralPath $forceFeedbackRoot -Name CLSID `
            -Value $clsid -PropertyType String -Force | Out-Null
        if (Test-Path -LiteralPath $effectsRoot) {
            Remove-Item -LiteralPath $effectsRoot -Recurse -Force
        }
        New-Item -Path $effectsRoot -Force | Out-Null
        foreach ($effect in $effects) {
            $effectPath = Join-Path $effectsRoot $effect.Guid
            New-Item -Path $effectPath -Force | Out-Null
            Set-DefaultRegistryValue -Path $effectPath -Value $effect.Name
            $attributes = New-EffectAttributes -Id $effect.Id `
                -Type $effect.Type -StaticParameters $effect.Params `
                -DynamicParameters $effect.Params -Coordinates $cartesian
            New-ItemProperty -LiteralPath $effectPath -Name Attributes `
                -Value $attributes -PropertyType Binary -Force | Out-Null
        }
    }

    # The inbox HID descriptor exposes independent active-low pedal usages.
    # Logitech's per-user metadata labels the Z usage as "Combined pedals";
    # replace that stale presentation while preserving all button labels.
    foreach ($metadataRoot in @($oemRoot, $userOemRoot)) {
        $brakeAxis = Join-Path $metadataRoot 'Axes\1'
        $acceleratorAxis = Join-Path $metadataRoot 'Axes\2'
        if (Test-Path -LiteralPath $brakeAxis) {
            Set-DefaultRegistryValue -Path $brakeAxis -Value 'Brake'
        }
        if (Test-Path -LiteralPath $acceleratorAxis) {
            Set-DefaultRegistryValue -Path $acceleratorAxis `
                -Value 'Accelerator'
        }
    }

    if (!(Test-Path -LiteralPath $runKey)) { New-Item -Path $runKey -Force | Out-Null }
    if ($legacyRunName -in (Get-Item -LiteralPath $runKey).GetValueNames()) {
        Remove-ItemProperty -LiteralPath $runKey -Name $legacyRunName -ErrorAction Stop
    }
    New-ItemProperty -LiteralPath $runKey -Name $runName `
        -Value "`"$installedAgent`"" -PropertyType String -Force | Out-Null

    $programs = [Environment]::GetFolderPath('Programs')
    $shortcutPath = Join-Path $programs 'DFGT Control.lnk'
    $shell = New-Object -ComObject WScript.Shell
    $shortcut = $shell.CreateShortcut($shortcutPath)
    $shortcut.TargetPath = $installedUi
    $shortcut.WorkingDirectory = $bin64
    $shortcut.Description = 'Configure Logitech Driving Force GT'
    $shortcut.IconLocation = "$installedUi,0"
    $shortcut.Save()

    $manifest = [ordered]@{
        version = $release.version
        maintenanceFiles = @($maintenance)
        installedAt = (Get-Date).ToString('o')
        installedBy = $identity.Name
        installRoot = $InstallRoot
        backup = if ($Repair) { $previousManifest.backup } else { $backup }
        latestRegistrationBackup = $backup
        providerClsid = $clsid
        registrationScopes = @('HKLM', 'HKCU')
        effects = @($effects | ForEach-Object { $_.Name })
        files = @(
            $installedProvider64,
            $installedProvider32,
            $installedBroker,
            $installedAgent,
            $installedUi
        ) | ForEach-Object {
            $hash = Get-FileHash -LiteralPath $_ -Algorithm SHA256
            [ordered]@{ path = $_; sha256 = $hash.Hash }
        }
    }
    foreach ($file in $manifest.files) {
        $relative = $file.path.Substring($InstallRoot.Length + 1)
        $expected = @($release.files | Where-Object path -eq $relative)
        if ($expected.Count -ne 1 -or $file.sha256 -ne $expected[0].sha256) {
            throw "Installed runtime hash mismatch: $relative"
        }
    }
    $manifestJson = $manifest | ConvertTo-Json -Depth 6
    $manifestPath = Join-Path $InstallRoot 'install-manifest.json'
    $temporaryManifest = Join-Path $InstallRoot ('.manifest-' + [guid]::NewGuid().ToString('N') + '.tmp')
    try {
        [IO.File]::WriteAllText($temporaryManifest, $manifestJson, [Text.UTF8Encoding]::new($false))
        if ([IO.File]::Exists($manifestPath)) {
            # Preserve a real null string across PowerShell's .NET binder.
            [IO.File]::Replace($temporaryManifest, $manifestPath, [NullString]::Value)
        } else {
            [IO.File]::Move($temporaryManifest, $manifestPath)
        }
    } finally {
        if ([IO.File]::Exists($temporaryManifest)) { [IO.File]::Delete($temporaryManifest) }
    }
    Assert-DfgtAppRegistration $InstallRoot $Repair.IsPresent
    if (!(Test-Path -LiteralPath $DfgtAppKey)) { New-Item -Path $DfgtAppKey | Out-Null }
    $registration = [ordered]@{
        DfgtOwner = $clsid
        InstallLocation = $InstallRoot
        UninstallString = Get-DfgtUninstallCommand $InstallRoot
        DisplayIcon = '"' + $installedUi + '",0'
        DisplayVersion = $release.version
        Publisher = 'DFGT Control contributors'
        DisplayName = 'DFGT Control'
    }
    foreach ($field in $registration.Keys) {
        New-ItemProperty -LiteralPath $DfgtAppKey -Name $field -Value $registration[$field] -PropertyType String -Force | Out-Null
    }
    foreach ($field in 'NoModify','NoRepair') {
        New-ItemProperty -LiteralPath $DfgtAppKey -Name $field -Value 1 -PropertyType DWord -Force | Out-Null
    }
    Assert-DfgtAppRegistration $InstallRoot $true
    $changed = $true
}

[pscustomobject]@{
    installRoot = $InstallRoot
    backup = $backup
    providerClsid = $clsid
    advertisedEffects = @($effects | ForEach-Object { $_.Name })
    requiresBrokerStart = $true
    changed = $changed
} | ConvertTo-Json -Depth 5
