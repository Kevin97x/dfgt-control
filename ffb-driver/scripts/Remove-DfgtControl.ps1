# Windows Installed Apps entry point. Never run maintenance from a download folder.
param([string]$OwnerSid, [switch]$CheckOnly)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$system = [Environment]::SystemDirectory
$env:PSModulePath = Join-Path $system 'WindowsPowerShell\v1.0\Modules'
$env:Path = $system + ';' + (Split-Path $system)
$env:ProgramFiles = [Environment]::GetFolderPath('ProgramFiles')
Add-Type -AssemblyName PresentationFramework
$title = 'Remove DFGT Control'
$mutex = $null
$log = $null
$job = $null
try {
    $root = Join-Path $env:ProgramFiles 'DfgtControl'
    if (![Environment]::Is64BitProcess -or $PSCommandPath -ne (Join-Path $root 'maintenance\Remove-DfgtControl.ps1')) {
        throw 'Use the installed 64-bit DFGT Control uninstaller.'
    }
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $admin = ([Security.Principal.WindowsPrincipal]::new($identity)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    if (!$admin -and !$OwnerSid -and !$CheckOnly) {
        $arguments = '-NoProfile -STA -WindowStyle Hidden -ExecutionPolicy RemoteSigned -File "{0}" -OwnerSid {1}' -f $PSCommandPath,$identity.User.Value
        $child = Start-Process -FilePath (Join-Path $system 'WindowsPowerShell\v1.0\powershell.exe') -ArgumentList $arguments -Verb RunAs -WorkingDirectory $system -PassThru -Wait
        exit $child.ExitCode
    }
    if (!$admin -or ($OwnerSid -and $OwnerSid -ne $identity.User.Value)) {
        throw 'Approve maintenance using the original installation account.'
    }
    $created = $false
    $mutex = [Threading.Mutex]::new($false, 'Global\DfgtControlSetup', [ref]$created)
    if (!$created) { throw 'Another setup is running.' }
    Set-Location -LiteralPath $system
    . (Join-Path $PSScriptRoot 'UninstallOwnership.ps1')
    $manifest = Get-Content -LiteralPath (Join-Path $root 'install-manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
    $null = Get-VerifiedDfgtOwnedFiles $root $manifest $identity.Name
    Assert-DfgtAppRegistration $root $true
    $job = [PowerShell]::Create()
    $null = $job.AddCommand((Join-Path $PSScriptRoot 'Uninstall-DfgtFfb.ps1')).AddParameter('Confirm',$false)
    if ($CheckOnly) {
        $null = $job.AddParameter('WhatIf',$true)
        $preview = $job.Invoke()
        if ($job.HadErrors -or !$preview.Count -or (($preview -join '') | ConvertFrom-Json).removed) {
            throw "Removal preview failed: $($job.Streams.Error)"
        }
        return
    }
    $message = "Remove DFGT Control $($manifest.version)? Profiles and backups will be kept. Confirm USB and motor power are disconnected and games, editor, agent and broker are closed."
    if ([Windows.MessageBox]::Show($message,$title,'YesNo','Warning','No') -ne 'Yes') { exit 2 }
    $path = Join-Path $env:ProgramFiles ('DfgtSetup-' + [guid]::NewGuid().ToString('N') + '.log')
    $log = [IO.StreamWriter]::new([IO.File]::Open($path,'CreateNew','Write','Read'))
    $log.AutoFlush = $true
    $log.WriteLine("$(Get-Date -Format o) Installed Apps removal")
    $window = [Windows.Window]::new()
    $window.Title = 'Checking and removing DFGT Control...'
    $window.WindowStartupLocation = 'CenterScreen'
    $window.ResizeMode = 'NoResize'
    $window.Width = 430
    $window.Height = 100
    $bar = [Windows.Controls.ProgressBar]::new()
    $bar.Margin = '20'
    $bar.IsIndeterminate = $true
    $window.Content = $bar
    $timer = [Windows.Threading.DispatcherTimer]::new()
    $timer.Interval = [TimeSpan]::FromMilliseconds(150)
    $timer.add_Tick({ if ($pending.IsCompleted) { $timer.Stop(); $window.Close() } })
    $window.add_Closing({ param($sender,$eventArgs) $eventArgs.Cancel = !$pending.IsCompleted })
    $pending = $job.BeginInvoke()
    $timer.Start()
    $null = $window.ShowDialog()
    $result = $job.EndInvoke($pending)
    foreach ($warning in $job.Streams.Warning) { $log.WriteLine($warning.ToString()) }
    if ($job.HadErrors) { throw ($job.Streams.Error -join [Environment]::NewLine) }
    if (!(($result -join '') | ConvertFrom-Json).removed) { throw 'Removal was not confirmed.' }
    $log.WriteLine('Removal completed.')
    $null = [Windows.MessageBox]::Show("DFGT Control removed. Profiles and backups retained. Log: $path",$title)
}
catch {
    if ($CheckOnly) { throw }
    $reason = $_.Exception.Message
    if ($log) { $log.WriteLine($reason); $reason += " Log: $path" }
    $null = [Windows.MessageBox]::Show($reason,$title,'OK','Error')
    exit 1
}
finally {
    if ($job) { $job.Dispose() }
    if ($log) { $log.Dispose() }
    if ($mutex) { $mutex.Dispose() }
}
