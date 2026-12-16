# Read-only validation of the installation manifest and owned runtime files.
function Get-VerifiedDfgtOwnedFiles {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$InstallRoot,
        [Parameter(Mandatory)]$Manifest,
        [Parameter(Mandatory)][string]$Account
    )
    $root = [IO.Path]::GetFullPath($InstallRoot).TrimEnd('\')
    if ([IO.Path]::GetFileName($root) -ne 'DfgtControl' -or
        [IO.Path]::GetFullPath([string]$Manifest.installRoot).TrimEnd('\') -ne $root -or
        $Manifest.installedBy -ne $Account -or
        $Manifest.providerClsid -ne '{806A045D-E7E8-491E-A607-31495A7BF4A3}') {
        throw 'Installation identity or account mismatch.'
    }
    $entries = @(Get-Item -LiteralPath $root -Force) + @(Get-ChildItem -LiteralPath $root -Recurse -Force)
    if (@($entries | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count -gt 0) {
        throw 'Install root contains a reparse point.'
    }
    $expected = @(
        'bin\x64\DfgtDirectInputFfb.dll'
        'bin\x86\DfgtDirectInputFfb.dll'
        'bin\x64\DfgtFfbBroker.exe'
        'bin\x64\DfgtAgent.exe'
        'bin\x64\DfgtControl.exe'
    ) | ForEach-Object { Join-Path $root $_ }
    $files = @($Manifest.files | Where-Object { $null -ne $_ })
    if ($files.Count -ne $expected.Count) { throw 'Unexpected runtime file count.' }
    $owned = @(
        foreach ($path in $expected) {
            $matching = @($files | Where-Object path -eq $path)
            if ($matching.Count -ne 1 -or $matching[0].sha256 -notmatch '^[a-fA-F0-9]{64}$') {
                throw "Missing or ambiguous runtime evidence: $path"
            }
            if (-not (Test-Path -LiteralPath $path -PathType Leaf) -or
                (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $matching[0].sha256) {
                throw "Runtime integrity mismatch: $path"
            }
            $path
        }
    )
    $manifestPath = Join-Path $root 'install-manifest.json'
    if (@($entries | Where-Object { -not $_.PSIsContainer -and
            $_.FullName -ne $manifestPath -and $_.FullName -notin $owned }).Count -gt 0) {
        throw 'Unowned files exist in the installation directory.'
    }
    $owned
}
