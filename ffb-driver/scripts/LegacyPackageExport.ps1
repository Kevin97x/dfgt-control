# Package export only, never installation/removal authorization.
function Get-LegacyPackageExportPlan {
    [CmdletBinding()]
    param([Parameter(Mandatory)][AllowEmptyCollection()][object[]]$DriverStore)

    $families = [ordered]@{
        'wmjoyhid.inf' = @('WmJoyhid.cat','WmHidLo.sys','WmFilter.sys','WmJoyFrc.dll','WmJoyF32.dll')
        'wmvirhid.inf' = @('WmVirHid.cat','WmVirHid.sys','WmJoyFrc.dll','WmJoyF32.dll')
        'wmbenum.inf' = @('WmBEnum.cat','WmBEnum.sys','WmXlCore.sys')
    }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($family in $families.Keys) {
        $matches = @($DriverStore | Where-Object {
            [IO.Path]::GetFileName([string]$_.OriginalFileName) -eq $family
        })
        if ($matches.Count -ne 1) {
            throw "Expected exactly one installed $family package; found $($matches.Count)."
        }
        $record = $matches[0]
        if ($record.Driver -notmatch '^oem[0-9]+\.inf$' -or
            $record.ProviderName -ne 'Logitech' -or
            [string]$record.Version -ne '5.9.129.0' -or
            -not $seen.Add([string]$record.Driver)) {
            throw "Unexpected or ambiguous package identity: $family"
        }
        [ordered]@{
            originalName = $family
            publishedName = [string]$record.Driver
            version = [string]$record.Version
            requiredFiles = @($family) + @($families[$family])
            removalAuthorized = $false
        }
    }
}

function Get-LegacyExportFileEvidence {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$Directory,
        [Parameter(Mandatory)]$Package,
        [Parameter(Mandatory)][ValidatePattern('^[A-Fa-f0-9]{64}$')][string]$PublishedInfHash
    )
    $root = [IO.Path]::GetFullPath($Directory).TrimEnd('\')
    $rootItem = Get-Item -LiteralPath $root -Force
    if ($rootItem -isnot [IO.DirectoryInfo] -or
        ($rootItem.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Invalid package export directory.'
    }
    $entries = @(Get-ChildItem -LiteralPath $root -Recurse -Force)
    if (@($entries | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count -gt 0) {
        throw 'Export contains a reparse point.'
    }
    $files = @($entries | Where-Object { $_ -is [IO.FileInfo] })
    foreach ($required in $Package.requiredFiles) {
        if (@($files | Where-Object Name -eq $required).Count -ne 1) {
            throw "Missing or ambiguous required export file: $required"
        }
    }
    $inf = @($files | Where-Object Extension -eq '.inf')
    if ($inf.Count -ne 1 -or $inf[0].Name -ne $Package.originalName -or
        (Get-FileHash -LiteralPath $inf[0].FullName -Algorithm SHA256).Hash -ne $PublishedInfHash) {
        throw 'Exported INF does not match the published INF.'
    }
    foreach ($file in ($files | Sort-Object FullName)) {
        [ordered]@{
            relativePath = [IO.Path]::GetRelativePath($root, $file.FullName)
            length = $file.Length
            sha256 = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
        }
    }
}
