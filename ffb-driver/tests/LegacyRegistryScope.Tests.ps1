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

$nl = [Environment]::NewLine
$chunk = (('ab,' * 24) + 'ab')
$long = '"Data"=hex:' + (($chunk + ',\' + $nl + '  ') * 300) + $chunk
Check 'Large wrapped binary value' $long
$result = Test-LegacyRegistryExportText -Text ($prefix + $long + $nl + '"Next"=dword:00000001') -ExpectedRoot $root
if ($result.sectionCount -ne 1 -or $result.valueCount -ne 2 -or $result.valueTypes.binary -ne 1 -or $result.valueTypes.dword -ne 1) {
    throw 'FAILED: Large wrapped value followed by another value'
}
$script:passed++
Check 'Malformed late continuation' ($long + ',\' + $nl + '[outside]') 'Invalid registry hex continuation'
Check 'Empty final continuation' ('"Data"=hex:01,\' + $nl) 'Invalid registry hex continuation'
Check 'Empty binary is valid' '"Data"=hex:'
Check 'Oversized line' ('"Data"="' + ('x' * 33000) + '"') 'Invalid registry line'

# Real registry API round-trip using only a unique disposable HKCU test key.
# No Logitech/OEM/COM keys are ever opened for writing by this test.
$fixture = $prefix + '@="Synthetic \"quoted\" \\ path"' + $nl +
    '"Bytes"=hex:00,01,ff' + $nl + "[$root\Empty]" + $nl +
    "[$root\Child]" + $nl + '"Name"="child"'
$model = ConvertTo-LegacyRegistryModel -Text $fixture -ExpectedRoot $root
if ($model.sections.Count -ne 3 -or $model.valueCount -ne 3 -or
    $model.sections[0].values[0].value -cne 'Synthetic "quoted" \ path') {
    throw 'FAILED: Typed model exact decoding'
}
$script:passed++
$hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
$path = 'Software\DfgtControlRegistryTest-' + [guid]::NewGuid().ToString('N')
$created = $false
try {
    $existing = $hive.OpenSubKey($path,$false)
    if ($null -ne $existing) { $existing.Dispose(); throw 'Unique test path already exists.' }
    $missing = Compare-LegacyRegistryModel -Model $model -Hive $hive -RootPath $path
    if ($missing.missingKeys -ne 3 -or $missing.missingValues -ne 3) { throw 'FAILED: Missing model comparison' }
    $script:passed++
    $testRoot = $hive.CreateSubKey($path)
    $created = $true
    $testRoot.Dispose()
    foreach ($entry in $model.sections) {
        $target = if ($entry.relativeKey -eq '') { $path } else { $path + '\' + $entry.relativeKey }
        $key = $hive.CreateSubKey($target)
        try {
            foreach ($item in $entry.values) { $key.SetValue($item.name,$item.value,$item.kind) }
        }
        finally { $key.Dispose() }
    }
    $same = Compare-LegacyRegistryModel -Model $model -Hive $hive -RootPath $path
    if ($same.matchingKeys -ne 3 -or $same.matchingValues -ne 3 -or
        $same.missingValues -ne 0 -or $same.differingValues -ne 0 -or
        $same.extraValues -ne 0 -or $same.extraChildKeys -ne 0) { throw 'FAILED: Typed registry round-trip' }
    $script:passed++
    $key = $hive.OpenSubKey($path,$true)
    try {
        $key.SetValue('Bytes','wrong kind',[Microsoft.Win32.RegistryValueKind]::String)
        $key.SetValue('Extra','extra',[Microsoft.Win32.RegistryValueKind]::String)
        $key.DeleteValue('')
        $extra = $key.CreateSubKey('ExtraChild')
        $extra.Dispose()
    }
    finally { $key.Dispose() }
    $changed = Compare-LegacyRegistryModel -Model $model -Hive $hive -RootPath $path
    if ($changed.matchingValues -ne 1 -or $changed.differingValues -ne 1 -or
        $changed.missingValues -ne 1 -or $changed.extraValues -ne 1 -or
        $changed.extraChildKeys -ne 1) { throw 'FAILED: Typed comparison detects differences' }
    $script:passed++
}
finally {
    if ($created) { $hive.DeleteSubKeyTree($path,$false) }
    $hive.Dispose()
}
$errorText = ''
try { $null = ConvertTo-LegacyRegistryModel -Text ($prefix + '"Unsupported"=dword:00000001') -ExpectedRoot $root }
catch { $errorText = $_.Exception.Message }
if ($errorText -notmatch 'supports only') { throw 'FAILED: Refuse unsupported typed value' }
$script:passed++
Write-Host "Legacy registry scope tests passed: $script:passed"
