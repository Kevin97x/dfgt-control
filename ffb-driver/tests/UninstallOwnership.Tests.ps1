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
    param([string]$Name,[scriptblock]$Change,[string]$ExpectedError = '')
    $fixture = New-Fixture
    & $Change $fixture
    $actualError = ''
    try {
        $owned = @(Get-VerifiedDfgtOwnedFiles -InstallRoot $root -Manifest $fixture -Account 'FixtureUser')
        if ($owned.Count -ne 5) { throw 'Unexpected owned file count' }
    }
    catch { $actualError = $_.Exception.Message }
    if (($ExpectedError -eq '' -and $actualError -ne '') -or
        ($ExpectedError -ne '' -and $actualError -notmatch $ExpectedError)) {
        throw "FAILED: $Name; expected '$ExpectedError', got '$actualError'"
    }
    $script:passed++
    Write-Host "PASS: $Name"
}
try {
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
