[CmdletBinding()]
param([Parameter(Mandatory)][string]$BackupDirectory)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = [IO.Path]::GetFullPath($BackupDirectory).TrimEnd('\')
if (-not (Test-Path -LiteralPath $root -PathType Container)) {
    throw 'Backup directory is missing.'
}
$entries = @(Get-Item -LiteralPath $root -Force) + @(Get-ChildItem -LiteralPath $root -Recurse -Force)
if (@($entries | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count -gt 0) {
    throw 'Backup contains a reparse point; refusing verification.'
}
$manifestPath = Join-Path $root 'snapshot.json'
$snapshot = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$windowsBuild = [string](Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).BuildNumber
if ($snapshot.schemaVersion -ne 2 -or $snapshot.backupEvidenceVersion -ne 1 -or
    $snapshot.dfgtHardwareId -ne 'VID_046D&PID_C29A') {
    throw 'Unsupported backup evidence. Create a fresh backup.'
}
if ($snapshot.computer -ne $env:COMPUTERNAME -or $snapshot.account -ne $identity.Name -or
    [string]$snapshot.windowsBuild -ne $windowsBuild) {
    throw 'Backup computer, account or Windows build does not match.'
}

$names = @($snapshot.dfgtPackages)
$packages = @($snapshot.packageEvidence)
if ($names.Count -eq 0 -or $names.Count -gt 2 -or
    @($names | Where-Object { $_ -notmatch '^oem[0-9]+\.inf$' }).Count -gt 0 -or
    @($names | Sort-Object -Unique).Count -ne $names.Count -or
    $packages.Count -ne $names.Count) {
    throw 'Invalid package list.'
}
$verified = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
[void]$verified.Add($manifestPath)

function Assert-BackupFile {
    param([string]$Parent, [string]$RelativePath, $Length, [string]$Hash)
    if ([string]::IsNullOrWhiteSpace($RelativePath) -or
        [IO.Path]::IsPathRooted($RelativePath) -or $RelativePath -match ':' -or
        @($RelativePath -split '[\\/]' | Where-Object { $_ -in @('', '.', '..') }).Count -gt 0 -or
        $Hash -notmatch '^[a-fA-F0-9]{64}$') {
        throw 'Invalid backup file evidence.'
    }
    $candidate = [IO.Path]::GetFullPath((Join-Path $Parent $RelativePath))
    if (-not $candidate.StartsWith("$Parent\", [StringComparison]::OrdinalIgnoreCase) -or
        -not $verified.Add($candidate) -or
        -not (Test-Path -LiteralPath $candidate -PathType Leaf)) {
        throw "Missing, duplicate or out-of-scope backup file: $candidate"
    }
    $item = Get-Item -LiteralPath $candidate
    if ($item.Length -ne [long]$Length -or
        (Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash -ne $Hash) {
        throw "Backup file integrity mismatch: $candidate"
    }
    $candidate
}

foreach ($name in $names) {
    $matches = @($packages | Where-Object publishedName -eq $name)
    if ($matches.Count -ne 1) { throw "Missing or duplicate package evidence: $name" }
    $package = $matches[0]
    $parent = Join-Path (Join-Path $root 'driver-packages') $name
    $files = @($package.files)
    if ($files.Count -eq 0) { throw "No driver files: $name" }
    $hasMatchingInf = $false
    foreach ($file in $files) {
        $candidate = Assert-BackupFile -Parent $parent -RelativePath $file.relativePath -Length $file.length -Hash $file.sha256
        if ([IO.Path]::GetExtension($candidate) -eq '.inf' -and $file.sha256 -eq $package.infSha256) {
            $hasMatchingInf = $true
        }
    }
    if (-not $hasMatchingInf) { throw "Matching exported INF is missing: $name" }
}

$expectedRegistry = @{
    'dfgt-oem.reg' = 'HKLM\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
    'dfgt-oem-user.reg' = 'HKCU\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
    'logitech-ffb-com-x64.reg' = 'HKLM\SOFTWARE\Classes\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
    'logitech-ffb-com-x86.reg' = 'HKLM\SOFTWARE\Classes\WOW6432Node\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
}
$registryEvidence = @($snapshot.registryEvidence)
if ($registryEvidence.Count -ne $expectedRegistry.Count) { throw 'Incomplete registry evidence.' }
$registryRoot = Join-Path $root 'registry'
foreach ($name in $expectedRegistry.Keys) {
    $matches = @($registryEvidence | Where-Object file -eq $name)
    if ($matches.Count -ne 1 -or $matches[0].key -ne $expectedRegistry[$name]) {
        throw "Missing or unexpected registry evidence: $name"
    }
    $record = $matches[0]
    if ($record.status -eq 'exported') {
        $null = Assert-BackupFile -Parent $registryRoot -RelativePath $name -Length $record.length -Hash $record.sha256
    }
    elseif ($record.status -eq 'absent') {
        if ($record.length -ne 0 -or $null -ne $record.sha256 -or
            (Test-Path -LiteralPath (Join-Path $registryRoot $name))) {
            throw "Inconsistent absent registry evidence: $name"
        }
    }
    else { throw "Unknown registry evidence status: $name" }
}

foreach ($entry in $entries) {
    if (-not $entry.PSIsContainer -and -not $verified.Contains($entry.FullName)) {
        throw "Unrecorded backup file: $($entry.FullName)"
    }
}

[ordered]@{
    verified = $true
    restoreAuthorized = $false
    backupDirectory = $root
    packages = $names
    verifiedFileCount = $verified.Count - 1
    registryExportCount = @($registryEvidence | Where-Object status -eq 'exported').Count
    limitations = @(
        'Checks consistency with the local manifest, not authenticity or completeness of the original Windows installation.',
        'Does not verify that registry contents are safe to import or that old drivers can load under current security policy.',
        'Does not restore, register or remove anything. The legacy Virtual Bus is not included.'
    )
} | ConvertTo-Json -Depth 5
