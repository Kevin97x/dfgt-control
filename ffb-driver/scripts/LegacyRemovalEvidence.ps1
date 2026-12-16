# Read-only package evidence validation for wheel-only migration.
function Assert-DfgtWheelPackageEvidence {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$PackageName,
        [Parameter(Mandatory)]$Evidence,
        [Parameter(Mandatory)][string]$PackageRoot,
        [Parameter(Mandatory)][string]$PublishedInfPath,
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]]$CurrentBindings
    )
    $wheelPattern = '^(USB|HID)\\VID_046D&PID_C29A\\'
    if ($PackageName -notmatch '^oem[0-9]+\.inf$' -or
        $Evidence.publishedName -ne $PackageName) {
        throw 'Package name is invalid or does not match backup evidence.'
    }
    if ($Evidence.infSha256 -notmatch '^[A-Fa-f0-9]{64}$' -or
        -not (Test-Path -LiteralPath $PublishedInfPath -PathType Leaf) -or
        (Get-FileHash -LiteralPath $PublishedInfPath -Algorithm SHA256).Hash -ne $Evidence.infSha256) {
        throw "Published INF changed or is missing: $PackageName. Create a fresh backup."
    }
    $infText = Get-Content -LiteralPath $PublishedInfPath -Raw
    if ($infText -notmatch '(?i)\bVID_046D&PID_C29A\b' -or
        $infText -match '(?i)\bWmBEnum\.sys\b') {
        throw "Published INF does not match the wheel-only migration scope: $PackageName"
    }
    $backupBindings = @($Evidence.devices | Where-Object { $null -ne $_ })
    foreach ($set in @(
        @{ Name = 'Backup'; Bindings = $backupBindings },
        @{ Name = 'Current'; Bindings = $CurrentBindings }
    )) {
        if ($set.Bindings.Count -eq 0 -or
            @($set.Bindings | Where-Object {
                $_.DeviceID -notmatch $wheelPattern -or $_.InfName -ne $PackageName -or
                $_.DriverProviderName -ne 'Logitech'
            }).Count -gt 0) {
            throw "$($set.Name) bindings are missing, ambiguous or include non-wheel devices: $PackageName"
        }
    }
    $root = [IO.Path]::GetFullPath($PackageRoot).TrimEnd('\')
    $files = @($Evidence.files | Where-Object { $null -ne $_ })
    if ($files.Count -eq 0) { throw "No exported package files: $PackageName" }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $matchingInf = $false
    foreach ($file in $files) {
        if ([string]::IsNullOrWhiteSpace($file.relativePath) -or
            [IO.Path]::IsPathRooted([string]$file.relativePath) -or
            $file.sha256 -notmatch '^[A-Fa-f0-9]{64}$') {
            throw "Malformed exported file evidence: $PackageName"
        }
        $candidate = [IO.Path]::GetFullPath((Join-Path $root ([string]$file.relativePath)))
        if (-not $candidate.StartsWith("$root\", [StringComparison]::OrdinalIgnoreCase) -or
            -not $seen.Add($candidate) -or
            -not (Test-Path -LiteralPath $candidate -PathType Leaf)) {
            throw "Exported package file missing, duplicated or escaped: $candidate"
        }
        if ((Get-Item -LiteralPath $candidate).Length -ne [long]$file.length -or
            (Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash -ne $file.sha256) {
            throw "Exported package file changed: $candidate"
        }
        if ([IO.Path]::GetExtension($candidate) -eq '.inf' -and
            $file.sha256 -eq $Evidence.infSha256) {
            $matchingInf = $true
        }
    }
    if (-not $matchingInf) {
        throw "Exported package has no INF matching the current published INF: $PackageName"
    }
}
