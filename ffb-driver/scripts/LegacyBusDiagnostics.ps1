# Select only observed wheel and legacy root-bus candidates for read-only inspection.
function Get-LegacyDiagnosticTargets {
    [CmdletBinding()]
    param([Parameter(Mandatory)]$Inventory)

    if ($Inventory.schemaVersion -ne 1 -or $Inventory.readOnly -ne $true -or
        $Inventory.removalAuthorized -ne $false) {
        throw 'Unexpected inventory schema or authorization state.'
    }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($package in @($Inventory.packages)) {
        if ($null -eq $package -or $package.role -notin @('legacy-bus-candidate', 'wheel-candidate')) { continue }
        if ($package.publishedName -notmatch '^oem[0-9]+\.inf$' -or
            $package.removalAuthorized -ne $false) { throw 'Unexpected candidate package.' }
        $pattern = if ($package.role -eq 'legacy-bus-candidate') {
            '^ROOT\\SYSTEM\\[^\\]+$'
        } else {
            '^(USB|HID)\\VID_046D&PID_C29A\\[^\\]+$'
        }
        foreach ($binding in @($package.bindings)) {
            if ($null -eq $binding -or $binding.id -notmatch $pattern -or
                $binding.provider -ne 'Logitech') { continue }
            if ($seen.Add([string]$binding.id)) {
                [ordered]@{
                    id = [string]$binding.id
                    package = $package.publishedName
                    role = $package.role
                    present = $binding.present
                }
            }
        }
    }
}

# Keep command output and exit status; localized text is for review, not an
# automated determination that a package is safe to remove.
function Invoke-LegacyDiagnosticCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$File,
        [Parameter(Mandatory)][string[]]$Arguments
    )
    $PSNativeCommandUseErrorActionPreference = $false
    $lines = @(& $File @Arguments 2>&1 | ForEach-Object { [string]$_ })
    [ordered]@{
        exitCode = $LASTEXITCODE
        output = $lines
    }
}


# Query historical identities independently of Win32_PnPSignedDriver. C294 is
# a shared compatibility PID, not proof of a physical DFGT. Never authorize
# deletion based on this classification.
function Get-LegacyHistoricalTargets {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]]$Devices,
        [Parameter(Mandatory)][AllowEmptyCollection()][string[]]$PresentIds
    )
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($device in $Devices) {
        $id = [string]$device.InstanceId
        $role = if ($id -match '^(USB|HID)\\VID_046D&PID_C29A\\[^\\]+$') {
            'native-wheel-identity'
        } elseif ($id -match '^(USB|HID)\\VID_046D&PID_C294\\[^\\]+$') {
            'shared-compatibility-identity'
        } elseif ($id -match '^LogiDevice\\WmVirtualDevice\\[^\\]+$') {
            'legacy-virtual-hid-identity'
        } else { continue }
        if ($seen.Add($id)) {
            [ordered]@{
                id = $id
                role = $role
                present = $id -in $PresentIds
                removalAuthorized = $false
            }
        }
    }
}
