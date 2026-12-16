[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\LegacyRegistryScope.ps1')
$root = (Get-LegacyRegistryRoots)['dfgt-oem.reg']
$prefix = "Windows Registry Editor Version 5.00" + [Environment]::NewLine + "[$root]" + [Environment]::NewLine
$script:passed = 0
function Check {
    param([string]$Name,[string]$Body,[string]$ExpectedError = '')
    $errorText = ''
    try { $null = Test-LegacyRegistryExportText -Text ($prefix + $Body) -ExpectedRoot $root }
    catch { $errorText = $_.Exception.Message }
    if (($ExpectedError -eq '' -and $errorText -ne '') -or
        ($ExpectedError -ne '' -and $errorText -notmatch $ExpectedError)) {
        throw "FAILED: $Name; expected '$ExpectedError', got '$errorText'"
    }
    $script:passed++
    Write-Host "PASS: $Name"
}
Check 'Ordinary strings and dword' ('@="Name"' + [Environment]::NewLine + '"Flags"=dword:00000001')
Check 'Nested key' ("[$root\Effects]" + [Environment]::NewLine + '"Data"=hex:01,02')
Check 'Continued typed hex' ('"Data"=hex(7):01,02,\' + [Environment]::NewLine + '  03,04')
Check 'Outside root' '[HKEY_LOCAL_MACHINE\SOFTWARE\Unrelated]' 'outside allowed'
Check 'Prefix collision' "[$($root)0]" 'outside allowed'
Check 'Delete key' "[-$root]" 'deletion directive'
Check 'Delete value' '"Name"=-' 'deletion directive'
Check 'Duplicate key' "[$root]" 'duplicate registry section'
Check 'Duplicate value' ('"Name"="x"' + [Environment]::NewLine + '"name"="y"') 'Duplicate registry value'
Check 'Invalid hex' '"Data"=hex:01,zz' 'Invalid registry hex data'
Check 'Continuation injection' ('"Data"=hex:01,\' + [Environment]::NewLine + '[HKEY_LOCAL_MACHINE\SOFTWARE\Unrelated]') 'Invalid registry hex continuation'
Check 'Unknown value type' '"Data"=hex(99):01' 'Unsupported registry value'
Write-Host "Legacy registry scope tests passed: $script:passed"
