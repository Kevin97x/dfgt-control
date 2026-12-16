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
