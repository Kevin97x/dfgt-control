# Rehearsal only. All writes are confined to a unique, inert HKCU Software
# test branch. Never copy COM registrations or write to actual OEM roots.
function Assert-LegacyRehearsalPath {
    param([string]$Path)
    if ($Path -notmatch '^Software\\DfgtControlRecoveryTest-[a-f0-9]{32}\\(Machine|User)$') {
        throw 'Registry rehearsal path is outside the isolated test scope.'
    }
}

function Set-LegacyRehearsalSection {
    param([Microsoft.Win32.RegistryKey]$Hive,[string]$Path,$Entry)
    Assert-LegacyRehearsalPath $Path
    if ($Hive.Name -ne 'HKEY_CURRENT_USER') { throw 'Rehearsal requires HKCU.' }
    $relative = [string]$Entry.relativeKey
    if ($relative -ne '' -and
        ($relative.StartsWith('\') -or $relative.EndsWith('\') -or $relative.Contains('\\'))) {
        throw 'Invalid relative registry section.'
    }
    $target = if ($relative -eq '') { $Path } else { $Path + '\' + $relative }
    $key = $Hive.CreateSubKey($target)
    try {
        foreach ($item in $Entry.values) {
            if ($item.kind -notin @([Microsoft.Win32.RegistryValueKind]::String,[Microsoft.Win32.RegistryValueKind]::Binary)) {
                throw 'Unsupported rehearsal value kind.'
            }
            $key.SetValue($item.name,$item.value,$item.kind)
        }
    }
    finally { $key.Dispose() }
}

function Assert-LegacyRehearsalMatch {
    param($Model,[Microsoft.Win32.RegistryKey]$Hive,[string]$Path)
    $comparison = Compare-LegacyRegistryModel -Model $Model -Hive $Hive -RootPath $Path
    if ($comparison.matchingKeys -ne $Model.sections.Count -or
        $comparison.matchingValues -ne $Model.valueCount -or
        $comparison.missingKeys -ne 0 -or $comparison.missingValues -ne 0 -or
        $comparison.differingValues -ne 0 -or $comparison.extraValues -ne 0 -or
        $comparison.extraChildKeys -ne 0) {
        throw 'Rehearsal registry comparison mismatch.'
    }
    $comparison
}

function Invoke-LegacyRegistryRehearsal {
    [CmdletBinding()]
    param([Parameter(Mandatory)]$MachineModel,[Parameter(Mandatory)]$UserModel)
    if (-not [Environment]::Is64BitProcess) { throw 'Use 64-bit PowerShell.' }
    $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
    $scratch = 'Software\DfgtControlRecoveryTest-' + [guid]::NewGuid().ToString('N')
    $created = $false
    try {
        $existing = $hive.OpenSubKey($scratch,$false)
        if ($null -ne $existing) { $existing.Dispose(); throw 'Rehearsal root already exists.' }
        $root = $hive.CreateSubKey($scratch)
        $created = $true
        $root.Dispose()
        $results = @(foreach ($side in @('Machine','User')) {
            $model = if ($side -eq 'Machine') { $MachineModel } else { $UserModel }
            $path = $scratch + '\' + $side
            Assert-LegacyRehearsalPath $path
            $ff = @($model.sections | Where-Object { $_.relativeKey -eq 'OEMForceFeedback' -or $_.relativeKey.StartsWith('OEMForceFeedback\',[StringComparison]::OrdinalIgnoreCase) })
            if (@($ff | Where-Object relativeKey -eq 'OEMForceFeedback').Count -ne 1) {
                throw 'Expected original force-feedback branch missing.'
            }
            $axes = @($model.sections | Where-Object relativeKey -in @('Axes\1','Axes\2'))
            if ($axes.Count -ne 2) { throw 'Expected pedal metadata missing.' }
            foreach ($axis in $axes) {
                $default = @($axis.values | Where-Object name -eq '')
                if ($default.Count -ne 1 -or $default[0].kind -ne [Microsoft.Win32.RegistryValueKind]::String) {
                    throw 'Expected original pedal label missing.'
                }
            }
            # 1. Reconstruct the verified backup in an inert branch.
            foreach ($entry in $model.sections) { Set-LegacyRehearsalSection -Hive $hive -Path $path -Entry $entry }
            $before = Assert-LegacyRehearsalMatch -Model $model -Hive $hive -Path $path
            # 2. Simulate only the known metadata changes left by our current
            # installer/uninstaller: removed OEMForceFeedback, changed labels.
            $hive.DeleteSubKeyTree(($path + '\OEMForceFeedback'),$true)
            foreach ($axis in $axes) {
                $key = $hive.OpenSubKey(($path + '\' + $axis.relativeKey),$true)
                try {
                    $label = if ($axis.relativeKey -eq 'Axes\1') { 'Brake' } else { 'Accelerator' }
                    $key.SetValue('',$label,[Microsoft.Win32.RegistryValueKind]::String)
                }
                finally { $key.Dispose() }
            }
            $simulated = Compare-LegacyRegistryModel -Model $model -Hive $hive -RootPath $path
            $ffValueCount = 0
            foreach ($entry in $ff) { $ffValueCount += $entry.values.Count }
            $changedLabels = @($axes | Where-Object {
                $default = @($_.values | Where-Object name -eq '')[0]
                $label = if ($_.relativeKey -eq 'Axes\1') { 'Brake' } else { 'Accelerator' }
                -not [string]::Equals($default.value,$label,[StringComparison]::Ordinal)
            }).Count
            if ($simulated.missingKeys -ne $ff.Count -or $simulated.missingValues -ne $ffValueCount -or
                $simulated.differingValues -ne $changedLabels -or $simulated.extraValues -ne 0 -or
                $simulated.extraChildKeys -ne 0) {
                throw 'Unexpected simulated uninstall state.'
            }
            # 3. Restore only that subtree and the two default labels.
            foreach ($entry in $ff) { Set-LegacyRehearsalSection -Hive $hive -Path $path -Entry $entry }
            foreach ($axis in $axes) {
                $default = @($axis.values | Where-Object name -eq '')[0]
                $key = $hive.OpenSubKey(($path + '\' + $axis.relativeKey),$true)
                try { $key.SetValue('',$default.value,$default.kind) }
                finally { $key.Dispose() }
            }
            $after = Assert-LegacyRehearsalMatch -Model $model -Hive $hive -Path $path
            [ordered]@{
                scope = $side
                baselineKeys = $before.matchingKeys
                baselineValues = $before.matchingValues
                simulatedMissingKeys = $simulated.missingKeys
                simulatedMissingValues = $simulated.missingValues
                simulatedChangedLabels = $changedLabels
                restoredKeys = $after.matchingKeys
                restoredValues = $after.matchingValues
                exactMatchAfterRestore = $true
            }
        })
    }
    finally {
        try {
            if ($created) { $hive.DeleteSubKeyTree($scratch,$false) }
        }
        finally { $hive.Dispose() }
    }
    [ordered]@{
        schemaVersion = 1
        rehearsalPassed = $true
        scratchRegistryWritten = $true
        scratchRegistryRemoved = $true
        productionRegistryChanged = $false
        restoreAuthorized = $false
        results = $results
        limitations = @(
            'Only inert HKCU test metadata was written. Actual OEM keys and COM registrations were not changed.',
            'Simulation covers known OEMForceFeedback deletion and pedal label changes, not actual driver installation or PnP recovery.',
            'This is not a production rollback or a device safety test.'
        )
    }
}
