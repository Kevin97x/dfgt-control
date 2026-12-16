[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\InstallPreflight.ps1')
$temp = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-install-test-' + [guid]::NewGuid().ToString('N'))
$package = Join-Path $temp 'package'
$target = Join-Path $temp 'DfgtControl'
$manifestPath = Join-Path $package 'release-manifest.json'
$script:passed = 0

function New-Fixture {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
    New-Item -ItemType Directory -Path (Join-Path $package 'bin\x64'), (Join-Path $package 'bin\x86') -Force | Out-Null
    $files = @(
        foreach ($relative in @('bin\x64\DfgtDirectInputFfb.dll','bin\x86\DfgtDirectInputFfb.dll','bin\x64\DfgtFfbBroker.exe','bin\x64\DfgtAgent.exe','bin\x64\DfgtControl.exe')) {
            $path = Join-Path $package $relative
            Set-Content -LiteralPath $path -Value 'test fixture, not executable'
            [pscustomobject]@{ path = $relative; sha256 = (Get-FileHash -LiteralPath $path).Hash }
        }
    )
    [pscustomobject]@{ schemaVersion = 1; files = $files }
}
function Invoke-Check {
    param([string]$Name,[scriptblock]$Change,[scriptblock]$Check,[string]$ExpectedError = '')
    $fixture = New-Fixture
    & $Change $fixture
    if (-not (Test-Path -LiteralPath $manifestPath)) {
        $fixture | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifestPath
    }
    $actualError = ''
    try { & $Check }
    catch { $actualError = $_.Exception.Message }
    if (($ExpectedError -eq '' -and $actualError -ne '') -or
        ($ExpectedError -ne '' -and $actualError -notmatch $ExpectedError)) {
        throw "FAILED: $Name; expected '$ExpectedError', got '$actualError'"
    }
    $script:passed++
    Write-Host "PASS: $Name"
}
$runtimeCheck = {
    $runtime = @(Get-VerifiedReleaseRuntime -PackageRoot $package)
    if ($runtime.Count -ne 5) { throw 'Unexpected runtime file count' }
}
$targetCheck = { Assert-DfgtInstallTarget -InstallRoot $target -ExpectedRoot $target }
try {
    Invoke-Check 'Valid package' {} $runtimeCheck
    Invoke-Check 'Invalid manifest version' { param($f) $f.schemaVersion = 2 } $runtimeCheck 'Unsupported release manifest'
    Invoke-Check 'Missing runtime evidence' { param($f) $f.files = @($f.files[0]) } $runtimeCheck 'ambiguous release runtime evidence'
    Invoke-Check 'Duplicate runtime evidence' { param($f) $f.files += $f.files[0] } $runtimeCheck 'ambiguous release runtime evidence'
    Invoke-Check 'Changed binary' { Set-Content -LiteralPath (Join-Path $package 'bin\x64\DfgtAgent.exe') -Value 'changed' } $runtimeCheck 'integrity mismatch'
    Invoke-Check 'Missing binary' { Remove-Item -LiteralPath (Join-Path $package 'bin\x64\DfgtAgent.exe') } $runtimeCheck 'integrity mismatch'
    Invoke-Check 'Missing release manifest' {} { Remove-Item -LiteralPath $manifestPath; & $runtimeCheck } 'Release manifest missing'
    Invoke-Check 'Fresh default target' {} $targetCheck
    Invoke-Check 'Wrong target' {} { Assert-DfgtInstallTarget -InstallRoot (Join-Path $temp 'other') -ExpectedRoot $target } 'protected default'
    Invoke-Check 'Existing unowned files' { New-Item -ItemType Directory -Path $target | Out-Null; Set-Content -LiteralPath (Join-Path $target 'extra.txt') -Value 'keep' } $targetCheck 'not empty'
    Invoke-Check 'Repair without manifest' {} { Assert-DfgtInstallTarget -InstallRoot $target -ExpectedRoot $target -Repair } 'Repair requires'
    Invoke-Check 'Repair target with manifest' { New-Item -ItemType Directory -Path $target | Out-Null; Set-Content -LiteralPath (Join-Path $target 'install-manifest.json') -Value '{}' } { Assert-DfgtInstallTarget -InstallRoot $target -ExpectedRoot $target -Repair }
    Write-Host "Installer preflight tests passed: $script:passed"
}
finally {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
