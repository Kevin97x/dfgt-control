[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\scripts\LegacyRegistryScope.ps1')
. (Join-Path $PSScriptRoot '..\scripts\LegacyRegistryRehearsal.ps1')
$root = (Get-LegacyRegistryRoots)['dfgt-oem.reg']
$text = @"
Windows Registry Editor Version 5.00

[$root]
"Fixture"="Synthetic"

[$root\Axes]

[$root\Axes\1]
@="Combined pedals"

[$root\Axes\2]
@="Accelerator"

[$root\OEMForceFeedback]
"Attributes"=hex:01,02,03

[$root\OEMForceFeedback\Effects]

[$root\OEMForceFeedback\Effects\Fixture]
@="Synthetic effect"
"Attributes"=hex:00,ff
"@
$model = ConvertTo-LegacyRegistryModel -Text $text -ExpectedRoot $root
$result = Invoke-LegacyRegistryRehearsal -MachineModel $model -UserModel $model
if (-not $result.rehearsalPassed -or -not $result.scratchRegistryRemoved -or $result.productionRegistryChanged -or $result.restoreAuthorized -or $result.results.Count -ne 2) {
    throw 'FAILED: Isolated rehearsal result'
}
foreach ($row in $result.results) {
    if (-not $row.exactMatchAfterRestore -or $row.restoredKeys -ne 7 -or $row.restoredValues -ne 6 -or
        $row.simulatedMissingKeys -ne 3 -or $row.simulatedMissingValues -ne 3 -or $row.simulatedChangedLabels -ne 1) {
        throw 'FAILED: Isolated rehearsal counts'
    }
}
$errorText = ''
try { Assert-LegacyRehearsalPath 'Software\Unrelated' } catch { $errorText = $_.Exception.Message }
if ($errorText -notmatch 'outside the isolated') { throw 'FAILED: Reject arbitrary path' }
Write-Host 'Legacy registry rehearsal tests passed: 2'
