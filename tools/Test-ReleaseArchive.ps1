# Verify the completed distribution against the local build manifest without extraction.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Archive, [Parameter(Mandatory)][string]$Stage)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$digest = (Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash
$line = (Get-Content -LiteralPath "$Archive.sha256" -Raw).TrimEnd()
if ($line -cne ($digest.ToLowerInvariant() + '  ' + [IO.Path]::GetFileName($Archive))) {
    throw 'Archive checksum or filename mismatch.'
}
$prefix = [IO.Path]::GetFileName($Stage.TrimEnd('\','/')) + '/'
$manifest = Join-Path $Stage 'release-manifest.json'
$expected = @{ 'release-manifest.json' = (Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash }
$data = Get-Content -LiteralPath $manifest -Raw -Encoding UTF8 | ConvertFrom-Json
if ($data.schemaVersion -ne 1) { throw 'Unsupported release manifest.' }
foreach ($file in $data.files) {
    $relative = $file.path.Replace('\','/')
    if ($expected.ContainsKey($relative) -or $relative -notmatch '^[a-zA-Z0-9_./-]+$' -or
        $relative -match '(^|/)\.{0,2}(/|$)' -or $file.sha256 -notmatch '^[a-f0-9]{64}$') {
        throw "Invalid release record: $relative"
    }
    $expected.Add($relative, $file.sha256)
}
$zip = [IO.Compression.ZipFile]::OpenRead($Archive)
try {
    foreach ($entry in $zip.Entries) {
        $path = $entry.FullName.Replace('\','/')
        if (!$path.StartsWith($prefix, [StringComparison]::Ordinal)) { throw "Unexpected ZIP root: $path" }
        $relative = $path.Substring($prefix.Length)
        if ($entry.Length -eq 0 -and $relative -cin @('','bin/','bin/x64/','bin/x86/','scripts/','docs/')) { continue }
        if (!$expected.ContainsKey($relative) -or $relative -cnotin $expected.Keys) {
            throw "Unexpected or duplicate ZIP entry: $path"
        }
        $stream = $entry.Open()
        try { $actual = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($stream)) }
        finally { $stream.Dispose() }
        if ($actual -ne $expected[$relative]) { throw "ZIP entry integrity mismatch: $path" }
        $expected.Remove($relative)
    }
    if ($expected.Count) { throw "Missing ZIP entries: $($expected.Keys -join ', ')" }
} finally { $zip.Dispose() }
Write-Host 'Archive checksum, manifest and ZIP file contents verified.'
