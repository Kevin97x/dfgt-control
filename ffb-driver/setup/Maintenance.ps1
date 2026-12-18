# Run only from the protected staging directory of the verified setup bundle.
[CmdletBinding()]
param([Parameter(Mandatory)][ValidateSet('Install','Repair','Upgrade','Rollback','Remove')][string]$Action)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = Join-Path $env:ProgramFiles 'DfgtControl'
$history = Join-Path $env:ProgramFiles 'DfgtControl.Recovery'
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not ([Security.Principal.WindowsPrincipal]::new($identity)).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Administrator rights required.' }
. (Join-Path $PSScriptRoot 'scripts\MaintenanceSafety.ps1')
Assert-DfgtMaintenanceSafe
. (Join-Path $PSScriptRoot 'scripts\InstallPreflight.ps1')
. (Join-Path $PSScriptRoot 'scripts\UninstallOwnership.ps1')
$package = @(Get-VerifiedReleaseRuntime -PackageRoot $PSScriptRoot)
$installed = $Action -ne 'Install'
Assert-DfgtInstallTarget -InstallRoot $root -ExpectedRoot $root -Repair:$installed

if ($installed) {
    . (Join-Path $PSScriptRoot 'Recovery.ps1')
    Save-DfgtRuntime -Root $root -History $history -Action $Action -Account $identity.Name -Sid $identity.User.Value -PackageRoot $PSScriptRoot
}
if ($Action -eq 'Remove') {
    & (Join-Path $PSScriptRoot 'scripts\Uninstall-DfgtFfb.ps1') -Confirm:$false
} else {
    & (Join-Path $PSScriptRoot 'scripts\Install-DfgtFfb.ps1') -Repair:$installed -Confirm:$false
}
