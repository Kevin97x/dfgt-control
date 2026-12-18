[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?$')]
    [string]$Version,

    [switch]$BuildSetup,
    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = Split-Path -Parent $PSScriptRoot
$driver = Join-Path $root 'ffb-driver'
$artifacts = Join-Path $root 'artifacts'
$stage = Join-Path $artifacts "DfgtControl-v$Version-win"
$zip = Join-Path $artifacts "DfgtControl-v$Version-win.zip"
$checksum = "$zip.sha256"
$resolvedRoot = [IO.Path]::GetFullPath($root).TrimEnd('\')
$resolvedArtifacts = [IO.Path]::GetFullPath($artifacts).TrimEnd('\')
if (-not $resolvedArtifacts.StartsWith(
        $resolvedRoot + '\',
        [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Artifact directory escaped the repository root.'
}

function Invoke-Checked {
    param(
        [Parameter(Mandatory)][string]$File,
        [Parameter(Mandatory)][string[]]$Arguments
    )
    & $File @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$File failed with exit code $LASTEXITCODE"
    }
}

New-Item -ItemType Directory -Path $artifacts -Force | Out-Null

Invoke-Checked cmake @(
    '-S', $driver,
    '-B', (Join-Path $driver 'build-x64'),
    '-A', 'x64')
Invoke-Checked cmake @(
    '--build', (Join-Path $driver 'build-x64'),
    '--config', 'Release')
Invoke-Checked cmake @(
    '-S', $driver,
    '-B', (Join-Path $driver 'build-x86'),
    '-A', 'Win32')
Invoke-Checked cmake @(
    '--build', (Join-Path $driver 'build-x86'),
    '--config', 'Release',
    '--target',
    'DfgtDirectInputFfb',
    'DfgtFfbComSmoke',
    'DfgtProtocolTests',
    'DfgtRawInputBaseline',
    'DfgtIpcLatencyBenchmark',
    'DfgtOverlappedPipeTests',
    'DfgtTimingSamplesTests',
    'DfgtConstantReportCacheTests',
    'DfgtStopSequenceTests',
    'DfgtBrokerSessionFaultTests',
    'DfgtProviderSchedulerTests',
    'DfgtProviderIntegrationTests',
    'DfgtBrokerSafetyGateTests',
    'DfgtControlClientTests',
    'DfgtDurableSafetyRecordTests',
    'DfgtFfbRehearsal',
    'DfgtOverlappedHidOutputTests',
    'DfgtDeviceBindingCandidates',
    'DfgtHidCapabilities',
    'DfgtNativeModeProbe',
    'DfgtDirectInputInventory',
    'DfgtFfbTimingProbe')
Invoke-Checked dotnet @(
    'publish', (Join-Path $driver 'ui\DfgtControl.csproj'),
    '-c', 'Release',
    '-r', 'win-x64',
    '--self-contained', 'false',
    '-o', (Join-Path $driver 'ui\publish'))

if (-not $SkipTests) {
    & (Join-Path $driver 'tests\VerifyHvciStack.Tests.ps1')
    & (Join-Path $driver 'tests\LegacyMigrationInventory.Tests.ps1')
    & (Join-Path $driver 'tests\LegacyRemovalEvidence.Tests.ps1')
    & (Join-Path $driver 'tests\LegacyBackupVerification.Tests.ps1')
    & (Join-Path $driver 'tests\UninstallOwnership.Tests.ps1')
    & (Join-Path $driver 'tests\InstallPreflight.Tests.ps1')
    & (Join-Path $driver 'tests\SetupRecovery.Tests.ps1')
    & (Join-Path $driver 'tests\MaintenanceSafety.Tests.ps1')
    Invoke-Checked dotnet @('run', '--project', (Join-Path $driver 'tests\ProfileChecks\ProfileChecks.csproj'), '-c', 'Release')
    & (Join-Path $driver 'tests\LegacyBusDiagnostics.Tests.ps1')
    & (Join-Path $driver 'tests\LegacyPackageExport.Tests.ps1')
    & (Join-Path $driver 'tests\LegacyRecoveryPlan.Tests.ps1')
    & (Join-Path $driver 'tests\LegacyRegistryScope.Tests.ps1')
    & (Join-Path $driver 'tests\LegacyRegistryRehearsal.Tests.ps1')
    if ($env:GITHUB_ACTIONS -eq 'true' -and $env:RUNNER_ENVIRONMENT -eq 'github-hosted') {
        Invoke-Checked (Join-Path $driver 'build-x64\Release\DfgtDeviceBindingCandidates.exe') @('--expect-no-wheel')
        Invoke-Checked (Join-Path $driver 'build-x86\Release\DfgtDeviceBindingCandidates.exe') @('--expect-no-wheel')
        Invoke-Checked (Join-Path $driver 'build-x64\Release\DfgtHidCapabilities.exe') @('--expect-no-wheel')
        Invoke-Checked (Join-Path $driver 'build-x86\Release\DfgtHidCapabilities.exe') @('--expect-no-wheel')
        Invoke-Checked (Join-Path $driver 'build-x64\Release\DfgtNativeModeProbe.exe') @('--expect-no-wheel')
        Invoke-Checked (Join-Path $driver 'build-x86\Release\DfgtNativeModeProbe.exe') @('--expect-no-wheel')
        Invoke-Checked (Join-Path $driver 'build-x64\Release\DfgtDirectInputInventory.exe') @('--expect-no-wheel')
        Invoke-Checked (Join-Path $driver 'build-x86\Release\DfgtDirectInputInventory.exe') @('--expect-no-wheel')
    }
    Invoke-Checked (Join-Path $driver 'build-x64\Release\DfgtFfbComSmoke.exe') @((Join-Path $driver 'build-x64\Release\DfgtDirectInputFfb.dll'))
    Invoke-Checked (Join-Path $driver 'build-x86\Release\DfgtFfbComSmoke.exe') @((Join-Path $driver 'build-x86\Release\DfgtDirectInputFfb.dll'))
    Invoke-Checked (Join-Path $driver 'build-x64\Release\DfgtFfbComSmoke.exe') @((Join-Path $driver 'build-x64\Release\DfgtDirectInputFfbTimingLab.dll'))
    Invoke-Checked (Join-Path $driver 'build-x86\Release\DfgtFfbComSmoke.exe') @((Join-Path $driver 'build-x86\Release\DfgtDirectInputFfbTimingLab.dll'))
    Invoke-Checked ctest @(
        '--test-dir', (Join-Path $driver 'build-x64'),
        '-C', 'Release',
        '--output-on-failure')
    Invoke-Checked ctest @(
        '--test-dir', (Join-Path $driver 'build-x86'),
        '-C', 'Release',
        '--output-on-failure')
}

if (Test-Path -LiteralPath $stage) {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
if (Test-Path -LiteralPath $zip) {
    Remove-Item -LiteralPath $zip -Force
}
New-Item -ItemType Directory -Path `
    (Join-Path $stage 'bin\x64'), `
    (Join-Path $stage 'bin\x86'), `
    (Join-Path $stage 'scripts'), `
    (Join-Path $stage 'docs') -Force | Out-Null

$release64 = Join-Path $driver 'build-x64\Release'
$release86 = Join-Path $driver 'build-x86\Release'
$uiPublish = Join-Path $driver 'ui\publish'

Copy-Item (Join-Path $release64 'DfgtDirectInputFfb.dll') `
    (Join-Path $stage 'bin\x64')
Copy-Item (Join-Path $release64 'DfgtFfbBroker.exe') `
    (Join-Path $stage 'bin\x64')
Copy-Item (Join-Path $release64 'DfgtAgent.exe') `
    (Join-Path $stage 'bin\x64')
Copy-Item (Join-Path $uiPublish 'DfgtControl.exe') `
    (Join-Path $stage 'bin\x64')
Copy-Item (Join-Path $release86 'DfgtDirectInputFfb.dll') `
    (Join-Path $stage 'bin\x86')
$publicScripts = @(
    'Get-LegacyMigrationInventory.ps1',
    'Get-LegacyBusDiagnostics.ps1',
    'LegacyBusDiagnostics.ps1',
    'Backup-LogitechLegacyStack.ps1',
    'Backup-LegacyDriverPackages.ps1',
    'Test-LegacyPackageExport.ps1',
    'Get-LegacyRecoveryPlan.ps1',
    'Restore-LegacyPackageStaging.ps1',
    'Test-LegacyRegistryScope.ps1',
    'LegacyRegistryScope.ps1',
    'LegacyRegistryRehearsal.ps1',
    'LegacyOemRecovery.ps1',
    'Get-LegacyOemRecoveryPlan.ps1',
    'Test-LegacyRegistryRecovery.ps1',
    'LegacyRecoveryPlan.ps1',
    'LegacyPackageExport.ps1',
    'Test-LegacyBackup.ps1',
    'Install-DfgtFfb.ps1',
    'InstallPreflight.ps1',
    'MaintenanceSafety.ps1',
    'Remove-LogitechLegacyStack.ps1',
    'LegacyRemovalEvidence.ps1',
    'Uninstall-DfgtFfb.ps1',
    'UninstallOwnership.ps1',
    'Verify-HvciStack.ps1'
)
foreach ($script in $publicScripts) {
    Copy-Item -LiteralPath (Join-Path $driver "scripts\$script") `
        -Destination (Join-Path $stage 'scripts')
}
Copy-Item -LiteralPath @(
    (Join-Path $root 'README.md'),
    (Join-Path $root 'CHANGELOG.md'),
    (Join-Path $root 'LICENSE'),
    (Join-Path $root 'SECURITY.md')
) -Destination $stage
Copy-Item -LiteralPath @(
    (Join-Path $root 'docs\MIGRATION.md'),
    (Join-Path $root 'docs\SETUP.md'),
    (Join-Path $root 'docs\FFB-QUALIFICATION.md'),
    (Join-Path $root 'docs\ARCHITECTURE.md'),
    (Join-Path $root 'docs\PERFORMANCE.md')
) -Destination (Join-Path $stage 'docs')

$manifestFiles = Get-ChildItem -LiteralPath $stage -File -Recurse |
    Sort-Object FullName |
    ForEach-Object {
        [ordered]@{
            path = [IO.Path]::GetRelativePath($stage, $_.FullName)
            sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
        }
    }
$setupFiles = foreach ($name in 'Maintenance.ps1', 'Recovery.ps1') {
    [ordered]@{
        path = $name
        sha256 = (Get-FileHash -LiteralPath (Join-Path $driver "setup\$name") -Algorithm SHA256).Hash
    }
}
$manifest = [ordered]@{
    setupFiles = @($setupFiles)
    schemaVersion = 1
    version = $Version
    createdAtUtc = [DateTime]::UtcNow.ToString('o')
    files = @($manifestFiles)
}
[IO.File]::WriteAllText(
    (Join-Path $stage 'release-manifest.json'),
    ($manifest | ConvertTo-Json -Depth 5),
    [Text.UTF8Encoding]::new($false))

# Development installer is built separately and never added to the runtime ZIP.
if ($BuildSetup) {
    $out = Join-Path $artifacts "setup-v$Version"
    Invoke-Checked dotnet @('publish', (Join-Path $driver 'setup\DfgtSetup.csproj'),
        '-c', 'Release', '-p:PublishSingleFile=true', "-p:PayloadRoot=$stage", '-o', $out)
    $setup = Join-Path $out 'DfgtSetup.exe'
    foreach ($mode in '--self-test', '--verify') {
        $test = Start-Process -FilePath $setup -ArgumentList $mode -WindowStyle Hidden -Wait -PassThru
        if ($test.ExitCode -ne 0) { throw "Setup validation failed: $mode" }
    }
    $digest = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
    [IO.File]::WriteAllText("$setup.sha256", "$digest  DfgtSetup.exe", [Text.UTF8Encoding]::new($false))
}

Compress-Archive -LiteralPath $stage -DestinationPath $zip `
    -CompressionLevel Optimal
$hash = Get-FileHash -LiteralPath $zip -Algorithm SHA256
[IO.File]::WriteAllText(
    $checksum,
    "$($hash.Hash.ToLowerInvariant())  $([IO.Path]::GetFileName($zip))`n",
    [Text.UTF8Encoding]::new($false))

& (Join-Path $PSScriptRoot 'Test-ReleaseArchive.ps1') -Archive $zip -Stage $stage

[pscustomobject]@{
    version = $Version
    package = $zip
    checksum = $checksum
    sha256 = $hash.Hash
} | ConvertTo-Json
