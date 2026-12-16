[CmdletBinding()]
param([string]$BackupRoot = (Join-Path $env:ProgramData 'DfgtControl\package-exports'))

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'LegacyPackageExport.ps1')
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if ($PSVersionTable.PSVersion.Major -lt 7 -or -not [Environment]::Is64BitProcess -or
    -not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Use elevated 64-bit PowerShell 7 or later.'
}

# Structured DISM inventory includes packages without connected devices.
# Do not parse localized PnPUtil labels or guess OEM package numbers.
$plan = @(Get-LegacyPackageExportPlan -DriverStore @(Get-LegacyDriverStoreInventory))
if ($plan.Count -ne 3) { throw 'Incomplete legacy package export plan.' }
$pnputil = Join-Path $env:SystemRoot 'System32\pnputil.exe'
$root = [IO.Path]::GetFullPath($BackupRoot)
$backup = Join-Path $root ('packages-' + [guid]::NewGuid().ToString('N'))
if (Test-Path -LiteralPath $backup) { throw 'Export directory already exists.' }

# Validate the intended INF files before creating the backup.
$initialHashes = @{}
foreach ($package in $plan) {
    $sourceInf = Join-Path $env:windir "INF\$($package.publishedName)"
    $initialHashes[$package.publishedName] = (Get-FileHash -LiteralPath $sourceInf -Algorithm SHA256).Hash
}
New-Item -ItemType Directory -Path $backup | Out-Null
$ancestor = Get-Item -LiteralPath $backup -Force
while ($null -ne $ancestor) {
    if ($ancestor.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw 'Export path contains a reparse point.'
    }
    $ancestor = $ancestor.Parent
}
$records = @(
    foreach ($package in $plan) {
        $sourceInf = Join-Path $env:windir "INF\$($package.publishedName)"
        $expectedHash = $initialHashes[$package.publishedName]
        if ((Get-FileHash -LiteralPath $sourceInf -Algorithm SHA256).Hash -ne $expectedHash) {
            throw 'Published INF changed during export planning.'
        }
        $destination = Join-Path $backup $package.publishedName
        New-Item -ItemType Directory -Path $destination | Out-Null
        & $pnputil /export-driver $package.publishedName $destination | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Driver export failed: $($package.publishedName)" }
        $files = @(Get-LegacyExportFileEvidence -Directory $destination -Package $package -PublishedInfHash $expectedHash)
        if ((Get-FileHash -LiteralPath $sourceInf -Algorithm SHA256).Hash -ne $expectedHash) {
            throw 'Published INF changed during export.'
        }
        [ordered]@{
            originalName = $package.originalName
            publishedName = $package.publishedName
            version = $package.version
            infSha256 = $expectedHash
            files = $files
        }
    }
)
# Deliberately separate schema and filename from the removal snapshot.
# Partial exports are retained for review, but no manifest is written on failure.
$result = [ordered]@{
    schemaVersion = 1
    kind = 'legacy-package-export-only'
    removalAuthorized = $false
    restoreAuthorized = $false
    computer = $env:COMPUTERNAME
    account = $identity.Name
    windowsBuild = [string](Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).BuildNumber
    backupDirectory = $backup
    capturedAt = [DateTime]::UtcNow.ToString('o')
    packages = $records
    limitations = @(
        'Package files only; registry, application state and system recovery are separate.',
        'Matching files do not establish publisher authenticity or that recovery will work.',
        'No driver is installed, removed, stopped or disabled.'
    )
}
$result | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $backup 'package-export-manifest.json') -Encoding utf8
$result | ConvertTo-Json -Depth 8
