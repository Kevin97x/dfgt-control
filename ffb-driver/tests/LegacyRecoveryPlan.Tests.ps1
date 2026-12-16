[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\LegacyRecoveryPlan.ps1')
$script:passed = 0
function Assert-True {
    param([bool]$Condition,[string]$Name)
    if (-not $Condition) { throw "FAILED: $Name" }
    $script:passed++
    Write-Host "PASS: $Name"
}
function Assert-Throws {
    param([scriptblock]$Action,[string]$Pattern,[string]$Name)
    $message = ''
    try { & $Action | Out-Null } catch { $message = $_.Exception.Message }
    Assert-True ($message -match $Pattern) $Name
}
$hash = 'A' * 64
$archive = [pscustomobject]@{
    kind = 'legacy-package-export-only'; removalAuthorized = $false; restoreAuthorized = $false
    computer = 'TEST'; account = 'TEST\user'; windowsBuild = '12345'
    packages = @(
        [pscustomobject]@{ originalName = 'wmjoyhid.inf'; publishedName = 'oem71.inf'; version = '5.9.129.0'; infSha256 = $hash; files = @([pscustomobject]@{ relativePath = 'wmjoyhid.inf'; length = 42; sha256 = $hash }) }
        [pscustomobject]@{ originalName = 'wmvirhid.inf'; publishedName = 'oem72.inf'; version = '5.9.129.0'; infSha256 = $hash; files = @() }
        [pscustomobject]@{ originalName = 'wmbenum.inf'; publishedName = 'oem73.inf'; version = '5.9.129.0'; infSha256 = $hash; files = @() }
    )
}
$snapshot = [pscustomobject]@{
    dfgtHardwareId = 'VID_046D&PID_C29A'; computer = 'TEST'; account = 'TEST\user'; windowsBuild = '12345'
    packageEvidence = @([pscustomobject]@{ infSha256 = $hash; files = @([pscustomobject]@{ relativePath = 'wmjoyhid.inf'; length = 42; sha256 = $hash }) })
}
$inventory = @(
    [pscustomobject]@{ Driver = 'oem81.inf'; OriginalFileName = 'C:\Store\wmjoyhid.inf'; ProviderName = 'Logitech'; Version = '5.9.129.0' }
    [pscustomobject]@{ Driver = 'oem82.inf'; OriginalFileName = 'C:\Store\wmvirhid.inf'; ProviderName = 'Logitech'; Version = '5.9.129.0' }
    [pscustomobject]@{ Driver = 'oem83.inf'; OriginalFileName = 'C:\Store\wmbenum.inf'; ProviderName = 'Logitech'; Version = '5.9.129.0' }
    [pscustomobject]@{ Driver = 'oem84.inf'; OriginalFileName = 'C:\Store\lghub.inf'; ProviderName = 'Logitech'; Version = '2026.0.0.0' }
)
$hashes = @{ 'oem81.inf' = $hash; 'oem82.inf' = $hash; 'oem83.inf' = $hash }
$run = { New-LegacyRecoveryPlan -Archive $archive -Snapshot $snapshot -DriverStore $inventory -InstalledInfHashes $hashes }
$r = & $run
Assert-True ($r.packagePlan.Count -eq 3 -and @($r.packagePlan | Where-Object state -eq 'already-staged-matching-inf').Count -eq 3) 'Keep matching packages despite changed OEM numbers'
Assert-True (-not $r.restoreAuthorized -and -not $r.removalAuthorized -and $r.readOnly) 'Plan never grants authorization'
Assert-True (@($r.packagePlan | Where-Object currentPublishedName -eq 'oem84.inf').Count -eq 0) 'Exclude G HUB'
$full = $inventory
$inventory = @($full[0],$full[2],$full[3])
$r = & $run
Assert-True (@($r.packagePlan | Where-Object state -eq 'missing').Count -eq 1) 'Identify missing virtual HID package'
$inventory = $full + $full[0]
$r = & $run
Assert-True ($r.hasConflicts -and @($r.packagePlan | Where-Object state -eq 'ambiguous').Count -eq 1) 'Refuse duplicate family'
$inventory = $full
$hashes['oem81.inf'] = 'B' * 64
$r = & $run
Assert-True ($r.hasConflicts -and @($r.packagePlan | Where-Object state -eq 'conflict').Count -eq 1) 'Detect different installed INF'
$hashes['oem81.inf'] = $hash
$snapshot.account = 'OTHER\user'
Assert-Throws $run 'identity mismatch' 'Reject different backup accounts'
$snapshot.account = 'TEST\user'
$snapshot.packageEvidence[0].infSha256 = 'B' * 64
Assert-Throws $run 'differs between verified backups' 'Reject different wheel INF'
$snapshot.packageEvidence[0].infSha256 = $hash
$snapshot.packageEvidence[0].files[0].sha256 = 'B' * 64
Assert-Throws $run 'file evidence differs' 'Reject different wheel file'

$snapshot.packageEvidence[0].files[0].sha256 = $hash
$inventory = $full
$r = & $run
Assert-True (@(Get-LegacyRestagingCandidates -Plan $r).Count -eq 0) 'Matching packages require no staging'
$inventory = @($full[0],$full[3])
$r = & $run
$candidates = @(Get-LegacyRestagingCandidates -Plan $r)
Assert-True ($candidates.Count -eq 2 -and $candidates[0].originalName -eq 'wmbenum.inf' -and $candidates[1].originalName -eq 'wmvirhid.inf') 'Only missing families, deterministic order'
$inventory = $full + $full[0]
$r = & $run
Assert-Throws { Get-LegacyRestagingCandidates -Plan $r } 'conflicts' 'Restaging refuses ambiguous store'
$inventory = $full
$r = & $run
$r.packagePlan[0].state = 'unexpected'
Assert-Throws { Get-LegacyRestagingCandidates -Plan $r } 'unsafe recovery state' 'Reject unknown state'
$r = & $run
$r.packagePlan[0].archivedPublishedName = '..\outside'
Assert-Throws { Get-LegacyRestagingCandidates -Plan $r } 'archive identity' 'Reject unsafe OEM path'
$r = & $run
$r.packagePlan[0].archivedPublishedName = $r.packagePlan[1].archivedPublishedName
Assert-Throws { Get-LegacyRestagingCandidates -Plan $r } 'duplicate archive identity' 'Reject duplicate OEM identity'
$root = Join-Path ([IO.Path]::GetTempPath()) ('dfgt-restage-' + [guid]::NewGuid().ToString('N'))
try {
    $folder = Join-Path $root 'oem71.inf'
    New-Item -ItemType Directory -Path $folder -Force | Out-Null
    $inf = Join-Path $folder 'wmjoyhid.inf'
    Set-Content -LiteralPath $inf -Value 'synthetic fixture only'
    $candidate = [pscustomobject]@{ originalName = 'wmjoyhid.inf'; archivedPublishedName = 'oem71.inf' }
    Assert-True ((Get-LegacyRestagingInf -ArchiveDirectory $root -Candidate $candidate) -eq $inf) 'Resolve exact archived INF'
    Set-Content -LiteralPath (Join-Path $folder 'other.inf') -Value 'synthetic'
    Assert-Throws { Get-LegacyRestagingInf -ArchiveDirectory $root -Candidate $candidate } 'ambiguous restaging INF' 'Reject second INF'
    $candidate.archivedPublishedName = '..\outside'
    Assert-Throws { Get-LegacyRestagingInf -ArchiveDirectory $root -Candidate $candidate } 'Invalid restaging candidate' 'Reject path traversal'
}
finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
Write-Host "Legacy recovery plan tests passed: $script:passed"
