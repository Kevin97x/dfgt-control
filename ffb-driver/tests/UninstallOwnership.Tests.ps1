[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\UninstallOwnership.ps1')
$temp = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-uninstall-' + [guid]::NewGuid().ToString('N'))
$root = Join-Path $temp 'DfgtControl'
$script:passed = 0

function New-Fixture {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
    New-Item -ItemType Directory -Path (Join-Path $root 'bin\x64'), (Join-Path $root 'bin\x86') -Force | Out-Null
    $files = @(
        foreach ($relative in @('bin\x64\DfgtDirectInputFfb.dll','bin\x86\DfgtDirectInputFfb.dll','bin\x64\DfgtFfbBroker.exe','bin\x64\DfgtAgent.exe','bin\x64\DfgtControl.exe')) {
            $path = Join-Path $root $relative
            Set-Content -LiteralPath $path -Value 'test fixture, not executable'
            [pscustomobject]@{ path = $path; sha256 = (Get-FileHash -LiteralPath $path).Hash }
        }
    )
    [pscustomobject]@{
        installRoot = $root; installedBy = 'FixtureUser'
        providerClsid = '{806A045D-E7E8-491E-A607-31495A7BF4A3}'
        files = $files
    }
}
function Invoke-Check {
    param([string]$Name,[scriptblock]$Change,[string]$ExpectedError = '',[int]$Count = 5)
    $fixture = New-Fixture
    & $Change $fixture
    $actualError = ''
    try {
        $owned = @(Get-VerifiedDfgtOwnedFiles -InstallRoot $root -Manifest $fixture -Account 'FixtureUser')
        if ($owned.Count -ne $Count) { throw 'Unexpected owned file count' }
    }
    catch { $actualError = $_.Exception.Message }
    if (($ExpectedError -eq '' -and $actualError -ne '') -or
        ($ExpectedError -ne '' -and $actualError -notmatch $ExpectedError)) {
        throw "FAILED: $Name; expected '$ExpectedError', got '$actualError'"
    }
    $script:passed++
    Write-Host "PASS: $Name"
}
function Add-MaintenanceFixture($Fixture) {
    $dir = New-Item -ItemType Directory -Path (Join-Path $root 'maintenance')
    $records = foreach ($name in $DfgtMaintenanceFiles) {
        $path = Join-Path $dir.FullName $name
        Set-Content -LiteralPath $path -Value 'test'
        [pscustomobject]@{ path = $path; sha256 = (Get-FileHash -LiteralPath $path).Hash }
    }
    $Fixture | Add-Member -NotePropertyName maintenanceFiles -NotePropertyValue $records
}
try {
    Invoke-Check 'Installed launcher' { param($f) Add-MaintenanceFixture $f } -Count 9
    Invoke-Check 'Tampered launcher' { param($f) Add-MaintenanceFixture $f
        Set-Content -LiteralPath $f.maintenanceFiles[-1].path -Value 'modified'
    } 'Maintenance integrity mismatch'
    Invoke-Check 'Duplicate script' { param($f) Add-MaintenanceFixture $f
        $f.maintenanceFiles[0] = $f.maintenanceFiles[1]
    } 'Maintenance integrity mismatch'
    $entry = [pscustomobject]@{ InstallLocation = $root; DisplayName = 'DFGT Control'
        DfgtOwner = '{806A045D-E7E8-491E-A607-31495A7BF4A3}'; UninstallString = Get-DfgtUninstallCommand $root }
    Assert-DfgtAppOwner $root $entry
    foreach ($field in $entry.PSObject.Properties.Name) {
        $foreign = $entry.PSObject.Copy()
        $foreign.$field += ' unexpected'
        try { Assert-DfgtAppOwner $root $foreign; throw 'Accepted foreign registration' }
        catch { if ($_.Exception.Message -notmatch 'ownership mismatch') { throw } }
    }
    Invoke-Check 'Valid owned installation' {}
    Invoke-Check 'Different account' { param($f) $f.installedBy = 'Other' } 'identity or account mismatch'
    Invoke-Check 'Different root' { param($f) $f.installRoot = $temp } 'identity or account mismatch'
    Invoke-Check 'Different provider' { param($f) $f.providerClsid = 'other' } 'identity or account mismatch'
    Invoke-Check 'Incomplete manifest' { param($f) $f.files = @($f.files[0]) } 'runtime file count'
    Invoke-Check 'Duplicate evidence' { param($f) $f.files[1] = $f.files[0] } 'ambiguous runtime evidence'
    Invoke-Check 'External path' { param($f) $f.files[0].path = (Join-Path $temp 'outside.dll') } 'ambiguous runtime evidence'
    Invoke-Check 'Modified file' { param($f) Set-Content -LiteralPath $f.files[0].path -Value 'changed' } 'integrity mismatch'
    Invoke-Check 'Missing file' { param($f) Remove-Item -LiteralPath $f.files[0].path } 'integrity mismatch'
    Invoke-Check 'Unowned file' { Set-Content -LiteralPath (Join-Path $root 'extra.txt') -Value 'unowned' } 'Unowned files'
    Write-Host "Uninstall ownership tests passed: $script:passed"
}
finally {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
