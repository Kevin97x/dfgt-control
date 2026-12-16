[CmdletBinding()]
param(
    [string]$BackupRoot = (Join-Path $env:ProgramData 'DfgtControl\legacy-backups')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run the backup from an elevated PowerShell process.'
}

$presentIds = @(Get-PnpDevice -PresentOnly -ErrorAction Stop | Select-Object -ExpandProperty InstanceId)
$dfgtDrivers = @(
    Get-CimInstance Win32_PnPSignedDriver -ErrorAction Stop |
        Where-Object {
            $_.DeviceID -match '^(USB|HID)\\VID_046D&PID_C29A\\' -and
            $_.DeviceID -in $presentIds -and
            $_.InfName -match '^oem[0-9]+\.inf$'
        }
)
if (-not $dfgtDrivers) {
    throw 'No connected DFGT using a third-party OEM package was found.'
}
if ($dfgtDrivers | Where-Object {
        $_.DriverProviderName -notmatch 'Logitech'
    }) {
    throw 'A DFGT OEM package is not identified as Logitech; refusing backup.'
}
$packageNames = @($dfgtDrivers.InfName | Sort-Object -Unique)

$timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$backup = Join-Path $BackupRoot ($timestamp + '-' + [guid]::NewGuid().ToString('N'))
$packages = Join-Path $backup 'driver-packages'
$registry = Join-Path $backup 'registry'
New-Item -ItemType Directory -Path $packages, $registry -Force | Out-Null

$packageEvidence = @()
foreach ($packageName in $packageNames) {
    $infPath = Join-Path $env:windir "INF\$packageName"
    if (-not (Test-Path -LiteralPath $infPath -PathType Leaf)) {
        throw "Bound package INF is missing: $infPath"
    }
    $infText = Get-Content -LiteralPath $infPath -Raw
    if ($infText -notmatch '(?i)VID_046D&PID_C29A') {
        throw "$packageName does not declare VID_046D&PID_C29A."
    }

    $destination = Join-Path $packages $packageName
    New-Item -ItemType Directory -Path $destination -Force | Out-Null
    & pnputil.exe /export-driver $packageName $destination | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "Could not export driver package $packageName."
    }
    $resolvedDestination = [IO.Path]::GetFullPath($destination).TrimEnd('\')
    $exportedFiles = @(Get-ChildItem -LiteralPath $destination -File -Recurse -Force)
    if (-not ($exportedFiles | Where-Object Extension -eq '.inf')) {
        throw "Exported package $packageName contains no INF file."
    }
    $fileEvidence = @(
        foreach ($file in $exportedFiles) {
            $resolvedFile = [IO.Path]::GetFullPath($file.FullName)
            if (-not $resolvedFile.StartsWith(
                    "$resolvedDestination\",
                    [StringComparison]::OrdinalIgnoreCase)) {
                throw "Exported file escaped its package directory."
            }
            [ordered]@{
                relativePath = [IO.Path]::GetRelativePath(
                    $resolvedDestination,
                    $resolvedFile)
                length = $file.Length
                sha256 = (Get-FileHash $resolvedFile -Algorithm SHA256).Hash
            }
        }
    )
    $boundToPackage = @(
        Get-CimInstance Win32_PnPSignedDriver -ErrorAction Stop |
            Where-Object InfName -eq $packageName |
            Select-Object DeviceName, DeviceID, InfName, DriverVersion,
                DriverProviderName
    )
    $packageEvidence += [ordered]@{
        publishedName = $packageName
        infSha256 = (Get-FileHash $infPath -Algorithm SHA256).Hash
        devices = $boundToPackage
        files = $fileEvidence
    }
}

$registryExports = @(
    @{
        Key = 'HKLM\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
        File = 'dfgt-oem.reg'
    },
    @{
        Key = 'HKCU\SYSTEM\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_C29A'
        File = 'dfgt-oem-user.reg'
    },
    @{
        Key = 'HKLM\SOFTWARE\Classes\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
        File = 'logitech-ffb-com-x64.reg'
    },
    @{
        Key = 'HKLM\SOFTWARE\Classes\WOW6432Node\CLSID\{8D533A4E-7A5F-11D3-8297-0050DA1A72D3}'
        File = 'logitech-ffb-com-x86.reg'
    }
)
$registryEvidence = @(
    foreach ($item in $registryExports) {
        $providerPath = 'Registry::' + ($item.Key -replace '^HKLM\\', 'HKEY_LOCAL_MACHINE\' -replace '^HKCU\\', 'HKEY_CURRENT_USER\')
        $exists = Test-Path -LiteralPath $providerPath -ErrorAction Stop
        if ($exists) {
            $exportPath = Join-Path $registry $item.File
            & reg.exe export $item.Key $exportPath /y | Out-Null
            if ($LASTEXITCODE -ne 0) {
                throw "Could not export registry key $($item.Key)."
            }
            [ordered]@{
                key = $item.Key
                file = $item.File
                status = 'exported'
                length = (Get-Item -LiteralPath $exportPath).Length
                sha256 = (Get-FileHash -LiteralPath $exportPath -Algorithm SHA256).Hash
            }
        }
        else {
            [ordered]@{ key = $item.Key; file = $item.File; status = 'absent'; length = 0; sha256 = $null }
        }
    }
)

$snapshot = [ordered]@{
    schemaVersion = 2
    backupEvidenceVersion = 1
    windowsBuild = [string](Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).BuildNumber
    registryEvidence = $registryEvidence
    capturedAt = (Get-Date).ToString('o')
    computer = $env:COMPUTERNAME
    account = $identity.Name
    backupDirectory = $backup
    dfgtHardwareId = 'VID_046D&PID_C29A'
    dfgtPackages = $packageNames
    packageEvidence = $packageEvidence
    dfgtDevices = @($dfgtDrivers | Select-Object DeviceName, DeviceID,
        InfName, DriverVersion, DriverProviderName)
}
[IO.File]::WriteAllText(
    (Join-Path $backup 'snapshot.json'),
    ($snapshot | ConvertTo-Json -Depth 8),
    [Text.UTF8Encoding]::new($false))

# A failed verification leaves the export on disk but refuses to report success.
& (Join-Path $PSScriptRoot 'Test-LegacyBackup.ps1') -BackupDirectory $backup | Out-Null
$snapshot | ConvertTo-Json -Depth 8
