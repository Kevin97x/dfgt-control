# Synthetic device and process enumeration; no hardware or registry access.
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\scripts\MaintenanceSafety.ps1')

function Get-PnpDevice {
    [CmdletBinding()]
    param([switch]$PresentOnly)
    if ($deviceFailure) { throw 'Synthetic device enumeration failure' }
    $devices
}
function Get-CimInstance {
    [CmdletBinding()]
    param([string]$ClassName)
    if ($processFailure) { throw 'Synthetic process enumeration failure' }
    $processes
}
$cases = @(
    @{ Device = ''; Process = ''; Expected = '' }
    @{ Device = 'USB\VID_046D&PID_C29A\TEST'; Process = ''; Expected = 'Disconnect the DFGT' }
    @{ Device = 'USB\VID_046D&PID_C294\TEST'; Process = ''; Expected = 'Disconnect the DFGT' }
    @{ Device = 'HID\VID_046D&PID_C29A&REV_1322\TEST'; Process = ''; Expected = 'Disconnect the DFGT' }
    @{ Device = 'HID\VID_046D&PID_C294&MI_00\TEST'; Process = ''; Expected = 'Disconnect the DFGT' }
    @{ Device = 'USB\VID_046D&PID_C08B\TEST'; Process = ''; Expected = '' }
    @{ Device = ''; Process = 'DfgtAgent.exe'; Expected = 'Close all DFGT runtime processes' }
    @{ Device = ''; Process = 'DfgtFfbBroker.exe'; Expected = 'Close all DFGT runtime processes' }
    @{ Device = ''; Process = 'DfgtControl.exe'; Expected = 'Close all DFGT runtime processes' }
    @{ Device = ''; Process = 'notepad.exe'; Expected = '' }
    @{ Device = ''; Process = ''; Expected = 'Synthetic device enumeration failure' }
    @{ Device = ''; Process = ''; Expected = 'Synthetic process enumeration failure' }
)
foreach ($case in $cases) {
    $deviceFailure = $case.Expected -eq 'Synthetic device enumeration failure'
    $processFailure = $case.Expected -eq 'Synthetic process enumeration failure'
    $devices = @(if ($case.Device) { [pscustomobject]@{ InstanceId = $case.Device } })
    $processes = @(if ($case.Process) { [pscustomobject]@{ Name = $case.Process; ProcessId = 12345 } })
    $reason = ''
    try { Assert-DfgtMaintenanceSafe } catch { $reason = $_.Exception.Message }
    if (($case.Expected -eq '' -and $reason -ne '') -or
        ($case.Expected -ne '' -and -not $reason.StartsWith($case.Expected))) {
        throw "Maintenance safety test failed: $($case | ConvertTo-Json -Compress); actual: $reason"
    }
}
Write-Host "Maintenance safety: $($cases.Count) tests passed."
