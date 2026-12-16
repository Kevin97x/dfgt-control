[CmdletBinding(SupportsShouldProcess, ConfirmImpact = 'High')]
param(
    [string]$InstallRoot = (Join-Path $env:ProgramFiles 'DfgtControl'),
    [string[]]$RestoreRegistryBackup
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run the uninstaller from an elevated PowerShell process.'
}

$clsid = '{806A045D-E7E8-491E-A607-31495A7BF4A3}'
$ffRoot = 'HKLM:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A\OEMForceFeedback'
$userFfRoot = 'HKCU:\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A\OEMForceFeedback'
$class64 = "HKLM:\SOFTWARE\Classes\CLSID\$clsid"
$class32 = "HKLM:\SOFTWARE\Classes\WOW6432Node\CLSID\$clsid"
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$runNames = @('DfgtFfbBroker', 'DfgtControlAgent')
$manifestPath = Join-Path $InstallRoot 'install-manifest.json'

if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
    throw "Refusing recursive cleanup because the install manifest is missing: $manifestPath"
}
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
$resolvedInstallRoot = [IO.Path]::GetFullPath($InstallRoot).TrimEnd('\')
# Legacy arbitrary registry imports are disabled until scoped recovery is validated.
if ($RestoreRegistryBackup) {
    throw 'Automatic registry import is not supported. Use an independently verified recovery procedure.'
}
if (@(Get-PnpDevice -PresentOnly -ErrorAction Stop |
        Where-Object InstanceId -match '^(USB|HID)\\VID_046D&PID_C29A\\').Count -gt 0) {
    throw 'Disconnect the DFGT USB and power before uninstalling.'
}
. (Join-Path $PSScriptRoot 'UninstallOwnership.ps1')
$ownedFiles = @(Get-VerifiedDfgtOwnedFiles -InstallRoot $resolvedInstallRoot -Manifest $manifest -Account $identity.Name)

# Refuse to delete a COM registration whose server is no longer ours.
$classes = @(
    @{ Path = $class64; Dll = (Join-Path $resolvedInstallRoot 'bin\x64\DfgtDirectInputFfb.dll') }
    @{ Path = $class32; Dll = (Join-Path $resolvedInstallRoot 'bin\x86\DfgtDirectInputFfb.dll') }
)
foreach ($class in $classes) {
    if (Test-Path -LiteralPath $class.Path) {
        $inProc = Join-Path $class.Path 'InProcServer32'
        if (-not (Test-Path -LiteralPath $inProc) -or
            (Get-Item -LiteralPath $inProc).GetValue('') -ne $class.Dll) {
            throw "COM registration ownership mismatch: $($class.Path)"
        }
    }
}

# Check the actual command, not only the registry value name.
$runTargets = @{
    DfgtFfbBroker = (Join-Path $resolvedInstallRoot 'bin\x64\DfgtFfbBroker.exe')
    DfgtControlAgent = (Join-Path $resolvedInstallRoot 'bin\x64\DfgtAgent.exe')
}
$ownedRunNames = @(
    if (Test-Path -LiteralPath $runKey) {
        $key = Get-Item -LiteralPath $runKey
        foreach ($name in $runNames) {
            if ($name -in $key.GetValueNames()) {
                $actual = [string]$key.GetValue($name)
                $quoted = '"' + $runTargets[$name] + '"'
                if ($actual -ne $quoted -and $actual -ne $runTargets[$name]) {
                    throw "Autostart ownership mismatch: $name"
                }
                $name
            }
        }
    }
)
$shortcutPath = Join-Path ([Environment]::GetFolderPath('Programs')) 'DFGT Control.lnk'
$ownedShortcut = $false
if (Test-Path -LiteralPath $shortcutPath -PathType Leaf) {
    $shell = New-Object -ComObject WScript.Shell
    $shortcut = $shell.CreateShortcut($shortcutPath)
    if ($shortcut.TargetPath -ne (Join-Path $resolvedInstallRoot 'bin\x64\DfgtControl.exe')) {
        throw 'Start menu shortcut ownership mismatch.'
    }
    $ownedShortcut = $true
}

function Remove-OwnedForceFeedbackRoot {
    param([Parameter(Mandatory)][string]$Path)

    if (-not (Test-Path -LiteralPath $Path)) {
        return
    }
    $currentClsid = Get-ItemPropertyValue -LiteralPath $Path -Name CLSID `
        -ErrorAction SilentlyContinue
    if ($currentClsid -eq $clsid) {
        Remove-Item -LiteralPath $Path -Recurse -Force
    }
    else {
        Write-Warning "OEMForceFeedback at $Path is owned by $currentClsid; it was not removed."
    }
}

$removed = $false
if ($PSCmdlet.ShouldProcess($resolvedInstallRoot, 'Remove DFGT user-mode FFB stack')) {
    if (@(Get-PnpDevice -PresentOnly -ErrorAction Stop |
            Where-Object InstanceId -match '^(USB|HID)\\VID_046D&PID_C29A\\').Count -gt 0) {
        throw 'The DFGT was reconnected; stopping uninstall.'
    }
    Get-CimInstance Win32_Process |
        Where-Object {
            $_.Name -in @('DfgtFfbBroker.exe', 'DfgtAgent.exe', 'DfgtControl.exe') -and
            $_.ExecutablePath -and
            [IO.Path]::GetFullPath($_.ExecutablePath).StartsWith(
                $resolvedInstallRoot + '\',
                [StringComparison]::OrdinalIgnoreCase)
        } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force }

    if (Test-Path -LiteralPath $runKey) {
        foreach ($runName in $ownedRunNames) {
            Remove-ItemProperty -LiteralPath $runKey -Name $runName `
                -ErrorAction SilentlyContinue
        }
    }
    if ($ownedShortcut) {
        Remove-Item -LiteralPath $shortcutPath -Force
    }

    Remove-OwnedForceFeedbackRoot -Path $ffRoot
    Remove-OwnedForceFeedbackRoot -Path $userFfRoot
    foreach ($class in @($class64, $class32)) {
        if (Test-Path -LiteralPath $class) {
            Remove-Item -LiteralPath $class -Recurse -Force
        }
    }

    foreach ($ownedFile in $ownedFiles) {
        Remove-Item -LiteralPath $ownedFile -Force
    }
    Remove-Item -LiteralPath $manifestPath -Force
    Get-ChildItem -LiteralPath $resolvedInstallRoot -Directory -Recurse |
        Sort-Object { $_.FullName.Length } -Descending |
        ForEach-Object {
            if (-not (Get-ChildItem -LiteralPath $_.FullName -Force)) {
                Remove-Item -LiteralPath $_.FullName -Force
            }
        }
    if (-not (Get-ChildItem -LiteralPath $resolvedInstallRoot -Force)) {
        Remove-Item -LiteralPath $resolvedInstallRoot -Force
    }
    $removed = $true
}

[pscustomobject]@{
    removed = $removed
    installRoot = $resolvedInstallRoot
    restoredRegistryBackups = 0
} | ConvertTo-Json
