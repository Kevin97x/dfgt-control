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
    schemaVersion = 1
    readOnly = $true
    removalAuthorized = $false
    inventory = $inventory
    devices = $deviceReports
    services = $serviceReports
    hidClassFilters = $classFilters
    limitations = @(
        'Native output is localized and must be reviewed manually; nonzero exit codes are not proof that no dependencies exist.',
        'Only observed candidate nodes, direct service dependencies and HID class filters are inspected. Other dependencies and unbound packages may exist.',
        'No services, devices, drivers, registry settings or security policies are changed.',
        'Device instance IDs and service paths can contain identifying information. Do not publish the unredacted report.'
    )
} | ConvertTo-Json -Depth 12
