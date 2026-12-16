[CmdletBinding(SupportsShouldProcess, ConfirmImpact = 'Medium')]
param([Parameter(Mandatory)][string]$BackupDirectory,[switch]$Execute)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'LegacyRegistryScope.ps1')
. (Join-Path $PSScriptRoot 'LegacyRegistryRehearsal.ps1')
$root = [IO.Path]::GetFullPath($BackupDirectory)
$check = & (Join-Path $PSScriptRoot 'Test-LegacyBackup.ps1') -BackupDirectory $root | ConvertFrom-Json
if (-not $check.verified) { throw 'Backup verification failed.' }
$snapshot = Get-Content -LiteralPath (Join-Path $root 'snapshot.json') -Raw | ConvertFrom-Json
$roots = Get-LegacyRegistryRoots
$models = @{}
foreach ($name in @('dfgt-oem.reg','dfgt-oem-user.reg')) {
    $record = @($snapshot.registryEvidence | Where-Object file -eq $name)
    if ($record.Count -ne 1 -or $record[0].status -ne 'exported') { throw 'Both original OEM exports required.' }
    $path = Join-Path (Join-Path $root 'registry') $name
    if ((Get-Item -LiteralPath $path).Length -gt 2097154) { throw 'Registry export too large.' }
    $bytes = [IO.File]::ReadAllBytes($path)
    if ($bytes.Length -gt 2097154) { throw 'Registry export too large.' }
    $stream = [IO.MemoryStream]::new([byte[]]$bytes,$false)
    try { $hash = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash }
    finally { $stream.Dispose() }
    if ($bytes.Length -ne $record[0].length -or $hash -ne $record[0].sha256) { throw 'Registry export changed after verification.' }
    if ($bytes.Length -lt 2 -or $bytes[0] -ne 255 -or $bytes[1] -ne 254) { throw 'Expected UTF-16LE registry export.' }
    $text = [Text.UnicodeEncoding]::new($false,$true,$true).GetString($bytes,2,$bytes.Length-2)
    $models[$name] = ConvertTo-LegacyRegistryModel -Text $text -ExpectedRoot $roots[$name]
}
if ($Execute -and $PSCmdlet.ShouldProcess('Unique temporary HKCU Software test branch','Rehearse OEM metadata restore, then delete test branch')) {
    Invoke-LegacyRegistryRehearsal -MachineModel $models['dfgt-oem.reg'] -UserModel $models['dfgt-oem-user.reg'] | ConvertTo-Json -Depth 6
}
else {
    [ordered]@{
        schemaVersion = 1; readOnly = $true; rehearsalPassed = $false; restoreAuthorized = $false
        plannedMachineValues = $models['dfgt-oem.reg'].valueCount
        plannedUserValues = $models['dfgt-oem-user.reg'].valueCount
        productionRegistryChanged = $false
    } | ConvertTo-Json -Depth 4
}
