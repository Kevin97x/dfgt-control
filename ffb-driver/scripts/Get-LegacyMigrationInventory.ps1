[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Diagnostic only: this report never authorizes or performs package removal.
$wheelPattern = '^(USB|HID)\\VID_046D&PID_C29A\\'
$rootPattern = '^ROOT\\SYSTEM\\[^\\]+$'
$legacyNames = @('WmBEnum', 'WmFilter', 'WmHidLo', 'WmXlCore', 'WmVirHid', 'HidHide')
$bindings = @(Get-CimInstance -ClassName Win32_PnPSignedDriver -ErrorAction Stop)
$present = @(Get-PnpDevice -PresentOnly -ErrorAction Stop)
$presentIds = @($present | ForEach-Object { $_.InstanceId })

# OEM numbers are machine-specific. Discover candidates from actual bindings;
# inspect the published INF to distinguish the legacy bus from G HUB.
$potential = @(
    $bindings | Where-Object {
        $_.InfName -match '^oem[0-9]+\.inf$' -and (
            $_.DeviceID -match $wheelPattern -or
            ($_.DriverProviderName -eq 'Logitech' -and $_.DeviceID -match $rootPattern)
        )
    } | Select-Object -ExpandProperty InfName -Unique | Sort-Object
)

$packages = @(
    foreach ($infName in $potential) {
        $rows = @($bindings | Where-Object InfName -eq $infName)
        $wheelRows = @($rows | Where-Object DeviceID -match $wheelPattern)
        $rootRows = @($rows | Where-Object DeviceID -match $rootPattern)
        $infPath = Join-Path (Join-Path $env:windir 'INF') $infName
        $inf = Get-Content -LiteralPath $infPath -Raw -ErrorAction Stop
        $wheelEvidence = $inf -match '(?i)\bVID_046D&PID_C29A\b'
        $busEvidence = $inf -match '(?i)\bWmBEnum\.sys\b'
        $logitechOnly = @($rows | Where-Object DriverProviderName -ne 'Logitech').Count -eq 0
        $role = if ($wheelRows.Count -gt 0) {
            if ($wheelEvidence -and $logitechOnly -and -not $busEvidence) { 'wheel-candidate' }
            else { 'ambiguous' }
        }
        elseif ($busEvidence -and $logitechOnly -and -not $wheelEvidence) { 'legacy-bus-candidate' }
        elseif ($busEvidence) { 'ambiguous' }
        else { 'unrelated-root-package' }

        $otherRows = @(
            if ($role -eq 'wheel-candidate') {
                $rows | Where-Object DeviceID -notmatch $wheelPattern
            }
            elseif ($role -eq 'legacy-bus-candidate' -and $rootRows.Count -eq 1) {
                $rows | Where-Object DeviceID -ne $rootRows[0].DeviceID
            }
            else { $rows }
        )

        [ordered]@{
            publishedName = $infName
            role = $role
            wheelInfEvidence = $wheelEvidence
            legacyBusInfEvidence = $busEvidence
            logitechOnly = $logitechOnly
            driverVersions = @($rows | Select-Object -ExpandProperty DriverVersion -Unique)
            sharedOrAmbiguousBinding = $otherRows.Count -gt 0
            bindings = @(
                foreach ($row in $rows) {
                    [ordered]@{
                        name = $row.DeviceName
                        id = $row.DeviceID
                        provider = $row.DriverProviderName
                        present = $row.DeviceID -in $presentIds
                    }
                }
            )
            removalAuthorized = $false
        }
    }
)

$services = @(Get-CimInstance -ClassName Win32_SystemDriver -ErrorAction Stop)
$serviceChecks = @(
    foreach ($name in $legacyNames) {
        $found = @($services | Where-Object Name -eq $name)
        [ordered]@{
            name = $name
            present = $found.Count -gt 0
            states = @($found | Select-Object -ExpandProperty State)
        }
    }
)

[ordered]@{
    schemaVersion = 1
    readOnly = $true
    removalAuthorized = $false
    wheelPresent = @($present | Where-Object InstanceId -match $wheelPattern).Count -gt 0
    packages = $packages
    services = $serviceChecks
    limitations = @(
        'Only packages with observed CIM bindings are included; unbound driver-store packages may exist.',
        'An INF match and an apparently exclusive binding do not prove that removing a shared legacy package is safe.',
        'HidHide and unrelated Logitech software are reported but not changed.'
    )
} | ConvertTo-Json -Depth 8
