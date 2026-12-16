[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'LegacyBusDiagnostics.ps1')

$inventory = & (Join-Path $PSScriptRoot 'Get-LegacyMigrationInventory.ps1') | ConvertFrom-Json
$targets = @(Get-LegacyDiagnosticTargets -Inventory $inventory)
$system32 = Join-Path $env:SystemRoot 'System32'
$pnputil = Join-Path $system32 'pnputil.exe'
$sc = Join-Path $system32 'sc.exe'
$reg = Join-Path $system32 'reg.exe'
foreach ($tool in @($pnputil, $sc, $reg)) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) { throw "Required Windows diagnostic tool is missing: $tool" }
}
$deviceReports = @(
    foreach ($target in $targets) {
        [ordered]@{
            target = $target
            details = Invoke-LegacyDiagnosticCommand -File $pnputil -Arguments @(
                '/enum-devices', '/instanceid', $target.id, '/relations', '/services', '/stack', '/drivers'
            )
        }
    }
)
# Capture known historical identities even if CIM omits disconnected bindings.
$allDevices = @(Get-PnpDevice -ErrorAction Stop)
$presentIds = @(Get-PnpDevice -PresentOnly -ErrorAction Stop | Select-Object -ExpandProperty InstanceId)
$historicalReports = @(
    foreach ($target in @(Get-LegacyHistoricalTargets -Devices $allDevices -PresentIds $presentIds)) {
        [ordered]@{
            target = $target
            details = Invoke-LegacyDiagnosticCommand -File $pnputil -Arguments @(
                '/enum-devices', '/instanceid', $target.id, '/deviceids', '/relations', '/services', '/stack', '/drivers'
            )
        }
    }
)
# Full, unparsed native output: do not infer package ownership from localized labels.
$driverStore = Invoke-LegacyDiagnosticCommand -File $pnputil -Arguments @('/enum-drivers', '/files')
$allDeviceDependencies = Invoke-LegacyDiagnosticCommand -File $pnputil -Arguments @(
    '/enum-devices', '/services', '/stack', '/relations'
)
$serviceReports = @(
    foreach ($name in @('WmBEnum','WmFilter','WmHidLo','WmXlCore','WmVirHid','HidHide')) {
        [ordered]@{
            name = $name
            configuration = Invoke-LegacyDiagnosticCommand -File $sc -Arguments @('qc', $name)
            directDependents = Invoke-LegacyDiagnosticCommand -File $sc -Arguments @('enumdepend', $name, '65536')
        }
    }
)
$hidClass = 'HKLM\SYSTEM\CurrentControlSet\Control\Class\{745A17A0-74D3-11D0-B6FE-00A0C90F57DA}'
$classFilters = @(
    foreach ($name in @('UpperFilters','LowerFilters')) {
        [ordered]@{
            name = $name
            value = Invoke-LegacyDiagnosticCommand -File $reg -Arguments @('query', $hidClass, '/v', $name)
        }
    }
)
[ordered]@{
    schemaVersion = 2
    readOnly = $true
    removalAuthorized = $false
    inventory = $inventory
    devices = $deviceReports
    historicalDevices = $historicalReports
    driverStore = $driverStore
    allDeviceDependencies = $allDeviceDependencies
    services = $serviceReports
    hidClassFilters = $classFilters
    limitations = @(
        'Native output is localized and must be reviewed manually; nonzero exit codes are not proof that no dependencies exist.',
        'Historical identities and raw global PnP/driver-store output are included for review; neither absence of matches nor an exit code of zero proves exclusive ownership. C294 is shared by multiple wheel models.',
        'No services, devices, drivers, registry settings or security policies are changed.',
        'Global native output can include unrelated device IDs, driver names and paths. Keep the report local unless reviewed and redacted.'
    )
} | ConvertTo-Json -Depth 12
