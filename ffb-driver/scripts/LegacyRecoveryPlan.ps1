# Recovery planning only. Neither a matching archive nor this plan permits
# staging drivers, recreating root devices or importing registry data.
function New-LegacyRecoveryPlan {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]$Archive,
        [Parameter(Mandatory)]$Snapshot,
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]]$DriverStore,
        [Parameter(Mandatory)][hashtable]$InstalledInfHashes
    )
    if ($Archive.kind -ne 'legacy-package-export-only' -or
        $Archive.removalAuthorized -ne $false -or $Archive.restoreAuthorized -ne $false -or
        $Snapshot.dfgtHardwareId -ne 'VID_046D&PID_C29A' -or
        $Archive.computer -ne $Snapshot.computer -or $Archive.account -ne $Snapshot.account -or
        [string]$Archive.windowsBuild -ne [string]$Snapshot.windowsBuild) {
        throw 'Recovery backup identity mismatch.'
    }
    $wheel = @($Archive.packages | Where-Object originalName -eq 'wmjoyhid.inf')
    $wheelSnapshot = @($Snapshot.packageEvidence)
    if ($wheel.Count -ne 1 -or $wheelSnapshot.Count -ne 1 -or
        $wheel[0].infSha256 -ne $wheelSnapshot[0].infSha256) {
        throw 'Wheel package differs between verified backups.'
    }
    $a = @($wheel[0].files)
    $b = @($wheelSnapshot[0].files)
    if ($a.Count -ne $b.Count) { throw 'Wheel package file count differs between backups.' }
    foreach ($file in $a) {
        $matchingRows = @($b | Where-Object relativePath -eq $file.relativePath)
        if ($matchingRows.Count -ne 1 -or $matchingRows[0].sha256 -ne $file.sha256 -or
            $matchingRows[0].length -ne $file.length) {
            throw 'Wheel package file evidence differs between backups.'
        }
    }

    $actions = @(foreach ($family in @('wmbenum.inf','wmvirhid.inf','wmjoyhid.inf')) {
        $packages = @($Archive.packages | Where-Object originalName -eq $family)
        if ($packages.Count -ne 1) { throw "Missing or ambiguous archive family: $family" }
        $package = $packages[0]
        $matchingRows = @($DriverStore | Where-Object {
            [IO.Path]::GetFileName([string]$_.OriginalFileName) -eq $family
        })
        $state = 'missing'
        $current = $null
        if ($matchingRows.Count -gt 1) {
            $state = 'ambiguous'
        }
        elseif ($matchingRows.Count -eq 1) {
            $current = [string]$matchingRows[0].Driver
            if ($current -notmatch '^oem[0-9]+\.inf$' -or
                $matchingRows[0].ProviderName -ne 'Logitech' -or
                [string]$matchingRows[0].Version -ne $package.version -or
                -not $InstalledInfHashes.ContainsKey($current) -or
                $InstalledInfHashes[$current] -ne $package.infSha256) {
                $state = 'conflict'
            }
            else { $state = 'already-staged-matching-inf' }
        }
        [ordered]@{
            originalName = $family
            archivedPublishedName = $package.publishedName
            currentPublishedName = $current
            state = $state
            proposedAction = switch ($state) {
                'missing' { 'Review staging exact archived package in isolated recovery test' }
                'already-staged-matching-inf' { 'Keep current package; do not overwrite' }
                default { 'Stop and investigate; do not overwrite' }
            }
        }
    })
    [ordered]@{
        schemaVersion = 1
        readOnly = $true
        restoreAuthorized = $false
        removalAuthorized = $false
        backupCrossCheckPassed = $true
        packagePlan = $actions
        hasConflicts = @($actions | Where-Object { $_.state -in @('ambiguous','conflict') }).Count -gt 0
        limitations = @(
            'Matching published INF hashes do not verify all installed driver files or device bindings.',
            'Staging a driver is not equivalent to restoring its device, filters or application registration.',
            'Original registry exports require a separately reviewed scoped recovery procedure.',
            'Do not disable Memory Integrity or Secure Boot to load an old driver.',
            'No recovery action was performed.'
        )
    }
}


# Pure selection from a freshly verified read-only plan. No user-supplied
# paths or published OEM names are ever used as pnputil arguments here.
function Get-LegacyRestagingCandidates {
    [CmdletBinding()]
    param([Parameter(Mandatory)]$Plan)
    if ($Plan.schemaVersion -ne 1 -or $Plan.readOnly -ne $true -or
        $Plan.backupCrossCheckPassed -ne $true -or
        $Plan.restoreAuthorized -ne $false -or $Plan.removalAuthorized -ne $false -or
        $Plan.hasConflicts -ne $false) {
        throw 'Recovery plan has conflicts or is not a verified read-only plan.'
    }
    $rows = @($Plan.packagePlan)
    $families = @('wmbenum.inf','wmvirhid.inf','wmjoyhid.inf')
    if ($rows.Count -ne $families.Count) { throw 'Unexpected recovery plan size.' }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    # Validate the entire plan before emitting any candidate.
    $candidates = @(foreach ($family in $families) {
        $row = @($rows | Where-Object originalName -eq $family)
        if ($row.Count -ne 1 -or
            $row[0].archivedPublishedName -notmatch '^oem[0-9]+\.inf$' -or
            -not $seen.Add([string]$row[0].archivedPublishedName)) {
            throw 'Unexpected or duplicate archive identity.'
        }
        switch ($row[0].state) {
            'missing' {
                if ($null -ne $row[0].currentPublishedName) { throw 'Missing package has a current OEM name.' }
                [pscustomobject]@{
                    originalName = $family
                    archivedPublishedName = [string]$row[0].archivedPublishedName
                }
            }
            'already-staged-matching-inf' {
                if ($row[0].currentPublishedName -notmatch '^oem[0-9]+\.inf$') {
                    throw 'Invalid current OEM name.'
                }
            }
            default { throw 'Unknown or unsafe recovery state.' }
        }
    })
    $candidates
}

function Get-LegacyRestagingInf {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$ArchiveDirectory,
          [Parameter(Mandatory)]$Candidate)
    if ($Candidate.originalName -notin @('wmbenum.inf','wmvirhid.inf','wmjoyhid.inf') -or
        $Candidate.archivedPublishedName -notmatch '^oem[0-9]+\.inf$') {
        throw 'Invalid restaging candidate.'
    }
    $root = Join-Path ([IO.Path]::GetFullPath($ArchiveDirectory)) $Candidate.archivedPublishedName
    $files = @(Get-ChildItem -LiteralPath $root -File -Recurse -Force |
        Where-Object Extension -eq '.inf')
    if ($files.Count -ne 1 -or $files[0].Name -ne $Candidate.originalName) {
        throw 'Missing or ambiguous restaging INF.'
    }
    $item = $files[0]
    while ($null -ne $item) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw 'Restaging path contains a reparse point.'
        }
        $item = if ($item -is [IO.FileInfo]) { $item.Directory } else { $item.Parent }
    }
    $files[0].FullName
}
