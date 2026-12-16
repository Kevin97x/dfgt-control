[CmdletBinding()]
param([Parameter(Mandatory)][string]$BackupDirectory, [switch]$CompareLive)
if ($CompareLive -and -not [Environment]::Is64BitProcess) { throw 'Use 64-bit PowerShell for live registry comparison.' }
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'LegacyRegistryScope.ps1')
$root = [IO.Path]::GetFullPath($BackupDirectory)
Write-Verbose 'Verifying backup manifest and file hashes.'
$check = & (Join-Path $PSScriptRoot 'Test-LegacyBackup.ps1') -BackupDirectory $root | ConvertFrom-Json
if (-not $check.verified) { throw 'Backup verification failed.' }
$snapshot = Get-Content -LiteralPath (Join-Path $root 'snapshot.json') -Raw | ConvertFrom-Json
$roots = Get-LegacyRegistryRoots
$results = @(foreach ($name in $roots.Keys) {
    $record = @($snapshot.registryEvidence | Where-Object file -eq $name)
    if ($record.Count -ne 1) { throw 'Missing registry evidence.' }
    if ($record[0].status -eq 'absent') {
        [ordered]@{ file = $name; status = 'absent'; scopeChecked = $false }
        continue
    }
    if ($record[0].status -ne 'exported') { throw 'Unexpected registry evidence status.' }
    $path = Join-Path (Join-Path $root 'registry') $name
    if ((Get-Item -LiteralPath $path).Length -gt 2097154) { throw 'Registry export too large.' }
    Write-Verbose "Reading and hashing $name."
    $bytes = [IO.File]::ReadAllBytes($path)
    if ($bytes.Length -gt 2097154) { throw 'Registry export too large.' }
    $stream = [IO.MemoryStream]::new([byte[]]$bytes, $false)
    try { $hash = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash }
    finally { $stream.Dispose() }
    if ($bytes.Length -ne $record[0].length -or $hash -ne $record[0].sha256) {
        throw 'Registry export changed after verification.'
    }
    if ($bytes.Length -lt 2 -or $bytes[0] -ne 255 -or $bytes[1] -ne 254) {
        throw 'Expected UTF-16LE registry export with BOM.'
    }
    $text = [Text.UnicodeEncoding]::new($false,$true,$true).GetString($bytes,2,$bytes.Length-2)
    Write-Verbose "Parsing $name ($($bytes.Length) bytes)."
    $scope = Test-LegacyRegistryExportText -Text $text -ExpectedRoot $roots[$name]
    $comparison = $null
    if ($CompareLive) {
        Write-Verbose "Comparing live registry for $name (read-only)."
        $model = ConvertTo-LegacyRegistryModel -Text $text -ExpectedRoot $roots[$name]
        $fullRoot = $roots[$name]
        $separator = $fullRoot.IndexOf('\')
        $hiveKind = if ($fullRoot.StartsWith('HKEY_LOCAL_MACHINE\')) {
            [Microsoft.Win32.RegistryHive]::LocalMachine
        } else { [Microsoft.Win32.RegistryHive]::CurrentUser }
        # The x86 COM path already explicitly contains WOW6432Node.
        # Always open the native 64-bit view; do not redirect it again.
        $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hiveKind,[Microsoft.Win32.RegistryView]::Registry64)
        try {
            $comparison = Compare-LegacyRegistryModel -Model $model -Hive $hive -RootPath $fullRoot.Substring($separator+1)
        }
        finally { $hive.Dispose() }
    }
    Write-Verbose "Completed $name."
    [ordered]@{
        file = $name; status = 'exported'; scopeChecked = $true
        sectionCount = $scope.sectionCount; valueCount = $scope.valueCount; valueTypes = $scope.valueTypes
        liveComparison = $comparison
    }
})
[ordered]@{
    schemaVersion = 1
    readOnly = $true
    restoreAuthorized = $false
    exports = $results
    limitations = @(
        'Checks structural scope and supported syntax only; does not validate value semantics, COM targets, authenticity or actual recovery.',
        'Live comparison is a non-atomic snapshot, not semantic approval or restore authorization.',
        'Shared original Logitech COM registrations require separate review.',
        'No registry data or device state changed.'
    )
} | ConvertTo-Json -Depth 6
