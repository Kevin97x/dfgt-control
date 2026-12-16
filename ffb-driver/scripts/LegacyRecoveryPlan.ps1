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
