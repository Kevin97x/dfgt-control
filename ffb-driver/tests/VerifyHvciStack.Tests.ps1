[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Hardware-independent regression tests. All system queries are shadowed in
# this script scope. Only temporary fixture files are created; no registry,
# firmware, driver, or security configuration is changed.
$verifyScript = Join-Path $PSScriptRoot '..\scripts\Verify-HvciStack.ps1'
$tempRoot = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-verify-' + [guid]::NewGuid().ToString('N'))
$previousProgramFiles = $env:ProgramFiles
$testCount = 0

function Get-CimInstance {
    [CmdletBinding()]
    param([Parameter(Position = 0)][string]$ClassName, [string]$Namespace, [string]$Filter)
    switch ($ClassName) {
        'Win32_DeviceGuard' { $fixture.guard }
        'Win32_PnPSignedDriver' { $fixture.drivers }
        'Win32_SystemDriver' {
            if ($fixture.serviceQueryFails) { throw 'Simulated service query failure' }
            if ($fixture.runningLegacy -and $Filter -eq "Name = 'WmBEnum'") {
                [pscustomobject]@{ State = 'Running' }
            }
        }
        default { throw "Unexpected CIM class: $ClassName" }
    }
}

function Get-PnpDevice {
    [CmdletBinding()]
    param([switch]$PresentOnly)
    if (-not $PresentOnly) { throw 'Verifier must enumerate present devices only' }
    $fixture.devices
}

function Get-ItemPropertyValue {
    [CmdletBinding()]
    param([string]$LiteralPath, [string]$Name)
    switch ($Name) {
        'Enabled' { $fixture.hvciRegistry }
        'CLSID' { $fixture.clsid }
        default { throw "Unexpected registry value: $Name" }
    }
}

function Confirm-SecureBootUEFI {
    [CmdletBinding()]
    param()
    if ($fixture.secureBootFails) { throw 'Simulated Secure Boot query failure' }
    $fixture.secureBoot
}

function New-Fixture {
    $usbId = 'USB\VID_046D&PID_C29A\TEST'
    $hidId = 'HID\VID_046D&PID_C29A\TEST'
    @{
        guard = [pscustomobject]@{
            VirtualizationBasedSecurityStatus = 2
            SecurityServicesConfigured = @(2)
            SecurityServicesRunning = @(2)
            CodeIntegrityPolicyEnforcementStatus = 2
        }
        hvciRegistry = 1
        clsid = '{806A045D-E7E8-491E-A607-31495A7BF4A3}'
        secureBoot = $true
        secureBootFails = $false
        serviceQueryFails = $false
        runningLegacy = $false
        devices = @(
            foreach ($id in @($usbId, $hidId)) {
                [pscustomobject]@{ InstanceId = $id; FriendlyName = 'DFGT fixture'; Status = 'OK' }
            }
        )
        drivers = @(
            foreach ($id in @($usbId, $hidId)) {
                [pscustomobject]@{
                    DeviceID = $id; InfName = 'input.inf'
                    DriverProviderName = 'Microsoft'; IsSigned = $true
                }
            }
        )
    }
}

function Assert-Verification {
    param([string]$Name, [bool]$Expected)
    $result = & $verifyScript | ConvertFrom-Json
    if ($result.passed -isnot [bool] -or $result.passed -ne $Expected) {
        throw "$Name failed: expected passed=$Expected, got $($result.passed)"
    }
    Write-Host "PASS: $Name"
}

try {
    $env:ProgramFiles = $tempRoot
    $installRoot = Join-Path $tempRoot 'DfgtControl'
    New-Item -ItemType Directory -Path $installRoot -Force | Out-Null
    $payload = Join-Path $installRoot 'fixture.bin'
    $manifestPath = Join-Path $installRoot 'install-manifest.json'
    Set-Content -LiteralPath $payload -Value 'test fixture only'
    $manifest = @{
        files = @(@{ path = $payload; sha256 = (Get-FileHash -LiteralPath $payload -Algorithm SHA256).Hash })
    }
    $cases = @(
        @{ name = 'healthy fixture'; expected = $true; change = {} }
        @{ name = 'Secure Boot disabled'; expected = $false; change = { $fixture.secureBoot = $false } }
        @{ name = 'Secure Boot unavailable'; expected = $false; change = { $fixture.secureBootFails = $true } }
        @{ name = 'HVCI inactive'; expected = $false; change = { $fixture.guard.SecurityServicesRunning = @(0) } }
        @{ name = 'HVCI registry value absent'; expected = $false; change = { $fixture.hvciRegistry = $null } }
        @{ name = 'VBS inactive'; expected = $false; change = { $fixture.guard.VirtualizationBasedSecurityStatus = 1 } }
        @{ name = 'stale PnP records only'; expected = $false; change = { $fixture.devices = @() } }
        @{ name = 'USB node only'; expected = $false; change = { $fixture.devices = @($fixture.devices[0]) } }
        @{ name = 'HID node only'; expected = $false; change = { $fixture.devices = @($fixture.devices[1]) } }
        @{ name = 'missing signed driver'; expected = $false; change = { $fixture.drivers = @($fixture.drivers[0]) } }
        @{ name = 'legacy OEM driver'; expected = $false; change = { $fixture.drivers[0].InfName = 'oem32.inf' } }
        @{ name = 'unsigned driver'; expected = $false; change = { $fixture.drivers[0].IsSigned = $false } }
        @{ name = 'device error'; expected = $false; change = { $fixture.devices[0].Status = 'Error' } }
        @{ name = 'legacy bus running'; expected = $false; change = { $fixture.runningLegacy = $true } }
        @{ name = 'missing CLSID'; expected = $false; change = { $fixture.clsid = $null } }
        @{ name = 'missing manifest'; expected = $false; change = { Remove-Item -LiteralPath $manifestPath } }
        @{ name = 'empty manifest'; expected = $false; change = { '{"files":[]}' | Set-Content -LiteralPath $manifestPath } }
        @{ name = 'hash mismatch'; expected = $false; change = { @{ files = @(@{ path = $payload; sha256 = 'bad' }) } | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifestPath } }
    )
    foreach ($case in $cases) {
        $fixture = New-Fixture
        $manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifestPath
        . $case.change
        Assert-Verification -Name $case.name -Expected $case.expected
        $testCount++
    }
    $fixture = New-Fixture
    $manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifestPath
    $fixture.serviceQueryFails = $true
    $failedClosed = $false
    try { & $verifyScript | Out-Null }
    catch {
        if ($_.Exception.Message -notmatch 'Simulated service query failure') { throw }
        $failedClosed = $true
    }
    if (-not $failedClosed) { throw 'Service query failure did not fail closed' }
    $testCount++
    Write-Host "PASS: service query failure"
    Write-Host "Verification regression tests passed: $testCount"
}
finally {
    $env:ProgramFiles = $previousProgramFiles
    if (Test-Path -LiteralPath $tempRoot) {
        Remove-Item -LiteralPath $tempRoot -Recurse -Force
    }
}
