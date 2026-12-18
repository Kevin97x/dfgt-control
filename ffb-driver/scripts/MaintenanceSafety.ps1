
# Shared safety checks for DFGT installation and maintenance.

function Assert-DfgtMaintenanceSafe {
    [CmdletBinding()]
    param()

    $connectedDevices = @(
        Get-PnpDevice -PresentOnly -ErrorAction Stop |
            Where-Object {
                $_.InstanceId -match '^(USB|HID)\\VID_046D&PID_C29[4A](?:&|\\|$)'
            }
    )

    if ($connectedDevices.Count -gt 0) {
        throw 'Disconnect the DFGT from USB and external power before maintenance.'
    }

    $processNames = @(
        'DfgtAgent.exe'
        'DfgtFfbBroker.exe'
        'DfgtControl.exe'
    )

    $activeProcesses = @(
        Get-CimInstance -ClassName Win32_Process -ErrorAction Stop |
            Where-Object {
                $_.Name -in $processNames
            }
    )

    if ($activeProcesses.Count -gt 0) {
        $details = ($activeProcesses | ForEach-Object {
            '{0} (PID {1})' -f $_.Name, $_.ProcessId
        }) -join ', '

        throw "Close all DFGT runtime processes before maintenance: $details"
    }
}
