# Synthetic files only. No worker, elevation, registry or real installation.
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\scripts\InstallPreflight.ps1"
. "$PSScriptRoot\..\scripts\UninstallOwnership.ps1"
. "$PSScriptRoot\..\setup\Recovery.ps1"

$base = Join-Path ([IO.Path]::GetTempPath()) ('DfgtRecovery-' + [guid]::NewGuid().ToString('N'))
$root = Join-Path $base 'DfgtControl'
$history = Join-Path $base 'Recovery'
$payload = Join-Path $base 'Payload'
$paths = 'bin\x64\DfgtDirectInputFfb.dll','bin\x86\DfgtDirectInputFfb.dll',
    'bin\x64\DfgtFfbBroker.exe','bin\x64\DfgtAgent.exe','bin\x64\DfgtControl.exe'
function Write-Fixture([string]$Folder, [string]$Label, [bool]$Installed) {
    $entries = foreach ($relative in $paths) {
        $file = Join-Path $Folder $relative
        New-Item -ItemType Directory -Path (Split-Path -Parent $file) -Force | Out-Null
        Set-Content -LiteralPath $file -Value ($Label + $relative)
        @{ path = if ($Installed) { $file } else { $relative }; sha256 = (Get-FileHash $file).Hash }
    }
    $name = if ($Installed) { 'install-manifest.json' } else { 'release-manifest.json' }
    @{ schemaVersion = 1; version = $Label; backup = 'first-install'; files = $entries; installedBy = 'fixture'
       installRoot = $Folder; providerClsid = '{806A045D-E7E8-491E-A607-31495A7BF4A3}' } |
        ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $Folder $name)
}
function Expect-Failure([scriptblock]$Run, [string]$Reason) {
    try { & $Run } catch {
        if ($_.Exception.Message -like "*$Reason*") { return }
        throw
    }
    throw "Expected rejection: $Reason"
}
try {
    Write-Fixture $root '0.3.0' $true
    Write-Fixture $payload '0.4.0' $false
    $argsForSave = @{ Root = $root; History = $history; PackageRoot = $payload; Account = 'fixture'; Sid = 'test' }
    Expect-Failure { Save-DfgtRuntime @argsForSave -Action Rollback } 'No completed'
    Save-DfgtRuntime @argsForSave -Action Upgrade
    Write-Fixture $root '0.4.0' $true
    Save-DfgtRuntime @argsForSave -Action Repair
    $argsForSave.Sid = 'other'
    Expect-Failure { Save-DfgtRuntime @argsForSave -Action Rollback } 'account mismatch'
    $argsForSave.Sid = 'test'
    $liveManifest = Join-Path $root 'install-manifest.json'
    $original = Get-Content -LiteralPath $liveManifest -Raw
    $original.Replace('first-install','other-install') | Set-Content -LiteralPath $liveManifest
    Expect-Failure { Save-DfgtRuntime @argsForSave -Action Rollback } 'installation mismatch'
    Set-Content -LiteralPath $liveManifest -Value $original
    Save-DfgtRuntime @argsForSave -Action Rollback
    foreach ($path in $paths) {
        if ((Get-Content -LiteralPath (Join-Path $payload $path)) -ne "0.3.0$path") { throw 'Incorrect rollback data.' }
        if ((Get-Content -LiteralPath (Join-Path $root $path)) -ne "0.4.0$path") { throw 'Live fixture modified.' }
    }
    $upgrade = Get-ChildItem -LiteralPath $history -Directory -Filter 'Upgrade-*'
    Add-Content -LiteralPath (Join-Path $upgrade.FullName $paths[0]) -Value 'changed'
    Expect-Failure { Save-DfgtRuntime @argsForSave -Action Rollback } 'integrity mismatch'
    Add-Content -LiteralPath (Join-Path $root $paths[1]) -Value 'changed'
    Expect-Failure { Save-DfgtRuntime @argsForSave -Action Remove } 'integrity mismatch'
    Write-Host 'Setup snapshot, repair isolation, rollback staging, owner and tamper checks passed.'
} finally {
    $resolved = (Resolve-Path -LiteralPath $base).Path
    if ($resolved -eq $base -and (Split-Path -Leaf $resolved) -match '^DfgtRecovery-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
