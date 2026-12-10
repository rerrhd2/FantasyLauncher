[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Samples,
    [string]$ProjectRoot,
    [ValidateRange(30, 300)][int]$TimeoutSeconds = 150
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$ProjectRoot) { $ProjectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..')) }
$build = Join-Path $ProjectRoot 'build-fantasy'
$exe = Join-Path $build 'FantasyIconSmoke.exe'
if (!(Test-Path -LiteralPath $exe)) { throw 'Build FantasyIconSmoke first.' }
$qt = if ($env:FANTASY_QT_DIR) { $env:FANTASY_QT_DIR } else { 'C:\Qt\6.8.3\msvc2022_64' }
$run = Join-Path $ProjectRoot ('fantasy-icon-tests\run-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ') + '-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
$data = Join-Path $run 'data'
[void][IO.Directory]::CreateDirectory($data)
[IO.File]::WriteAllText((Join-Path $data 'fantasy-test-disposable.txt'), 'Disposable icon test data only')
$config = "[General]`r`nLanguage=en_US`r`nCheckForUpdates=false`r`nIgnoreJavaWizard=true`r`nUserAskedAboutAutomaticJavaDownload=true`r`n"
[IO.File]::WriteAllText((Join-Path $data 'prismlauncher.cfg'), $config)
$reportPath = Join-Path $run 'report.json'
$start = New-Object Diagnostics.ProcessStartInfo
$start.FileName = $exe
$start.Arguments = '--dir "' + $data + '"'
$start.WorkingDirectory = $build
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
$start.RedirectStandardOutput = $true
$start.RedirectStandardError = $true
$start.EnvironmentVariables['FANTASY_ICON_SMOKE_DATA'] = $data
$start.EnvironmentVariables['FANTASY_ICON_SMOKE_REPORT'] = $reportPath
$start.EnvironmentVariables['FANTASY_ICON_SMOKE_SAMPLES'] = [IO.Path]::GetFullPath($Samples)
$start.EnvironmentVariables['QT_QPA_PLATFORM'] = 'offscreen'
$start.EnvironmentVariables['QT_PLUGIN_PATH'] = Join-Path $qt 'plugins'
$start.EnvironmentVariables['PATH'] = (Join-Path $qt 'bin') + ';' + $build + ';' + (Join-Path $env:SystemRoot 'System32')
$process = New-Object Diagnostics.Process
$process.StartInfo = $start
try {
    [void]$process.Start()
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $timedOut = !$process.WaitForExit($TimeoutSeconds * 1000)
    if ($timedOut) { $process.Kill() }
    $process.WaitForExit()
    $log = "OUT:`r`n" + $stdout.GetAwaiter().GetResult() + "`r`nERR:`r`n" + $stderr.GetAwaiter().GetResult()
    [IO.File]::WriteAllText((Join-Path $run 'process.log'), $log, (New-Object Text.UTF8Encoding($false)))
    Write-Output "Evidence: $run"
    Write-Output "Exit: $($process.ExitCode); timed out: $timedOut"
    if ($timedOut -or $process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $reportPath)) { exit 1 }
    $report = Get-Content -Raw -LiteralPath $reportPath | ConvertFrom-Json
    $failed = @($report.checks | Where-Object { !$_.passed })
    Write-Output "Checks: $(@($report.checks).Count); failures: $($failed.Count)"
    if (!$report.passed -or $failed.Count) { $failed | Format-Table -AutoSize; exit 1 }
} finally {
    if ($process -and !$process.HasExited) { $process.Kill(); $process.WaitForExit() }
}
