[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$PackageBackupDirectory,
    [Parameter(Mandatory)][string]$RegistryBackupDirectory
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'LegacyPackageExport.ps1')
. (Join-Path $PSScriptRoot 'LegacyRecoveryPlan.ps1')
$packageRoot = [IO.Path]::GetFullPath($PackageBackupDirectory)
$registryRoot = [IO.Path]::GetFullPath($RegistryBackupDirectory)
$packageCheck = & (Join-Path $PSScriptRoot 'Test-LegacyPackageExport.ps1') -BackupDirectory $packageRoot | ConvertFrom-Json
$registryCheck = & (Join-Path $PSScriptRoot 'Test-LegacyBackup.ps1') -BackupDirectory $registryRoot | ConvertFrom-Json
if (-not $packageCheck.verified -or -not $registryCheck.verified) { throw 'Backup verification failed.' }
$archive = Get-Content -LiteralPath (Join-Path $packageRoot 'package-export-manifest.json') -Raw | ConvertFrom-Json
$snapshot = Get-Content -LiteralPath (Join-Path $registryRoot 'snapshot.json') -Raw | ConvertFrom-Json
$inventory = @(Get-LegacyDriverStoreInventory)
$hashes = @{}
foreach ($record in $inventory) {
    if ([IO.Path]::GetFileName([string]$record.OriginalFileName) -notin @('wmjoyhid.inf','wmvirhid.inf','wmbenum.inf')) { continue }
    if ($record.Driver -notmatch '^oem[0-9]+\.inf$') { continue }
    $path = Join-Path $env:windir "INF\$($record.Driver)"
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        $hashes[$record.Driver] = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
    }
}
New-LegacyRecoveryPlan -Archive $archive -Snapshot $snapshot -DriverStore $inventory -InstalledInfHashes $hashes |
    ConvertTo-Json -Depth 8
