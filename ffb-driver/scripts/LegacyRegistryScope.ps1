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
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $timeout = [TimeSpan]::FromMilliseconds(100)
    $options = [Text.RegularExpressions.RegexOptions]::CultureInvariant -bor [Text.RegularExpressions.RegexOptions]::IgnoreCase
    $control = [regex]::new('[\x00-\x08\x0B\x0C\x0E-\x1F]', $options, $timeout)
    $section = [regex]::new('^\[([^\[\]]+)\]$', $options, $timeout)
    $statement = [regex]::new('^(@|"(?:[^"\\]|\\["\\])*")=(.*)$', $options, $timeout)
    $quoted = [regex]::new('^"(?:[^"\\]|\\["\\])*"$', $options, $timeout)
    $dword = [regex]::new('^dword:[0-9a-f]{8}$', $options, $timeout)
    $hex = [regex]::new('^(hex(?:\((?:0|1|2|3|4|7|b)\))?):(.*)$', $options, $timeout)
    $hexChunk = [regex]::new('^[0-9a-f]{2}(?:,[0-9a-f]{2})*$', $options, $timeout)
    $unescape = [regex]::new('\\(["\\])', $options, $timeout)
    if ($Text.Length -gt 1048576 -or $control.IsMatch($Text)) {
        throw 'Oversized or invalid registry text.'
    }
    # The only accepted line separator is LF or CRLF.
    $lines = $Text.Split([char]10)
    if ($lines.Count -lt 2 -or $lines.Count -gt 65536 -or
        $lines[0].TrimEnd([char]13) -cne 'Windows Registry Editor Version 5.00') {
        throw 'Unexpected registry export header or line count.'
    }
    $keys = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $names = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $current = $null
    $valueCount = 0
    $types = [ordered]@{ string = 0; dword = 0; binary = 0; typedHex = 0 }
    for ($i = 1; $i -lt $lines.Count; $i++) {
        if ($clock.ElapsedMilliseconds -gt 10000) { throw 'Registry parser time budget exceeded.' }
        $line = $lines[$i].Trim()
        if ($line.Length -gt 32768 -or $line.Contains([char]13)) { throw 'Invalid registry line length or separator.' }
        if ($line.Length -eq 0) { continue }
        $match = $section.Match($line)
        if ($match.Success) {
            $key = $match.Groups[1].Value
            if ($key -ne $ExpectedRoot -and
                -not $key.StartsWith($ExpectedRoot + '\', [StringComparison]::OrdinalIgnoreCase)) {
                throw 'Registry section outside allowed root or deletion directive.'
            }
            if ($key.EndsWith('\') -or $key.Contains('\\') -or -not $keys.Add($key)) {
                throw 'Invalid or duplicate registry section.'
            }
            if ($keys.Count -gt 4096) { throw 'Registry export exceeds scope limits.' }
            if ($null -eq $current -and $key -ne $ExpectedRoot) {
                throw 'Registry export must begin with its exact root.'
            }
            $current = $key
            $names.Clear()
            continue
        }
        $match = $statement.Match($line)
        if ($null -eq $current -or -not $match.Success) {
            throw 'Unexpected registry statement.'
        }
        $name = $match.Groups[1].Value
        $value = $match.Groups[2].Value
        if ($name -eq '@' -or $name -eq '""') { $name = '' }
        else { $name = $unescape.Replace($name.Substring(1,$name.Length-2), '$1') }
        if (-not $names.Add($name)) { throw 'Duplicate registry value.' }
        if ($quoted.IsMatch($value)) {
            $types.string++
        }
        elseif ($dword.IsMatch($value)) {
            $types.dword++
        }
        else {
            $match = $hex.Match($value)
            if (-not $match.Success) { throw 'Unsupported registry value or deletion directive.' }
            $kind = $match.Groups[1].Value
            $data = $match.Groups[2].Value
            $continued = $false
            # Validate each physical chunk once; never concatenate the value.
            # Explicit index advancement avoids expression-side effects.
            while ($true) {
                if ($clock.ElapsedMilliseconds -gt 10000) { throw 'Registry parser time budget exceeded.' }
                $more = $data.EndsWith('\')
                if ($more) {
                    if (-not $data.EndsWith(',\')) { throw 'Invalid registry hex continuation.' }
                    $chunk = $data.Substring(0,$data.Length-2)
                }
                else { $chunk = $data }
                if ($chunk.Length -gt 32768 -or
                    ($chunk.Length -eq 0 -and ($more -or $continued)) -or
                    ($chunk.Length -gt 0 -and -not $hexChunk.IsMatch($chunk))) {
                    if ($continued -or $more) { throw 'Invalid registry hex continuation.' }
                    throw 'Invalid registry hex data.'
                }
                if (-not $more) { break }
                $i = $i + 1
                if ($i -ge $lines.Count) { throw 'Invalid registry hex continuation.' }
                $data = $lines[$i].Trim()
                $continued = $true
            }
            if ($kind -eq 'hex') { $types.binary++ } else { $types.typedHex++ }
        }
        $valueCount++
        if ($valueCount -gt 16384) { throw 'Registry export exceeds scope limits.' }
    }
    if ($keys.Count -eq 0 -or -not $keys.Contains($ExpectedRoot)) {
        throw 'Expected registry root missing.'
    }
    [ordered]@{ sectionCount = $keys.Count; valueCount = $valueCount; valueTypes = $types }
}


# Decode only the two types observed in the reference backup. Structural
# validation is mandatory; wrapped binary and other kinds are not supported
# by this deliberately narrow comparison model. Never emit values publicly.
function ConvertTo-LegacyRegistryModel {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$Text,
          [Parameter(Mandatory)][string]$ExpectedRoot)
    $scope = Test-LegacyRegistryExportText -Text $Text -ExpectedRoot $ExpectedRoot
    if ($scope.valueTypes.dword -ne 0 -or $scope.valueTypes.typedHex -ne 0) {
        throw 'Typed comparison supports only REG_SZ and REG_BINARY.'
    }
    $sections = [Collections.Generic.List[object]]::new()
    $current = $null
    $timeout = [TimeSpan]::FromMilliseconds(100)
    $options = [Text.RegularExpressions.RegexOptions]::CultureInvariant
    $statement = [regex]::new('^(@|"(?:[^"\\]|\\["\\])*")=(.*)$', $options, $timeout)
    $unescape = [regex]::new('\\(["\\])', $options, $timeout)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    foreach ($raw in ($Text.Split([char]10) | Select-Object -Skip 1)) {
        if ($clock.ElapsedMilliseconds -gt 10000) { throw 'Typed comparison parsing budget exceeded.' }
        $line = $raw.Trim()
        if ($line.Length -eq 0) { continue }
        if ($line.StartsWith('[')) {
            $key = $line.Substring(1,$line.Length-2)
            $relative = if ($key -eq $ExpectedRoot) { '' } else { $key.Substring($ExpectedRoot.Length+1) }
            $current = [pscustomobject]@{
                relativeKey = $relative
                values = [Collections.Generic.List[object]]::new()
            }
            $sections.Add($current)
            continue
        }
        $match = $statement.Match($line)
        if (-not $match.Success -or $null -eq $current) { throw 'Unsupported typed registry statement.' }
        $name = $match.Groups[1].Value
        $data = $match.Groups[2].Value
        $name = if ($name -eq '@' -or $name -eq '""') { '' } else { $unescape.Replace($name.Substring(1,$name.Length-2), '$1') }
        if ($data.StartsWith('"')) {
            $kind = [Microsoft.Win32.RegistryValueKind]::String
            $value = $unescape.Replace($data.Substring(1,$data.Length-2), '$1')
        }
        elseif ($data.StartsWith('hex:',[StringComparison]::OrdinalIgnoreCase) -and -not $data.EndsWith('\')) {
            $kind = [Microsoft.Win32.RegistryValueKind]::Binary
            $digits = $data.Substring(4).Replace(',','')
            $value = [Convert]::FromHexString($digits)
        }
        else { throw 'Unsupported typed registry value or continuation.' }
        $current.values.Add([pscustomobject]@{ name = $name; kind = $kind; value = $value })
    }
    if ($sections.Count -ne $scope.sectionCount) { throw 'Typed model section count mismatch.' }
    $count = 0
    foreach ($entry in $sections) { $count += $entry.values.Count }
    if ($count -ne $scope.valueCount) { throw 'Typed model value count mismatch.' }
    # Require explicit parent sections so comparisons include empty keys.
    $paths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($entry in $sections) { [void]$paths.Add($entry.relativeKey) }
    foreach ($entry in $sections) {
        if ($entry.relativeKey -eq '') { continue }
        $last = $entry.relativeKey.LastIndexOf('\')
        $parent = if ($last -lt 0) { '' } else { $entry.relativeKey.Substring(0,$last) }
        if (-not $paths.Contains($parent)) { throw 'Typed model missing parent section.' }
    }
    [pscustomobject]@{ sections = $sections.ToArray(); valueCount = $count }
}

# OpenSubKey uses read-only access. The caller supplies an already opened
# base hive and a fixed destination path, never a path from backup metadata.
function Compare-LegacyRegistryModel {
    [CmdletBinding()]
    param([Parameter(Mandatory)]$Model,
          [Parameter(Mandatory)][Microsoft.Win32.RegistryKey]$Hive,
          [Parameter(Mandatory)][string]$RootPath)
    $result = [ordered]@{
        matchingKeys = 0; missingKeys = 0; matchingValues = 0
        missingValues = 0; differingValues = 0; extraValues = 0; extraChildKeys = 0
    }
    $children = @{}
    foreach ($entry in $Model.sections) {
        $children[$entry.relativeKey] = [Collections.Generic.List[string]]::new()
    }
    foreach ($entry in $Model.sections) {
        if ($entry.relativeKey -eq '') { continue }
        $last = $entry.relativeKey.LastIndexOf('\')
        $parent = if ($last -lt 0) { '' } else { $entry.relativeKey.Substring(0,$last) }
        $children[$parent].Add($entry.relativeKey.Substring($last+1))
    }
    foreach ($entry in $Model.sections) {
        $path = if ($entry.relativeKey -eq '') { $RootPath } else { $RootPath + '\' + $entry.relativeKey }
        $key = $Hive.OpenSubKey($path, $false)
        if ($null -eq $key) {
            $result.missingKeys++
            $result.missingValues += $entry.values.Count
            continue
        }
        try {
            $result.matchingKeys++
            $liveNames = @($key.GetValueNames())
            $expectedNames = @($entry.values | ForEach-Object { $_.name })
            foreach ($name in $liveNames) {
                if ($name -notin $expectedNames) { $result.extraValues++ }
            }
            foreach ($child in $key.GetSubKeyNames()) {
                if ($child -notin $children[$entry.relativeKey]) { $result.extraChildKeys++ }
            }
            foreach ($expected in $entry.values) {
                if ($expected.name -notin $liveNames) { $result.missingValues++; continue }
                if ($key.GetValueKind($expected.name) -ne $expected.kind) { $result.differingValues++; continue }
                $actual = $key.GetValue($expected.name, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
                $equal = if ($expected.kind -eq [Microsoft.Win32.RegistryValueKind]::Binary) {
                    $actual -is [byte[]] -and
                        [Convert]::ToBase64String($actual) -ceq [Convert]::ToBase64String($expected.value)
                } else {
                    $actual -is [string] -and [string]::Equals($actual,$expected.value,[StringComparison]::Ordinal)
                }
                if ($equal) { $result.matchingValues++ } else { $result.differingValues++ }
            }
        }
        finally { $key.Dispose() }
    }
    $result
}
