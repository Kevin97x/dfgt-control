[CmdletBinding(SupportsShouldProcess, ConfirmImpact = 'High')]
param(
    [Parameter(Mandatory)]
    [string]$BackupDirectory,

    [string]$InstallRoot = (Join-Path $env:ProgramFiles 'DfgtControl'),

    [switch]$Execute
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run the migration from an elevated PowerShell process.'
}
if (-not $Execute -and -not $WhatIfPreference) {
    throw 'Safety stop: pass -Execute only after reviewing the backup.'
}

$presentDfgt = @(
    Get-PnpDevice -PresentOnly -ErrorAction Stop |
        Where-Object InstanceId -like '*VID_046D&PID_C29A*'
)
if ($presentDfgt) {
    throw 'Disconnect the DFGT before package removal. This prevents active force and in-use driver deletion.'
}

$resolvedBackup = [IO.Path]::GetFullPath($BackupDirectory).TrimEnd('\')
# Require the new integrity evidence before any removal or WhatIf preview.
& (Join-Path $PSScriptRoot 'Test-LegacyBackup.ps1') -BackupDirectory $resolvedBackup | Out-Null
$snapshotPath = Join-Path $resolvedBackup 'snapshot.json'
if (-not (Test-Path $snapshotPath -PathType Leaf)) {
    throw "Backup snapshot is missing: $snapshotPath"
}
$snapshot = Get-Content $snapshotPath -Raw | ConvertFrom-Json
if ($snapshot.schemaVersion -ne 2 -or
    $snapshot.dfgtHardwareId -ne 'VID_046D&PID_C29A') {
    throw 'Unsupported or mismatched backup snapshot.'
}
if ($snapshot.computer -ne $env:COMPUTERNAME -or
    $snapshot.account -ne $identity.Name) {
    throw 'Backup snapshot was created for a different computer or account.'
}
$packageNames = @($snapshot.dfgtPackages | Where-Object { $null -ne $_ })
if ($packageNames.Count -eq 0 -or $packageNames.Count -gt 2 -or
    @($packageNames | Where-Object { $_ -notmatch '^oem[0-9]+\.inf$' }).Count -gt 0 -or
    @($packageNames | Sort-Object -Unique).Count -ne $packageNames.Count) {
    throw 'Snapshot package list is empty, malformed or unexpectedly broad.'
}

. (Join-Path $PSScriptRoot 'LegacyRemovalEvidence.ps1')
Assert-LegacyHistoricalMigrationScopeCurrent
function Assert-CurrentWheelPackage {
    param([string]$PackageName)
    $evidence = @($snapshot.packageEvidence | Where-Object publishedName -eq $PackageName)
    if ($evidence.Count -ne 1) {
        throw "Backup evidence for $PackageName is missing or ambiguous."
    }
    $bindings = @(Get-CimInstance Win32_PnPSignedDriver -ErrorAction Stop |
        Where-Object InfName -eq $PackageName)
    Assert-DfgtWheelPackageEvidence -PackageName $PackageName -Evidence $evidence[0] `
        -PackageRoot (Join-Path $resolvedBackup "driver-packages\$PackageName") `
        -PublishedInfPath (Join-Path $env:windir "INF\$PackageName") `
        -CurrentBindings $bindings
}
foreach ($packageName in $packageNames) {
    Assert-CurrentWheelPackage -PackageName $packageName
}

$manifestPath = Join-Path $InstallRoot 'install-manifest.json'
if (-not (Test-Path $manifestPath -PathType Leaf)) {
    throw "Replacement install manifest is missing: $manifestPath"
}
$manifest = Get-Content $manifestPath -Raw | ConvertFrom-Json
$resolvedInstall = [IO.Path]::GetFullPath($InstallRoot).TrimEnd('\')
if ([IO.Path]::GetFullPath([string]$manifest.installRoot).TrimEnd('\') -ne
    $resolvedInstall) {
    throw 'Replacement manifest does not match the requested install root.'
}
$expectedFiles = @(
    'bin\x64\DfgtDirectInputFfb.dll',
    'bin\x86\DfgtDirectInputFfb.dll',
    'bin\x64\DfgtFfbBroker.exe',
    'bin\x64\DfgtAgent.exe',
    'bin\x64\DfgtControl.exe'
) | ForEach-Object { Join-Path $resolvedInstall $_ }
$manifestFiles = @($manifest.files | Where-Object { $null -ne $_ })
if ($manifestFiles.Count -ne $expectedFiles.Count -or
    @($manifestFiles | Where-Object { $_.path -notin $expectedFiles }).Count -gt 0 -or
    @($manifestFiles.path | Sort-Object -Unique).Count -ne $expectedFiles.Count) {
    throw 'Replacement manifest does not contain exactly the required runtime files.'
}
foreach ($file in $manifestFiles) {
    if (-not (Test-Path -LiteralPath $file.path -PathType Leaf) -or
        (Get-FileHash -LiteralPath $file.path -Algorithm SHA256).Hash -ne $file.sha256) {
        throw "Installed replacement evidence failed: $($file.path)"
    }
}

$removedPackages = @()
$changed = $false
if ($PSCmdlet.ShouldProcess(
        ($packageNames -join ', '),
        'Remove only backed-up DFGT Logitech packages')) {
    foreach ($packageName in $packageNames) {
        if (@(Get-PnpDevice -PresentOnly -ErrorAction Stop |
                Where-Object InstanceId -like '*VID_046D&PID_C29A*').Count -gt 0) {
            throw 'The DFGT was reconnected; stopping migration.'
        }
        Assert-LegacyHistoricalMigrationScopeCurrent
        Assert-CurrentWheelPackage -PackageName $packageName
        # Do not force removal or uninstall devices. If Windows refuses, stop.
        & pnputil.exe /delete-driver $packageName
        if ($LASTEXITCODE -ne 0) {
            throw "pnputil refused $packageName (exit $LASTEXITCODE). Do not force removal. Previously removed: $($removedPackages -join ', ')"
        }
        $removedPackages += $packageName
        $changed = $true
    }
    & pnputil.exe /scan-devices
    if ($LASTEXITCODE -ne 0) { throw 'PnP device rescan failed.' }

    & (Join-Path $PSScriptRoot 'Install-DfgtFfb.ps1') `
        -InstallRoot $resolvedInstall -Repair -Confirm:$false
}

[pscustomobject]@{
    changed = $changed
    plannedPackages = $packageNames
    removedPackages = $removedPackages
    backupDirectory = $resolvedBackup
    installRoot = $resolvedInstall
    next = 'Reconnect the DFGT, verify Microsoft HID binding, then reboot before checking HVCI.'
} | ConvertTo-Json -Depth 4
