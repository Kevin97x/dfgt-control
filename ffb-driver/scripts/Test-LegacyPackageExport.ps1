[CmdletBinding()]
param([Parameter(Mandatory)][string]$BackupDirectory)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'LegacyPackageExport.ps1')

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$build = [string](Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).BuildNumber
Test-LegacyPackageArchive -Directory $BackupDirectory -Computer $env:COMPUTERNAME -Account $identity.Name -WindowsBuild $build |
    ConvertTo-Json -Depth 5
