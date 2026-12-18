# Filesystem only. Caller verifies the trusted Program Files parent.
function Save-DfgtRuntime {
    param([string]$Root, [string]$History, [string]$Action, [string]$Account,
          [string]$Sid, [string]$PackageRoot)
    $package = @(Get-VerifiedReleaseRuntime -PackageRoot $PackageRoot)
    $manifestPath = Join-Path $root 'install-manifest.json'
    $manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
    $owned = @(Get-VerifiedDfgtOwnedFiles -InstallRoot $root -Manifest $manifest -Account $Account)
    if ([string]::IsNullOrWhiteSpace($manifest.backup)) { throw 'Original installation backup reference missing.' }
    if (-not (Test-Path -LiteralPath $history)) {
        New-Item -ItemType Directory -Path $history | Out-Null
    }
    $folder = Get-Item -LiteralPath $history -Force
    if (-not $folder.PSIsContainer -or ($folder.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Invalid recovery directory.'
    }
    if ($Action -eq 'Rollback') {
        # Only data files from a previous verified snapshot. Never run scripts from backups.
        $previous = Get-ChildItem -LiteralPath $history -Directory |
            Where-Object Name -Match '^Upgrade-\d{17}-[a-f0-9]{32}$' |
            Sort-Object Name -Descending | Select-Object -First 1
        if (!$previous -or ($previous.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'No completed recovery snapshot available.'
        }
        $evidence = Get-Item -LiteralPath (Join-Path $previous.FullName 'release-manifest.json') -Force
        if ($evidence.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Invalid recovery manifest.' }
        $saved = Get-Content -LiteralPath $evidence.FullName -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($saved.owner -ne $Sid) { throw 'Recovery account mismatch.' }
        if ($saved.baseline -ne $manifest.backup) { throw 'Recovery installation mismatch.' }
        $restore = @(Get-VerifiedReleaseRuntime -PackageRoot $previous.FullName)
    }
    $name = $Action + '-' + [DateTime]::UtcNow.ToString('yyyyMMddHHmmssfff') + '-' + [guid]::NewGuid().ToString('N')
    $pending = Join-Path $history ('pending-' + $name)
    New-Item -ItemType Directory -Path $pending | Out-Null
    $version = if ($manifest.PSObject.Properties['version']) { $manifest.version } else { 'unversioned' }
    $records = foreach ($path in $owned) {
        $relative = $path.Substring($root.Length + 1)
        $copy = Join-Path $pending $relative
        New-Item -ItemType Directory -Path (Split-Path -Parent $copy) -Force | Out-Null
        Copy-Item -LiteralPath $path -Destination $copy
        $expected = @($manifest.files | Where-Object path -eq $path)[0].sha256
        if ((Get-FileHash -LiteralPath $copy -Algorithm SHA256).Hash -ne $expected) {
            throw 'Recovery copy integrity failure.'
        }
        [ordered]@{ path = $relative; sha256 = $expected }
    }
    $snapshot = [ordered]@{ schemaVersion = 1; version = $version; owner = $Sid; baseline = $manifest.backup; files = @($records) }
    $snapshot | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $pending 'release-manifest.json') -Encoding UTF8
    Copy-Item -LiteralPath $manifestPath -Destination $pending
    $null = @(Get-VerifiedReleaseRuntime -PackageRoot $pending)
    Rename-Item -LiteralPath $pending -NewName $name
    if ($Action -eq 'Rollback') {
        for ($i = 0; $i -lt $package.Count; $i++) {
            Copy-Item -LiteralPath $restore[$i] -Destination $package[$i] -Force
        }
        $saved | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $PackageRoot 'release-manifest.json') -Encoding UTF8
        $null = @(Get-VerifiedReleaseRuntime -PackageRoot $PackageRoot)
    }
}
