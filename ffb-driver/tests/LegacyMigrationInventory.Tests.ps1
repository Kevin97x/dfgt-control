[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$scriptPath = Join-Path $PSScriptRoot '..\scripts\Get-LegacyMigrationInventory.ps1'
$wheelUsb = 'USB\VID_046D&PID_C29A\TEST'
$wheelHid = 'HID\VID_046D&PID_C29A\TEST'
$busId = 'ROOT\SYSTEM\0004'
$ghubId = 'ROOT\SYSTEM\0005'
$mouseId = 'USB\VID_046D&PID_C08B\TEST'

function New-Binding {
    param([string]$Id, [string]$Inf, [string]$Provider = 'Logitech')
    [pscustomobject]@{
        DeviceID = $Id; InfName = $Inf; DriverProviderName = $Provider
        DeviceName = 'fixture'; DriverVersion = '5.9.129.0'
    }
}

function Get-CimInstance {
    [CmdletBinding()]
    param([string]$ClassName)
    switch ($ClassName) {
        'Win32_PnPSignedDriver' { $fixture.bindings }
        'Win32_SystemDriver' { $fixture.services }
        default { throw "Unexpected CIM class $ClassName" }
    }
}

function Get-PnpDevice {
    [CmdletBinding()]
    param([switch]$PresentOnly)
    if (-not $PresentOnly) { throw 'Expected present-only PnP query' }
    foreach ($id in $fixture.present) { [pscustomobject]@{ InstanceId = $id } }
}

function Get-Content {
    [CmdletBinding()]
    param([string]$LiteralPath, [switch]$Raw)
    $name = Split-Path $LiteralPath -Leaf
    if (-not $fixture.infs.ContainsKey($name)) { throw "Missing fixture INF: $name" }
    $fixture.infs[$name]
}

function New-Fixture {
    @{
        bindings = @(
            (New-Binding $wheelUsb 'oem32.inf')
            (New-Binding $wheelHid 'oem32.inf')
            (New-Binding $busId 'oem40.inf')
            (New-Binding $ghubId 'oem25.inf')
            (New-Binding $mouseId 'oem37.inf')
        )
        present = @($wheelUsb, $wheelHid, $busId, $ghubId, $mouseId)
        infs = @{
            'oem32.inf' = 'USB\VID_046D&PID_C29A'
            'oem40.inf' = 'ServiceBinary = %12%\WmBEnum.sys'
            'oem25.inf' = 'ServiceBinary = %12%\LGHUBBus.sys'
        }
        services = @(
            [pscustomobject]@{ Name = 'WmBEnum'; State = 'Running' }
            [pscustomobject]@{ Name = 'HidHide'; State = 'Running' }
        )
    }
}

function Assert-True {
    param([bool]$Condition, [string]$Name)
    if (-not $Condition) { throw "FAILED: $Name" }
    Write-Host "PASS: $Name"
}

$fixture = New-Fixture
$r = & $scriptPath | ConvertFrom-Json
$wheel = @($r.packages | Where-Object publishedName -eq 'oem32.inf')[0]
$bus = @($r.packages | Where-Object publishedName -eq 'oem40.inf')[0]
$ghub = @($r.packages | Where-Object publishedName -eq 'oem25.inf')[0]
Assert-True ($r.readOnly -and -not $r.removalAuthorized -and @($r.packages | Where-Object removalAuthorized).Count -eq 0) 'No removal authorization'
Assert-True ($wheel.role -eq 'wheel-candidate' -and $wheel.bindings.Count -eq 2 -and -not $wheel.sharedOrAmbiguousBinding) 'Identify wheel package'
Assert-True ($bus.role -eq 'legacy-bus-candidate' -and -not $bus.sharedOrAmbiguousBinding) 'Identify legacy bus'
Assert-True ($ghub.role -eq 'unrelated-root-package' -and $ghub.sharedOrAmbiguousBinding) 'Distinguish G HUB'
Assert-True (@($r.packages | Where-Object publishedName -eq 'oem37.inf').Count -eq 0) 'Exclude mouse package'
Assert-True (@($r.services | Where-Object { $_.name -eq 'HidHide' -and $_.present }).Count -eq 1) 'Report HidHide without modifying it'

$fixture = New-Fixture
$fixture.bindings += New-Binding $mouseId 'oem32.inf'
$r = & $scriptPath | ConvertFrom-Json
Assert-True (@($r.packages | Where-Object { $_.publishedName -eq 'oem32.inf' -and $_.sharedOrAmbiguousBinding }).Count -eq 1) 'Flag shared wheel package'

$fixture = New-Fixture
$fixture.bindings += New-Binding 'ROOT\SYSTEM\0099' 'oem40.inf'
$r = & $scriptPath | ConvertFrom-Json
Assert-True (@($r.packages | Where-Object { $_.publishedName -eq 'oem40.inf' -and $_.sharedOrAmbiguousBinding }).Count -eq 1) 'Flag multiple bus bindings'

$fixture = New-Fixture
$fixture.present = @($busId, $ghubId)
$r = & $scriptPath | ConvertFrom-Json
Assert-True (-not $r.wheelPresent -and @($r.packages | Where-Object { $_.role -eq 'wheel-candidate' })[0].bindings[0].present -eq $false) 'Distinguish disconnected wheel'

$fixture = New-Fixture
$fixture.infs['oem32.inf'] = 'unrelated INF'
$r = & $scriptPath | ConvertFrom-Json
Assert-True (@($r.packages | Where-Object { $_.role -eq 'ambiguous' }).Count -eq 1) 'Flag mismatched INF'

$fixture = New-Fixture
$fixture.infs.Remove('oem40.inf')
$failedClosed = $false
try { & $scriptPath | Out-Null }
catch {
    if ($_.Exception.Message -notmatch 'Missing fixture INF') { throw }
    $failedClosed = $true
}
Assert-True $failedClosed 'Missing INF stops inventory'
Write-Host 'Legacy migration inventory tests passed: 11'
