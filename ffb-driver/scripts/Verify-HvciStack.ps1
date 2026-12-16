[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$expectedClsid = '{806A045D-E7E8-491E-A607-31495A7BF4A3}'
$legacyServices = @('WmHidLo', 'WmFilter', 'WmVirHid', 'WmBEnum', 'WmXlCore')
$manifestPath = Join-Path $env:ProgramFiles `
    'DfgtControl\install-manifest.json'
$manifest = if (Test-Path -LiteralPath $manifestPath -PathType Leaf) {
    Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
}
else {
    $null
}

$fileChecks = @(
    if ($manifest) {
        foreach ($file in $manifest.files) {
            $exists = Test-Path -LiteralPath $file.path -PathType Leaf
            [ordered]@{
                path = $file.path
                exists = $exists
                hashMatch = $exists -and
                    (Get-FileHash -LiteralPath $file.path `
                        -Algorithm SHA256).Hash -eq [string]$file.sha256
            }
        }
    }
)

$deviceGuard = Get-CimInstance `
    -Namespace root\Microsoft\Windows\DeviceGuard `
    -ClassName Win32_DeviceGuard
$hvciRegistry = Get-ItemPropertyValue `
    -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity' `
    -Name Enabled -ErrorAction SilentlyContinue
$secureBoot = try {
    [pscustomobject]@{
        querySucceeded = $true
        enabled = [bool](Confirm-SecureBootUEFI)
        error = $null
    }
}
catch {
    [pscustomobject]@{
        querySucceeded = $false
        enabled = $null
        error = $_.Exception.Message
    }
}
$serviceChecks = @(
    foreach ($serviceName in $legacyServices) {
        $service = Get-CimInstance Win32_SystemDriver `
            -Filter "Name = '$serviceName'" -ErrorAction Stop
        [ordered]@{
            name = $serviceName
            present = [bool]$service
            state = if ($service) { $service.State } else { $null }
            running = [bool]$service -and $service.State -eq 'Running'
        }
    }
)
$ffRoots = @(
    'HKLM:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A\OEMForceFeedback',
    'HKCU:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A\OEMForceFeedback'
)
$providerChecks = @(
    foreach ($ffRoot in $ffRoots) {
        $actualClsid = Get-ItemPropertyValue -LiteralPath $ffRoot `
            -Name CLSID -ErrorAction SilentlyContinue
        [ordered]@{
            path = $ffRoot
            clsid = $actualClsid
            matches = $actualClsid -eq $expectedClsid
        }
    }
)
# Verify only present physical DFGT nodes; stale PnP records must not count.
$presentDevices = @(
    Get-PnpDevice -PresentOnly -ErrorAction Stop |
        Where-Object InstanceId -match '^(USB|HID)\\VID_046D&PID_C29A\\'
)
$signedDrivers = @(
    Get-CimInstance Win32_PnPSignedDriver -ErrorAction Stop |
        Where-Object DeviceID -match '^(USB|HID)\\VID_046D&PID_C29A\\'
)
$deviceChecks = @(
    foreach ($device in $presentDevices) {
        $driverMatches = @($signedDrivers | Where-Object DeviceID -eq $device.InstanceId)
        $driver = if ($driverMatches.Count -eq 1) { $driverMatches[0] } else { $null }
        [ordered]@{
            name = $device.FriendlyName
            interface = ($device.InstanceId -split '\\', 2)[0]
            status = $device.Status
            matchingDriverCount = $driverMatches.Count
            infName = if ($driver) { $driver.InfName } else { $null }
            provider = if ($driver) { $driver.DriverProviderName } else { $null }
            microsoftInbox = $device.Status -eq 'OK' -and
                $null -ne $driver -and $driver.InfName -eq 'input.inf' -and
                $driver.DriverProviderName -eq 'Microsoft' -and $driver.IsSigned -eq $true
        }
    }
)

$hvciRunning = $deviceGuard.SecurityServicesRunning -contains 2
$passed = $hvciRegistry -eq 1 -and
    $hvciRunning -and
    $deviceGuard.VirtualizationBasedSecurityStatus -eq 2 -and
    $secureBoot.querySucceeded -and $secureBoot.enabled -eq $true -and
    $manifest -and $fileChecks.Count -gt 0 -and
    -not ($fileChecks | Where-Object { -not $_.hashMatch }) -and
    (@($deviceChecks | Where-Object interface -eq 'USB').Count -gt 0) -and
    (@($deviceChecks | Where-Object interface -eq 'HID').Count -gt 0) -and
    -not ($deviceChecks | Where-Object { -not $_.microsoftInbox }) -and
    -not ($serviceChecks | Where-Object running) -and
    -not ($providerChecks | Where-Object { -not $_.matches })

[ordered]@{
    capturedAt = (Get-Date).ToString('o')
    passed = [bool]$passed
    secureBoot = $secureBoot
    hvci = [ordered]@{
        registryEnabled = $hvciRegistry
        virtualizationBasedSecurityStatus = `
            $deviceGuard.VirtualizationBasedSecurityStatus
        securityServicesConfigured = `
            $deviceGuard.SecurityServicesConfigured
        securityServicesRunning = $deviceGuard.SecurityServicesRunning
        running = $hvciRunning
        codeIntegrityPolicyEnforcementStatus = `
            $deviceGuard.CodeIntegrityPolicyEnforcementStatus
    }
    devices = $deviceChecks
    legacyServices = $serviceChecks
    provider = $providerChecks
    manifest = $manifestPath
    files = $fileChecks
} | ConvertTo-Json -Depth 8
