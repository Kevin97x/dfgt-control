[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\LegacyBusDiagnostics.ps1')
$script:passed = 0

function New-Fixture {
    [pscustomobject]@{
        schemaVersion = 1
        readOnly = $true
        removalAuthorized = $false
        packages = @(
            [pscustomobject]@{
                publishedName = 'oem32.inf'; role = 'wheel-candidate'; removalAuthorized = $false
                bindings = @(
                    [pscustomobject]@{ id = 'USB\VID_046D&PID_C29A\TEST'; provider = 'Logitech'; present = $true }
                    [pscustomobject]@{ id = 'HID\VID_046D&PID_C29A\TEST'; provider = 'Logitech'; present = $true }
                    [pscustomobject]@{ id = 'USB\VID_046D&PID_C08B\MOUSE'; provider = 'Logitech'; present = $true }
                )
            }
            [pscustomobject]@{
                publishedName = 'oem40.inf'; role = 'legacy-bus-candidate'; removalAuthorized = $false
                bindings = @([pscustomobject]@{ id = 'ROOT\SYSTEM\0004'; provider = 'Logitech'; present = $true })
            }
            [pscustomobject]@{
                publishedName = 'oem25.inf'; role = 'unrelated-root-package'; removalAuthorized = $false
                bindings = @([pscustomobject]@{ id = 'ROOT\SYSTEM\0005'; provider = 'Logitech'; present = $true })
            }
        )
    }
}
function Assert-True {
    param([bool]$Condition, [string]$Name)
    if (-not $Condition) { throw "FAILED: $Name" }
    $script:passed++
    Write-Host "PASS: $Name"
}
$fixture = New-Fixture
$r = @(Get-LegacyDiagnosticTargets -Inventory $fixture)
Assert-True ($r.Count -eq 3) 'Select only wheel interfaces and legacy bus'
Assert-True (@($r | Where-Object package -eq 'oem25.inf').Count -eq 0) 'Exclude G HUB root bus'
Assert-True (@($r | Where-Object id -match 'C08B').Count -eq 0) 'Exclude mouse even in shared package'

$fixture = New-Fixture
$fixture.packages[1].bindings[0].present = $false
$r = @(Get-LegacyDiagnosticTargets -Inventory $fixture)
Assert-True (@($r | Where-Object { $_.role -eq 'legacy-bus-candidate' -and -not $_.present }).Count -eq 1) 'Keep disconnected bus evidence'

$fixture = New-Fixture
$fixture.packages[1].bindings += $fixture.packages[1].bindings[0]
$r = @(Get-LegacyDiagnosticTargets -Inventory $fixture)
Assert-True ($r.Count -eq 3) 'Deduplicate device IDs'

$fixture = New-Fixture
$fixture.packages[1].bindings[0].provider = 'Other'
$r = @(Get-LegacyDiagnosticTargets -Inventory $fixture)
Assert-True ($r.Count -eq 2) 'Exclude unexpected provider'

$fixture = New-Fixture
$fixture.packages[1].role = 'ambiguous'
$r = @(Get-LegacyDiagnosticTargets -Inventory $fixture)
Assert-True ($r.Count -eq 2) 'Do not select ambiguous package'

$fixture = New-Fixture
$fixture.removalAuthorized = $true
$refused = $false
try { Get-LegacyDiagnosticTargets -Inventory $fixture | Out-Null }
catch { if ($_.Exception.Message -notmatch 'authorization state') { throw }; $refused = $true }
Assert-True $refused 'Refuse unexpected authorization state'

$fixture = New-Fixture
$fixture.packages[1].publishedName = 'invalid.inf'
$refused = $false
try { Get-LegacyDiagnosticTargets -Inventory $fixture | Out-Null }
catch { if ($_.Exception.Message -notmatch 'Unexpected candidate') { throw }; $refused = $true }
Assert-True $refused 'Refuse invalid OEM package name'

# Exercise the native wrapper without touching Windows device or service state.
$cmd = Join-Path $env:SystemRoot 'System32\cmd.exe'
$r = Invoke-LegacyDiagnosticCommand -File $cmd -Arguments @('/d','/c','echo fixture')
Assert-True ($r.exitCode -eq 0 -and ($r.output -join ' ') -match 'fixture') 'Preserve successful native output'
$r = Invoke-LegacyDiagnosticCommand -File $cmd -Arguments @('/d','/c','exit 7')
Assert-True ($r.exitCode -eq 7) 'Preserve nonzero diagnostic exit code'
Write-Host "Legacy bus diagnostics tests passed: $script:passed"
