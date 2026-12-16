# Read-only preflight functions. A manifest hash checks consistency, not publisher identity.
function Get-VerifiedReleaseRuntime {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$PackageRoot)
    $root = [IO.Path]::GetFullPath($PackageRoot).TrimEnd('\')
    $manifestPath = Join-Path $root 'release-manifest.json'
    if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw 'Release manifest missing. Extract a complete verified release ZIP first.'
    }
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    if ($manifest.schemaVersion -ne 1) { throw 'Unsupported release manifest.' }
    $relativePaths = @(
        'bin\x64\DfgtDirectInputFfb.dll'
        'bin\x86\DfgtDirectInputFfb.dll'
        'bin\x64\DfgtFfbBroker.exe'
        'bin\x64\DfgtAgent.exe'
        'bin\x64\DfgtControl.exe'
    )
    foreach ($relative in $relativePaths) {
        $records = @($manifest.files | Where-Object path -eq $relative)
        if ($records.Count -ne 1 -or $records[0].sha256 -notmatch '^[A-Fa-f0-9]{64}$') {
            throw "Missing or ambiguous release runtime evidence: $relative"
        }
        $path = Join-Path $root $relative
        if (-not (Test-Path -LiteralPath $path -PathType Leaf) -or
            (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $records[0].sha256) {
            throw "Release runtime integrity mismatch: $relative"
        }
        $item = Get-Item -LiteralPath $path -Force
        while ($null -ne $item) {
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Release path contains a reparse point: $($item.FullName)"
            }
            if ($item.FullName -eq $root) { break }
            # DirectoryInfo.Parent returns a .NET object without provider-added properties.
            $item = if ($item -is [IO.DirectoryInfo]) { $item.Parent } else { $item.Directory }
        }
        $path
    }
}

function Assert-DfgtInstallTarget {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$InstallRoot,
        [Parameter(Mandatory)][string]$ExpectedRoot,
        [switch]$Repair
    )
    $root = [IO.Path]::GetFullPath($InstallRoot).TrimEnd('\')
    $expected = [IO.Path]::GetFullPath($ExpectedRoot).TrimEnd('\')
    if ($root -ne $expected -or [IO.Path]::GetFileName($root) -ne 'DfgtControl') {
        throw 'Installation must use the protected default DfgtControl directory.'
    }
    $parent = Split-Path -Parent $root
    $item = Get-Item -LiteralPath $parent -Force
    while ($null -ne $item) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw 'Installation parent contains a reparse point.'
        }
        $item = $item.Parent
    }
    if (Test-Path -LiteralPath $root) {
        $item = Get-Item -LiteralPath $root -Force
        if (-not $item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Installation root is not a normal directory.'
        }
        if (-not $Repair -and @(Get-ChildItem -LiteralPath $root -Force).Count -gt 0) {
            throw 'Installation directory is not empty. Refusing overwrite.'
        }
    }
    if ($Repair -and -not (Test-Path -LiteralPath (Join-Path $root 'install-manifest.json') -PathType Leaf)) {
        throw 'Repair requires an existing installation manifest.'
    }
}
