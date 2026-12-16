# Windows DISM's PowerShell module can fail under PowerShell 7 even when
# Windows PowerShell 5.1 works. Use a fixed, read-only child command and
# a single ASCII/base64 JSON envelope to preserve Unicode paths and versions.
function ConvertFrom-LegacyDriverStoreEnvelope {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]]$Lines,
        [Parameter(Mandatory)][int]$ExitCode
    )
    if ($ExitCode -ne 0) {
        throw "Windows PowerShell DISM inventory failed (exit $ExitCode): $($Lines -join ' ')"
    }
    if ($Lines.Count -ne 1 -or [string]$Lines[0] -notmatch '^[A-Za-z0-9+/]+={0,2}$') {
        throw 'Unexpected DISM inventory response; refusing export.'
    }
    try {
        $json = [Text.UTF8Encoding]::new($false, $true).GetString(
            [Convert]::FromBase64String([string]$Lines[0]))
        $records = ConvertFrom-Json -InputObject $json -NoEnumerate -ErrorAction Stop
    }
    catch {
        throw "Invalid DISM inventory envelope: $($_.Exception.Message)"
    }
    if ($records -isnot [array]) { throw 'Expected a DISM inventory array.' }
    foreach ($record in $records) {
        if ($null -eq $record -or
            $record.Driver -isnot [string] -or
            $record.OriginalFileName -isnot [string] -or
            $record.ProviderName -isnot [string] -or
            $record.Version -isnot [string]) {
            throw 'Invalid DISM inventory record.'
        }
        $record
    }
}

function Get-LegacyDriverStoreInventory {
    [CmdletBinding()]
    param()
    if (-not [Environment]::Is64BitProcess -or $PSVersionTable.PSVersion.Major -lt 7) {
        throw 'Use elevated 64-bit PowerShell 7 or later.'
    }
    $hostPath = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    if (-not (Test-Path -LiteralPath $hostPath -PathType Leaf)) {
        throw 'Windows PowerShell is unavailable; refusing export.'
    }
    $command = @'
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
try {
    Import-Module Dism -ErrorAction Stop
    $rows = @(Get-WindowsDriver -Online -ErrorAction Stop | ForEach-Object {
        [pscustomobject]@{
            Driver = [string]$_.Driver
            OriginalFileName = [string]$_.OriginalFileName
            ProviderName = [string]$_.ProviderName
            Version = [string]$_.Version
        }
    })
    $json = ConvertTo-Json -InputObject $rows -Depth 4 -Compress
    [Console]::WriteLine([Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($json)))
    exit 0
}
catch {
    [Console]::Error.WriteLine($_.Exception.Message)
    exit 1
}
'@
    $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command))
    $PSNativeCommandUseErrorActionPreference = $false
    $lines = @(& $hostPath -NoLogo -NoProfile -NonInteractive -EncodedCommand $encoded 2>&1)
    $exitCode = $LASTEXITCODE
    ConvertFrom-LegacyDriverStoreEnvelope -Lines $lines -ExitCode $exitCode
}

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
