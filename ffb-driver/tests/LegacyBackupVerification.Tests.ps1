[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$verify = Join-Path $PSScriptRoot '..\scripts\Test-LegacyBackup.ps1'
$root = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-backup-test-' + [guid]::NewGuid().ToString('N'))
$packageRoot = Join-Path $root 'driver-packages\oem32.inf'
$registryRoot = Join-Path $root 'registry'
$inf = Join-Path $packageRoot 'wmjoyhid.inf'
$payload = Join-Path $packageRoot 'fixture.sys'
$reg = Join-Path $registryRoot 'dfgt-oem.reg'
$manifest = Join-Path $root 'snapshot.json'
$script:passed = 0

function New-Fixture {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
    New-Item -ItemType Directory -Path $packageRoot, $registryRoot -Force | Out-Null
    Set-Content -LiteralPath $inf -Value 'USB\VID_046D&PID_C29A'
    Set-Content -LiteralPath $payload -Value 'synthetic data'
    Set-Content -LiteralPath $reg -Value 'synthetic registry fixture; never imported'
    $files = @(
        foreach ($file in @($inf, $payload)) {
            @{
                relativePath = Split-Path $file -Leaf
                length = (Get-Item -LiteralPath $file).Length
                sha256 = (Get-FileHash -LiteralPath $file).Hash
            }
        }
    )
    @{
        schemaVersion = 2
        backupEvidenceVersion = 1
        windowsBuild = [string](Get-CimInstance Win32_OperatingSystem).BuildNumber
        computer = $env:COMPUTERNAME
        account = [Security.Principal.WindowsIdentity]::GetCurrent().Name
        dfgtHardwareId = 'VID_046D&PID_C29A'
        dfgtPackages = @('oem32.inf')
        packageEvidence = @(@{ publishedName = 'oem32.inf'; infSha256 = $files[0].sha256; files = $files })
        registryEvidence = @(
            @{ file = 'dfgt-oem.reg'; key = 'HKLM\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'; status = 'exported'; length = (Get-Item -LiteralPath $reg).Length; sha256 = (Get-FileHash -LiteralPath $reg).Hash },
            @{ file = 'dfgt-oem-user.reg'; key = 'HKCU\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'; status = 'absent'; length = 0; sha256 = $null },
            @{ file = 'logitech-ffb-com-x64.reg'; key = 'HKLM\SOFTWARE\Classes\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'; status = 'absent'; length = 0; sha256 = $null },
            @{ file = 'logitech-ffb-com-x86.reg'; key = 'HKLM\SOFTWARE\Classes\WOW6432Node\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'; status = 'absent'; length = 0; sha256 = $null }
        )
    }
}
function Invoke-Check {
    param([string]$Name, [scriptblock]$Change, [string]$ExpectedError = '')
    $fixture = New-Fixture
    & $Change $fixture
    $fixture | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $manifest
    $actualError = ''
    try {
        $result = & $verify -BackupDirectory $root | ConvertFrom-Json
        if (-not $result.verified -or $result.restoreAuthorized -or $result.verifiedFileCount -ne 3) {
            throw 'Unexpected successful result.'
        }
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
    Invoke-Check 'Valid backup' {}
    Invoke-Check 'Different computer' { param($f) $f.computer = 'WRONG-PC' } 'does not match'
    Invoke-Check 'Different account' { param($f) $f.account = 'WRONG-ACCOUNT' } 'does not match'
    Invoke-Check 'Different Windows build' { param($f) $f.windowsBuild = '0' } 'does not match'
    Invoke-Check 'Unsupported evidence version' { param($f) $f.backupEvidenceVersion = 0 } 'Unsupported backup'
    Invoke-Check 'Missing package file' { Remove-Item -LiteralPath $payload } 'Missing, duplicate'
    Invoke-Check 'Modified package file' { Set-Content -LiteralPath $payload -Value 'changed' } 'integrity mismatch'
    Invoke-Check 'Modified registry export' { Set-Content -LiteralPath $reg -Value 'changed' } 'integrity mismatch'
    Invoke-Check 'Missing registry evidence' { param($f) $f.registryEvidence = @($f.registryEvidence[0]) } 'Incomplete registry'
    Invoke-Check 'Wrong registry scope' { param($f) $f.registryEvidence[0].key = 'HKLM\SOFTWARE\Unrelated' } 'unexpected registry'
    Invoke-Check 'Path traversal' { param($f) $f.packageEvidence[0].files[0].relativePath = '..\outside.inf' } 'Invalid backup file evidence'
    Invoke-Check 'Unrecorded file' { Set-Content -LiteralPath (Join-Path $root 'extra.txt') -Value 'unexpected' } 'Unrecorded backup file'
    Invoke-Check 'Missing matching INF hash' { param($f) $f.packageEvidence[0].infSha256 = 'bad' } 'Matching exported INF'
    Write-Host "Legacy backup verification tests passed: $script:passed"
}
finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
