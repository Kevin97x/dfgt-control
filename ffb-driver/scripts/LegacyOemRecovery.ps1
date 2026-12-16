# Fixed DFGT OEM scopes only. Read-only planning on the reference PC;
# write implementation is restricted to the disposable hosted test.
function Get-LegacyOemRootPath {
    'SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
}

function Test-LegacyOemExactMatch {
    param($Model,[Microsoft.Win32.RegistryKey]$Hive)
    $comparison = Compare-LegacyRegistryModel -Model $Model -Hive $Hive -RootPath (Get-LegacyOemRootPath)
    return ($comparison.matchingKeys -eq $Model.sections.Count -and
        $comparison.matchingValues -eq $Model.valueCount -and
        $comparison.missingKeys -eq 0 -and $comparison.missingValues -eq 0 -and
        $comparison.differingValues -eq 0 -and $comparison.extraValues -eq 0 -and
        $comparison.extraChildKeys -eq 0)
}

function New-LegacyOemRecoveryModel {
    param([Parameter(Mandatory)]$Model)
    $ff = @($Model.sections | Where-Object {
        $_.relativeKey -eq 'OEMForceFeedback' -or
        $_.relativeKey.StartsWith('OEMForceFeedback\',[StringComparison]::OrdinalIgnoreCase)
    })
    $ffRoot = @($ff | Where-Object relativeKey -eq 'OEMForceFeedback')
    if ($ffRoot.Count -ne 1) { throw 'Original force feedback root is required.' }
    $provider = @($ffRoot[0].values | Where-Object name -eq 'CLSID')
    if ($provider.Count -ne 1 -or $provider[0].kind -ne [Microsoft.Win32.RegistryValueKind]::String -or
        $provider[0].value -ne '{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}') {
        throw 'Original Logitech force feedback provider is required.'
    }
    $axes = @($Model.sections | Where-Object relativeKey -in @('Axes\1','Axes\2'))
    if ($axes.Count -ne 2) { throw 'Both original pedal sections required.' }
    foreach ($axis in $axes) {
        $default = @($axis.values | Where-Object name -eq '')
        if ($default.Count -ne 1 -or $default[0].kind -ne [Microsoft.Win32.RegistryValueKind]::String) {
            throw 'Original pedal label required.'
        }
    }
    # Deep-copy the changed value records. Do not mutate the source model.
    $sections = @(foreach ($entry in $Model.sections) {
        if ($entry.relativeKey -eq 'OEMForceFeedback' -or
            $entry.relativeKey.StartsWith('OEMForceFeedback\',[StringComparison]::OrdinalIgnoreCase)) { continue }
        $values = @(foreach ($item in $entry.values) {
            $value = $item.value
            if ($item.name -eq '' -and $entry.relativeKey -in @('Axes\1','Axes\2')) {
                $value = if ($entry.relativeKey -eq 'Axes\1') { 'Brake' } else { 'Accelerator' }
            }
            # Assignment retains byte[]; avoid pipeline enumeration of binary data.
            [pscustomobject]@{ name = $item.name; kind = $item.kind; value = $value }
        })
        [pscustomobject]@{ relativeKey = $entry.relativeKey; values = $values }
    })
    $count = 0
    foreach ($entry in $sections) { $count += $entry.values.Count }
    [pscustomobject]@{
        original = $Model
        afterUninstall = [pscustomobject]@{ sections = $sections; valueCount = $count }
        forceSections = $ff
        pedalSections = $axes
    }
}

function Get-LegacyOemRecoveryState {
    param($Recovery,[Microsoft.Win32.RegistryKey]$Hive)
    if ($Hive.Name -notin @('HKEY_LOCAL_MACHINE','HKEY_CURRENT_USER')) { throw 'Unexpected registry hive.' }
    if (Test-LegacyOemExactMatch -Model $Recovery.original -Hive $Hive) { return 'already-original' }
    if (Test-LegacyOemExactMatch -Model $Recovery.afterUninstall -Hive $Hive) { return 'expected-after-uninstall' }
    'conflict'
}

function Get-LegacyOemRecoveryPlan {
    param([Parameter(Mandatory)]$MachineModel,[Parameter(Mandatory)]$UserModel)
    if (-not [Environment]::Is64BitProcess) { throw 'Use 64-bit PowerShell.' }
    $models = @($MachineModel,$UserModel)
    $kinds = @([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryHive]::CurrentUser)
    $rows = @(for ($i=0; $i -lt 2; $i++) {
        $recovery = New-LegacyOemRecoveryModel -Model $models[$i]
        $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey($kinds[$i],[Microsoft.Win32.RegistryView]::Registry64)
        try {
            $state = Get-LegacyOemRecoveryState -Recovery $recovery -Hive $hive
            [pscustomobject]@{
                scope = if ($i -eq 0) { 'Machine' } else { 'User' }
                state = $state
                originalKeys = $models[$i].sections.Count
                originalValues = $models[$i].valueCount
                forceKeys = $recovery.forceSections.Count
                forceValues = $models[$i].valueCount - $recovery.afterUninstall.valueCount
            }
        }
        finally { $hive.Dispose() }
    })
    [ordered]@{
        schemaVersion = 1; readOnly = $true; restoreAuthorized = $false
        hasConflicts = @($rows | Where-Object state -eq 'conflict').Count -gt 0
        scopes = $rows
        limitations = @(
            'Exact typed comparison against original or expected uninstall state only.',
            'No COM, driver, device binding or registry security descriptor recovery.',
            'Not atomic; no production writes are supported.'
        )
    }
}

function Invoke-HostedLegacyOemRecovery {
    param([Parameter(Mandatory)]$MachineModel,[Parameter(Mandatory)]$UserModel,
          [switch]$DisposableHostedRunner)
    if (-not $DisposableHostedRunner -or $env:GITHUB_ACTIONS -ne 'true' -or
        $env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or $env:RUNNER_OS -ne 'Windows' -or
        -not [Environment]::Is64BitProcess) { throw 'OEM recovery writes restricted to disposable hosted tests.' }
    # Defense in depth: no active or historical wheel, legacy virtual child,
    # installed replacement or replacement COM registration.
    $devices = @(Get-PnpDevice -ErrorAction Stop)
    if ($devices.Count -eq 0 -or @($devices | Where-Object InstanceId -match '(?i)VID_046D&PID_(C29A|C294|C298)(?:&|\\|$)|^LogiDevice\\WmVirtualDevice|^ROOT\\LogiVirtualBus').Count -gt 0) {
        throw 'OEM recovery test requires an empty wheel inventory.'
    }
    if (Test-Path -LiteralPath (Join-Path $env:ProgramFiles 'DfgtControl')) { throw 'Replacement still installed.' }
    foreach ($clsid in @('{806A045D-E7E8-491E-A607-31495A7BF4A3}','{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}')) {
        foreach ($prefix in @('HKLM:\SOFTWARE\Classes\CLSID','HKLM:\SOFTWARE\Classes\WOW6432Node\CLSID')) {
            if (Test-Path -LiteralPath (Join-Path $prefix $clsid)) { throw 'Unexpected COM registration in hosted recovery test.' }
        }
    }
    $plan = Get-LegacyOemRecoveryPlan -MachineModel $MachineModel -UserModel $UserModel
    if ($plan.hasConflicts) { throw 'Unexpected OEM registry state; no recovery writes performed.' }
    $models = @($MachineModel,$UserModel)
    $kinds = @([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryHive]::CurrentUser)
    $path = Get-LegacyOemRootPath
    $changed = 0
    for ($i=0; $i -lt 2; $i++) {
        $recovery = New-LegacyOemRecoveryModel -Model $models[$i]
        $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey($kinds[$i],[Microsoft.Win32.RegistryView]::Registry64)
        try {
            $state = Get-LegacyOemRecoveryState -Recovery $recovery -Hive $hive
            if ($state -ne $plan.scopes[$i].state) { throw 'OEM registry changed after planning; stop.' }
            if ($state -eq 'already-original') { continue }
            if ($state -ne 'expected-after-uninstall') { throw 'Unexpected OEM registry state; stop.' }
            # No deletion. Restore only missing force tree and original labels.
            # Not a transaction: a failure can leave partial changes in CI.
            foreach ($entry in $recovery.forceSections) {
                $key = $hive.CreateSubKey($path + '\' + $entry.relativeKey)
                try {
                    foreach ($item in $entry.values) { $key.SetValue($item.name,$item.value,$item.kind) }
                }
                finally { $key.Dispose() }
            }
            foreach ($entry in $recovery.pedalSections) {
                $default = @($entry.values | Where-Object name -eq '')[0]
                $key = $hive.OpenSubKey(($path + '\' + $entry.relativeKey),$true)
                if ($null -eq $key) { throw 'Pedal section disappeared.' }
                try { $key.SetValue('',$default.value,$default.kind) }
                finally { $key.Dispose() }
            }
            if (-not (Test-LegacyOemExactMatch -Model $recovery.original -Hive $hive)) { throw 'OEM recovery verification failed.' }
            $changed++
        }
        finally { $hive.Dispose() }
    }
    $after = Get-LegacyOemRecoveryPlan -MachineModel $MachineModel -UserModel $UserModel
    if ($after.hasConflicts -or @($after.scopes | Where-Object state -ne 'already-original').Count -ne 0) {
        throw 'Final OEM recovery comparison failed.'
    }
    [ordered]@{ recoveredScopes = $changed; verified = $true; restoreAuthorized = $false }
}
