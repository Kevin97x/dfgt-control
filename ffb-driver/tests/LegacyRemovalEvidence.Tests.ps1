[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\LegacyRemovalEvidence.ps1')

# These tests use only temporary files and synthetic PnP binding records.
$root = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-removal-' + [guid]::NewGuid().ToString('N'))
$backup = Join-Path $root 'backup'
$published = Join-Path $root 'oem32.inf'
$exported = Join-Path $backup 'wmjoyhid.inf'
$payload = Join-Path $backup 'WmFilter.sys'
$infText = 'USB\VID_046D&PID_C29A'
$script:passed = 0

function New-Fixture {
    Set-Content -LiteralPath $published -Value $infText
    Copy-Item -LiteralPath $published -Destination $exported -Force
    Set-Content -LiteralPath $payload -Value 'synthetic data, not a driver'
    $binding = [pscustomobject]@{
        DeviceID = 'USB\VID_046D&PID_C29A\TEST'
        InfName = 'oem32.inf'
        DriverProviderName = 'Logitech'
    }
    $files = @(
        foreach ($file in @($exported, $payload)) {
            [pscustomobject]@{
                relativePath = Split-Path $file -Leaf
                length = (Get-Item -LiteralPath $file).Length
                sha256 = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
            }
        }
    )
    @{
        Evidence = [pscustomobject]@{
            publishedName = 'oem32.inf'
            infSha256 = (Get-FileHash -LiteralPath $published -Algorithm SHA256).Hash
            devices = @($binding)
            files = $files
        }
        Current = @($binding.PSObject.Copy())
    }
}

function Invoke-Check {
    param([string]$Name, [scriptblock]$Change, [string]$ExpectedError = '')
    $fixture = New-Fixture
    & $Change $fixture
    $actualError = ''
    try {
        Assert-DfgtWheelPackageEvidence -PackageName 'oem32.inf' -Evidence $fixture.Evidence `
            -PackageRoot $backup -PublishedInfPath $published -CurrentBindings $fixture.Current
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
    New-Item -ItemType Directory -Path $backup -Force | Out-Null
    Invoke-Check 'Valid wheel-only evidence' {}
    Invoke-Check 'Reassigned OEM number' { Set-Content -LiteralPath $published -Value 'different package' } 'Published INF changed'
    Invoke-Check 'Missing published INF' { Remove-Item -LiteralPath $published } 'Published INF changed'
    Invoke-Check 'Legacy bus INF rejected' {
        param($f)
        Set-Content -LiteralPath $published -Value 'VID_046D&PID_C29A WmBEnum.sys'
        $f.Evidence.infSha256 = (Get-FileHash -LiteralPath $published).Hash
    } 'wheel-only migration scope'
    Invoke-Check 'Shared package with mouse' {
        param($f)
        $f.Current += [pscustomobject]@{
            DeviceID = 'USB\VID_046D&PID_C08B\TEST'; InfName = 'oem32.inf'; DriverProviderName = 'Logitech'
        }
    } 'Current bindings'
    Invoke-Check 'No current bindings' { param($f) $f.Current = @() } 'Current bindings'
    Invoke-Check 'No backup bindings' { param($f) $f.Evidence.devices = @() } 'Backup bindings'
    Invoke-Check 'Wrong provider' { param($f) $f.Current[0].DriverProviderName = 'Other' } 'Current bindings'
    Invoke-Check 'No exported files' { param($f) $f.Evidence.files = @() } 'No exported package files'
    Invoke-Check 'Export without matching INF' { param($f) $f.Evidence.files = @($f.Evidence.files[1]) } 'no INF matching'
    Invoke-Check 'Changed payload' { Set-Content -LiteralPath $payload -Value 'changed' } 'file changed'
    Invoke-Check 'Path traversal' { param($f) $f.Evidence.files[0].relativePath = '..\oem32.inf' } 'escaped'
    Invoke-Check 'Duplicate file evidence' { param($f) $f.Evidence.files += $f.Evidence.files[0] } 'duplicated'

    function Invoke-ScopeCheck {
        param([string]$Name,[AllowEmptyCollection()][object[]]$Devices,[string]$ExpectedError = '')
        $actualError = ''
        try { Assert-LegacyHistoricalMigrationScope -AllDevices $Devices }
        catch { $actualError = $_.Exception.Message }
        if (($ExpectedError -eq '' -and $actualError -ne '') -or
            ($ExpectedError -ne '' -and $actualError -notmatch $ExpectedError)) {
            throw "FAILED: $Name; expected '$ExpectedError', got '$actualError'"
        }
        $script:passed++
        Write-Host "PASS: $Name"
    }
    $ordinary = @(
        [pscustomobject]@{ InstanceId = 'USB\VID_046D&PID_C29A\TEST'; Present = $false }
        [pscustomobject]@{ InstanceId = 'HID\VID_046D&PID_C08B\TEST'; Present = $true }
        [pscustomobject]@{ InstanceId = 'USB\VID_046D&PID_C2940\TEST'; Present = $false }
    )
    Invoke-ScopeCheck 'Ordinary and unrelated identities do not trigger historical gate' $ordinary
    Invoke-ScopeCheck 'Reject disconnected C294 USB' ($ordinary + [pscustomobject]@{ InstanceId = 'USB\VID_046D&PID_C294\TEST'; Present = $false }) 'Historical C294'
    Invoke-ScopeCheck 'Reject C294 HID collection' ($ordinary + [pscustomobject]@{ InstanceId = 'HID\VID_046D&PID_C294&COL01\TEST'; Present = $false }) 'Historical C294'
    Invoke-ScopeCheck 'Reject connected C294' ($ordinary + [pscustomobject]@{ InstanceId = 'USB\VID_046D&PID_C294\TEST'; Present = $true }) 'Historical C294'
    Invoke-ScopeCheck 'Reject disconnected legacy virtual HID' ($ordinary + [pscustomobject]@{ InstanceId = 'LogiDevice\WmVirtualDevice\TEST'; Present = $false }) 'Historical C294'
    Invoke-ScopeCheck 'Reject empty inventory' @() 'inventory is empty'
    Invoke-ScopeCheck 'Reject missing identity' @([pscustomobject]@{ Present = $false }) 'Invalid all-device'
    Invoke-ScopeCheck 'Reject blank identity' @([pscustomobject]@{ InstanceId = ' ' }) 'Invalid all-device'
    Write-Host "Legacy removal evidence tests passed: $script:passed"
}
finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
