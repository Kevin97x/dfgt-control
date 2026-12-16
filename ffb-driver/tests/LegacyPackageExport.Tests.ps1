[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\LegacyPackageExport.ps1')
$script:passed = 0
function New-Fixture {
    @(
        [pscustomobject]@{ Driver = 'oem71.inf'; OriginalFileName = 'C:\Store\wmjoyhid.inf'; ProviderName = 'Logitech'; Version = [version]'5.9.129.0' }
        [pscustomobject]@{ Driver = 'oem72.inf'; OriginalFileName = 'C:\Store\wmvirhid.inf'; ProviderName = 'Logitech'; Version = [version]'5.9.129.0' }
        [pscustomobject]@{ Driver = 'oem73.inf'; OriginalFileName = 'C:\Store\wmbenum.inf'; ProviderName = 'Logitech'; Version = [version]'5.9.129.0' }
        [pscustomobject]@{ Driver = 'oem74.inf'; OriginalFileName = 'C:\Store\lghub.inf'; ProviderName = 'Logitech'; Version = [version]'2026.0.0.0' }
    )
}
function Assert-True {
    param([bool]$Condition,[string]$Name)
    if (-not $Condition) { throw "FAILED: $Name" }
    $script:passed++
    Write-Host "PASS: $Name"
}
function Assert-Throws {
    param([scriptblock]$Action,[string]$Pattern,[string]$Name)
    $message = ''
    try { & $Action | Out-Null } catch { $message = $_.Exception.Message }
    Assert-True ($message -match $Pattern) $Name
}
$fixture = New-Fixture
$plan = @(Get-LegacyPackageExportPlan -DriverStore $fixture)
Assert-True ($plan.Count -eq 3) 'Select three original package families'
Assert-True (@($plan | Where-Object publishedName -eq 'oem74.inf').Count -eq 0) 'Exclude G HUB'
Assert-True (@($plan | Where-Object removalAuthorized).Count -eq 0) 'Never authorize package removal'
Assert-Throws { Get-LegacyPackageExportPlan -DriverStore @($fixture[0],$fixture[2]) } 'exactly one' 'Reject missing virtual HID package'
Assert-Throws { Get-LegacyPackageExportPlan -DriverStore ($fixture + $fixture[0]) } 'exactly one' 'Reject duplicate package family'
$fixture = New-Fixture
$fixture[1].ProviderName = 'Other'
Assert-Throws { Get-LegacyPackageExportPlan -DriverStore $fixture } 'package identity' 'Reject wrong provider'
$fixture = New-Fixture
$fixture[1].Version = [version]'1.0.0.0'
Assert-Throws { Get-LegacyPackageExportPlan -DriverStore $fixture } 'package identity' 'Reject untested version'
$fixture = New-Fixture
$fixture[1].Driver = $fixture[0].Driver
Assert-Throws { Get-LegacyPackageExportPlan -DriverStore $fixture } 'package identity' 'Reject duplicate OEM identity'

$temp = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-package-test-' + [guid]::NewGuid().ToString('N'))
try {
    New-Item -ItemType Directory -Path $temp | Out-Null
    $package = $plan[0]
    foreach ($name in $package.requiredFiles) {
        Set-Content -LiteralPath (Join-Path $temp $name) -Value "Synthetic fixture: $name"
    }
    $inf = Join-Path $temp $package.originalName
    $hash = (Get-FileHash -LiteralPath $inf).Hash
    $evidence = @(Get-LegacyExportFileEvidence -Directory $temp -Package $package -PublishedInfHash $hash)
    Assert-True ($evidence.Count -eq $package.requiredFiles.Count) 'Verify exported files and hashes'
    Set-Content -LiteralPath $inf -Value 'changed INF'
    Assert-Throws { Get-LegacyExportFileEvidence -Directory $temp -Package $package -PublishedInfHash $hash } 'does not match' 'Reject different INF'
    Remove-Item -LiteralPath (Join-Path $temp 'WmFilter.sys')
    Assert-Throws { Get-LegacyExportFileEvidence -Directory $temp -Package $package -PublishedInfHash $hash } 'required export file' 'Reject missing driver file'
}
finally {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
function New-Envelope {
    param([string]$Json)
    [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($Json))
}
$fixture = New-Fixture
$rows = @($fixture | ForEach-Object {
    [pscustomobject]@{
        Driver = $_.Driver
        OriginalFileName = $_.OriginalFileName
        ProviderName = $_.ProviderName
        Version = [string]$_.Version
    }
})
$rows[0].OriginalFileName = 'C:\Störé\wmjoyhid.inf'
$envelope = New-Envelope (ConvertTo-Json -InputObject $rows -Compress)
$decoded = @(ConvertFrom-LegacyDriverStoreEnvelope -Lines @($envelope) -ExitCode 0)
Assert-True ($decoded.Count -eq 4 -and $decoded[0].OriginalFileName -ceq $rows[0].OriginalFileName) 'Preserve Unicode paths across Windows PowerShell bridge'
Assert-True (@(Get-LegacyPackageExportPlan -DriverStore $decoded).Count -eq 3) 'Decoded versions and identities feed export plan'
Assert-True (@(ConvertFrom-LegacyDriverStoreEnvelope -Lines @((New-Envelope '[]')) -ExitCode 0).Count -eq 0) 'Preserve empty inventory'
Assert-Throws { ConvertFrom-LegacyDriverStoreEnvelope -Lines @($envelope) -ExitCode 1 } 'failed \(exit 1\)' 'Reject child process failure'
Assert-Throws { ConvertFrom-LegacyDriverStoreEnvelope -Lines @($envelope,'warning') -ExitCode 0 } 'Unexpected DISM' 'Reject extra child output'
Assert-Throws { ConvertFrom-LegacyDriverStoreEnvelope -Lines @() -ExitCode 0 } 'Unexpected DISM' 'Reject absent child output'
Assert-Throws { ConvertFrom-LegacyDriverStoreEnvelope -Lines @('aaaa') -ExitCode 0 } 'Invalid DISM' 'Reject invalid envelope'
Assert-Throws { ConvertFrom-LegacyDriverStoreEnvelope -Lines @((New-Envelope '{}')) -ExitCode 0 } 'Expected a DISM inventory array' 'Reject nonarray JSON'
# Real read-only Windows runner integration: exercise the exact DISM bridge,
# not just synthetic fixtures. A hosted runner need not have Logitech drivers.
$actual = @(Get-LegacyDriverStoreInventory)
Assert-True (@($actual | Where-Object { $_.Driver -isnot [string] }).Count -eq 0) 'Live Windows PowerShell DISM inventory bridge'

# Independent archive verification, with synthetic files only.
$temp = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-archive-test-' + [guid]::NewGuid().ToString('N'))
try {
    New-Item -ItemType Directory -Path $temp | Out-Null
    $plan = @(Get-LegacyPackageExportPlan -DriverStore @(New-Fixture))
    $records = @(foreach ($package in $plan) {
        $dir = Join-Path $temp $package.publishedName
        New-Item -ItemType Directory -Path $dir | Out-Null
        foreach ($name in $package.requiredFiles) {
            Set-Content -LiteralPath (Join-Path $dir $name) -Value "Synthetic fixture: $name"
        }
        $hash = (Get-FileHash -LiteralPath (Join-Path $dir $package.originalName)).Hash
        [ordered]@{
            originalName = $package.originalName
            publishedName = $package.publishedName
            version = $package.version
            infSha256 = $hash
            files = @(Get-LegacyExportFileEvidence -Directory $dir -Package $package -PublishedInfHash $hash)
        }
    })
    $manifest = [ordered]@{
        schemaVersion = 1; kind = 'legacy-package-export-only'
        removalAuthorized = $false; restoreAuthorized = $false
        computer = 'TEST-PC'; account = 'TEST-PC\test'; windowsBuild = '12345'
        packages = $records
    }
    $manifestPath = Join-Path $temp 'package-export-manifest.json'
    function Save-FixtureManifest {
        $manifest | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $manifestPath
    }
    $verify = { Test-LegacyPackageArchive -Directory $temp -Computer 'TEST-PC' -Account 'TEST-PC\test' -WindowsBuild '12345' }
    Save-FixtureManifest
    $result = & $verify
    Assert-True ($result.verified -and $result.packageCount -eq 3 -and $result.fileCount -eq 15) 'Verify complete archive'
    Assert-True (-not $result.removalAuthorized -and -not $result.restoreAuthorized) 'Verification grants no authorization'
    Assert-Throws { Test-LegacyPackageArchive -Directory $temp -Computer 'OTHER' -Account 'TEST-PC\test' -WindowsBuild '12345' } 'mismatch' 'Reject different computer'
    Assert-Throws { Test-LegacyPackageArchive -Directory $temp -Computer 'TEST-PC' -Account 'OTHER' -WindowsBuild '12345' } 'mismatch' 'Reject different account'
    Assert-Throws { Test-LegacyPackageArchive -Directory $temp -Computer 'TEST-PC' -Account 'TEST-PC\test' -WindowsBuild '99999' } 'mismatch' 'Reject different build'
    $manifest.restoreAuthorized = $true
    Save-FixtureManifest
    Assert-Throws $verify 'authorization state' 'Reject authorized restore manifest'
    $manifest.restoreAuthorized = $false
    Save-FixtureManifest
    $extra = Join-Path $temp 'extra.txt'
    Set-Content -LiteralPath $extra -Value 'unexpected'
    Assert-Throws $verify 'root entries' 'Reject extra archive root file'
    Remove-Item -LiteralPath $extra
    $target = Join-Path (Join-Path $temp $plan[0].publishedName) 'WmFilter.sys'
    Set-Content -LiteralPath $target -Value 'changed'
    Assert-Throws $verify 'file evidence mismatch' 'Reject changed kernel file'
    Set-Content -LiteralPath $target -Value 'Synthetic fixture: WmFilter.sys'
    $extra = Join-Path (Split-Path -Parent $target) 'extra.sys'
    Set-Content -LiteralPath $extra -Value 'unexpected'
    Assert-Throws $verify 'file count mismatch' 'Reject extra package file'
    Remove-Item -LiteralPath $extra
    $record = $records[0].files[0]
    $oldPath = $record.relativePath
    $record.relativePath = '..\outside.sys'
    Save-FixtureManifest
    Assert-Throws $verify 'file evidence mismatch' 'Reject out-of-scope manifest file path'
    $record.relativePath = $oldPath
    Save-FixtureManifest
    Remove-Item -LiteralPath $target
    Assert-Throws $verify 'required export file' 'Reject missing kernel file'
}
finally {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
Write-Host "Legacy package export tests passed: $script:passed"
