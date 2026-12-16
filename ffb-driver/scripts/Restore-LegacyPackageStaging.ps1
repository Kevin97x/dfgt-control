[CmdletBinding(SupportsShouldProcess, ConfirmImpact = 'High')]
param(
    [Parameter(Mandatory)][string]$PackageBackupDirectory,
    [Parameter(Mandatory)][string]$RegistryBackupDirectory,
    [switch]$Execute,
    [switch]$IsolatedRecoveryTest
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'LegacyRecoveryPlan.ps1')
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not [Environment]::Is64BitProcess -or $PSVersionTable.PSVersion.Major -lt 7 -or
    -not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Use elevated 64-bit PowerShell 7.'
}
if ($Execute -and -not $IsolatedRecoveryTest) {
    throw 'Execution is restricted to an explicitly authorized isolated recovery test.'
}
$packageRoot = [IO.Path]::GetFullPath($PackageBackupDirectory)
$registryRoot = [IO.Path]::GetFullPath($RegistryBackupDirectory)
$pnputil = Join-Path $env:SystemRoot 'System32\pnputil.exe'
function Read-VerifiedPlan {
    & (Join-Path $PSScriptRoot 'Get-LegacyRecoveryPlan.ps1') -PackageBackupDirectory $packageRoot -RegistryBackupDirectory $registryRoot | ConvertFrom-Json
}
function Assert-WheelDisconnected {
    $present = @(Get-PnpDevice -PresentOnly -ErrorAction Stop)
    if ($present.Count -eq 0) { throw 'Present-device inventory empty.' }
    if (@($present | Where-Object InstanceId -match '(?i)VID_046D&PID_(C29A|C294)(?:&|\\|$)').Count -gt 0) {
        throw 'Disconnect the native and compatibility-mode wheel before staging.'
    }
}
$initial = Read-VerifiedPlan
$candidates = @(Get-LegacyRestagingCandidates -Plan $initial)
$staged = [Collections.Generic.List[string]]::new()
foreach ($candidate in $candidates) {
    $inf = Get-LegacyRestagingInf -ArchiveDirectory $packageRoot -Candidate $candidate
    if (-not $Execute) { continue }
    Assert-WheelDisconnected
    if (-not $PSCmdlet.ShouldProcess($candidate.originalName, 'Stage exact archived INF only (no /install)')) { continue }
    # Reverify both backups and the entire current store after confirmation.
    $fresh = Read-VerifiedPlan
    $remaining = @(Get-LegacyRestagingCandidates -Plan $fresh | Where-Object originalName -eq $candidate.originalName)
    if ($remaining.Count -ne 1 -or $remaining[0].archivedPublishedName -ne $candidate.archivedPublishedName) {
        throw 'Recovery state changed; stop and create a fresh plan.'
    }
    $inf = Get-LegacyRestagingInf -ArchiveDirectory $packageRoot -Candidate $remaining[0]
    Assert-WheelDisconnected
    if (-not (Test-Path -LiteralPath $pnputil -PathType Leaf)) { throw 'PnPUtil unavailable.' }
    # Staging only. No wildcard, /install, /force, removal or reboot.
    $PSNativeCommandUseErrorActionPreference = $false
    $output = @(& $pnputil /add-driver $inf 2>&1)
    $exitCode = $LASTEXITCODE
    if ($exitCode -ne 0) {
        throw "Staging did not return success (exit $exitCode). Stop; re-inventory before continuing. $($output -join ' ')"
    }
    $after = Read-VerifiedPlan
    $null = @(Get-LegacyRestagingCandidates -Plan $after)
    $row = @($after.packagePlan | Where-Object originalName -eq $candidate.originalName)
    if ($row.Count -ne 1 -or $row[0].state -ne 'already-staged-matching-inf') {
        throw 'Post-staging INF verification failed; stop and re-inventory.'
    }
    $staged.Add($candidate.originalName)
}
[ordered]@{
    schemaVersion = 1
    plannedPackages = @($candidates | ForEach-Object originalName)
    stagedPackages = @($staged.ToArray())
    changed = $staged.Count -gt 0
    fullRecoveryVerified = $false
    removalAuthorized = $false
    limitations = @(
        'Execution flag is an operator assertion, not proof of isolation.',
        'Staging can affect future Windows driver selection; it is not device or registry restoration.',
        'A partial operation or nonzero exit requires a fresh inventory; no automatic deletion is attempted.',
        'Archive hashes prove consistency, not authenticity. Use trusted original backups.'
    )
} | ConvertTo-Json -Depth 4
