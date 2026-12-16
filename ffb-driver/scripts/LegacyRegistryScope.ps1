# Read-only structural validation of reg.exe exports. This is intentionally
# not a general REG importer and never writes to the registry.
function Get-LegacyRegistryRoots {
    [ordered]@{
        'dfgt-oem.reg' = 'HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
        'dfgt-oem-user.reg' = 'HKEY_CURRENT_USER\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
        'logitech-ffb-com-x64.reg' = 'HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
        'logitech-ffb-com-x86.reg' = 'HKEY_LOCAL_MACHINE\SOFTWARE\Classes\WOW6432Node\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
    }
}

function Test-LegacyRegistryExportText {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$Text,
          [Parameter(Mandatory)][string]$ExpectedRoot)
    if ($ExpectedRoot -notin @((Get-LegacyRegistryRoots).Values)) {
        throw 'Registry root not allowlisted.'
    }
    if ($Text.Length -gt 1048576 -or $Text -match '[\x00-\x08\x0B\x0C\x0E-\x1F]') {
        throw 'Oversized or invalid registry text.'
    }
    $lines = @($Text -split '\r?\n')
    if ($lines.Count -lt 2 -or $lines[0] -cne 'Windows Registry Editor Version 5.00') {
        throw 'Unexpected registry export header.'
    }
    $keys = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $names = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $current = $null
    $valueCount = 0
    $types = [ordered]@{ string = 0; dword = 0; binary = 0; typedHex = 0 }
    for ($i = 1; $i -lt $lines.Count; $i++) {
        $line = $lines[$i].Trim()
        if ($line.Length -eq 0) { continue }
        if ($line -match '^\[([^\[\]]+)\]$') {
            $key = $Matches[1]
            if ($key -ne $ExpectedRoot -and
                -not $key.StartsWith($ExpectedRoot + '\', [StringComparison]::OrdinalIgnoreCase)) {
                throw 'Registry section outside allowed root or deletion directive.'
            }
            if ($key.EndsWith('\') -or $key.Contains('\\') -or -not $keys.Add($key)) {
                throw 'Invalid or duplicate registry section.'
            }
            if ($null -eq $current -and $key -ne $ExpectedRoot) {
                throw 'Registry export must begin with its exact root.'
            }
            $current = $key
            $names.Clear()
            continue
        }
        if ($null -eq $current -or $line -notmatch '^(@|"(?:[^"\\]|\\["\\])*")=(.*)$') {
            throw 'Unexpected registry statement.'
        }
        $name = $Matches[1]
        $value = $Matches[2]
        if ($name -eq '@' -or $name -eq '""') { $name = '' }
        else { $name = [regex]::Replace($name.Substring(1,$name.Length-2), '\\(["\\])', '$1') }
        if (-not $names.Add($name)) { throw 'Duplicate registry value.' }
        if ($value -match '^"(?:[^"\\]|\\["\\])*"$') {
            $types.string++
        }
        elseif ($value -match '^dword:[0-9a-fA-F]{8}$') {
            $types.dword++
        }
        elseif ($value -match '^(hex(?:\((?:0|1|2|3|4|7|b)\))?):(.*)$') {
            $kind = $Matches[1]
            $data = $Matches[2]
            while ($data.EndsWith('\')) {
                if (-not $data.EndsWith(',\') -or ++$i -ge $lines.Count) {
                    throw 'Invalid registry hex continuation.'
                }
                $next = $lines[$i].Trim()
                if ($next -notmatch '^[0-9a-fA-F]{2}(?:,[0-9a-fA-F]{2})*(?:,\\)?$') {
                    throw 'Invalid registry hex continuation.'
                }
                $data = $data.Substring(0,$data.Length-1) + $next
            }
            if ($data -notmatch '^(?:[0-9a-fA-F]{2}(?:,[0-9a-fA-F]{2})*)?$') {
                throw 'Invalid registry hex data.'
            }
            if ($kind -eq 'hex') { $types.binary++ } else { $types.typedHex++ }
        }
        else { throw 'Unsupported registry value or deletion directive.' }
        $valueCount++
        if ($valueCount -gt 16384 -or $keys.Count -gt 4096) { throw 'Registry export exceeds scope limits.' }
    }
    if ($keys.Count -eq 0 -or -not $keys.Contains($ExpectedRoot)) {
        throw 'Expected registry root missing.'
    }
    [ordered]@{ sectionCount = $keys.Count; valueCount = $valueCount; valueTypes = $types }
}
