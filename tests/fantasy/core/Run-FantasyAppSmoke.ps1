<#
.SYNOPSIS
Runs the real Qt/C++ Fantasy Application against fresh, disposable user data.
.DESCRIPTION
Creates a new marked test directory, invokes only the existing Release build,
and saves logs/screenshots/reports under fantasy-app-tests. Never accesses the
current user's Prism configuration, accounts, instance directory, or Java cache.
#>
[CmdletBinding()]
param(
    [string]$ProjectRoot,
    [string]$BuildDirectory,
    [string]$QtRoot,
    [ValidateRange(30, 900)][int]$TimeoutSeconds = 180
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$ProjectRoot) { $ProjectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..')) }
if (!$BuildDirectory) { $BuildDirectory = Join-Path $ProjectRoot 'build-fantasy' }
$ProjectRoot = [IO.Path]::GetFullPath($ProjectRoot)
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
$cache = [IO.File]::ReadAllText((Join-Path $BuildDirectory 'CMakeCache.txt'))
if (!$QtRoot) {
    $qt = [regex]::Match($cache, '(?m)^Qt6_DIR:PATH=([^\r\n]+)')
    if (!$qt.Success) { throw 'Qt6_DIR is missing in the existing Release CMake cache.' }
    $QtRoot = [IO.Path]::GetFullPath((Join-Path $qt.Groups[1].Value '..\..\..'))
}
$exe = Join-Path $BuildDirectory 'FantasyAppSmoke.exe'
if (!(Test-Path -LiteralPath $exe)) { throw "Build the Release target FantasyAppSmoke first: $exe" }
$testRoot = Join-Path $ProjectRoot 'fantasy-app-tests'
[void][IO.Directory]::CreateDirectory($testRoot)
$run = Join-Path $testRoot ('run-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ') + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
$data = Join-Path $run 'data'
[void][IO.Directory]::CreateDirectory($data)
$marker = Join-Path $data 'fantasy-test-disposable.txt'
[IO.File]::WriteAllText($marker, "Disposable test data only`r`n", (New-Object Text.UTF8Encoding($false)))
$config = @'
[General]
Language=en_US
ApplicationTheme=dark
IconTheme=flat_white
PastebinURL=
AutomaticJavaDownload=true
AutomaticJavaSwitch=true
UserAskedAboutAutomaticJavaDownload=true
IgnoreJavaWizard=true
CheckForUpdates=false
'@
[IO.File]::WriteAllText((Join-Path $data 'prismlauncher.cfg'), $config, (New-Object Text.UTF8Encoding($false)))
[IO.File]::WriteAllText((Join-Path $data 'fantasylauncher.cfg'), $config, (New-Object Text.UTF8Encoding($false)))
if ((@(Get-ChildItem -LiteralPath $data -Force)).Count -ne 3) { throw 'Disposable data directory contains unexpected files.' }
$reportPath = Join-Path $run 'report.json'
$logPath = Join-Path $run 'process.log'
$start = New-Object Diagnostics.ProcessStartInfo
$start.FileName = $exe
$start.Arguments = '--dir "' + $data + '"'
$start.WorkingDirectory = $BuildDirectory
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
$start.RedirectStandardOutput = $true
$start.RedirectStandardError = $true
$start.EnvironmentVariables['FANTASY_APP_SMOKE_REPORT'] = $reportPath
$start.EnvironmentVariables['FANTASY_APP_SMOKE_DATA'] = $data
$start.EnvironmentVariables['QT_QPA_PLATFORM'] = 'offscreen'
$start.EnvironmentVariables['QT_PLUGIN_PATH'] = Join-Path $QtRoot 'plugins'
$start.EnvironmentVariables['QT_QPA_PLATFORM_PLUGIN_PATH'] = Join-Path $QtRoot 'plugins\platforms'
$start.EnvironmentVariables['PATH'] = (Join-Path $QtRoot 'bin') + ';' + (Join-Path $BuildDirectory 'vcpkg_installed\x64-windows\bin') + ';' +
    $BuildDirectory + ';' + (Join-Path $env:SystemRoot 'System32') + ';' + $env:SystemRoot
foreach ($key in @('JAVA_TOOL_OPTIONS', 'JDK_JAVA_OPTIONS', '_JAVA_OPTIONS', 'CLASSPATH', 'JAVA_HOME', 'JDK_HOME', 'JRE_HOME')) {
    if ($start.EnvironmentVariables.ContainsKey($key)) { $start.EnvironmentVariables.Remove($key) }
}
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
    [IO.File]::WriteAllText($logPath, $log, (New-Object Text.UTF8Encoding($false)))
    $report = if (Test-Path -LiteralPath $reportPath) { Get-Content -Raw -LiteralPath $reportPath | ConvertFrom-Json } else { $null }
    # Wrap the whole conditional so an absent report remains an empty array,
    # not $null (which has no Count property under StrictMode).
    $checks = @(if ($report) { $report.checks })
    $failedChecks = @($checks | Where-Object { !$_.passed })
    $result = [ordered]@{
        exe = $exe; data = $data; disposable_marker = $marker; exit_code = $process.ExitCode
        timed_out = $timedOut; completed_utc = [DateTime]::UtcNow.ToString('o')
        no_minecraft_launch = $true; no_user_accounts_or_instances_accessed = $true
        check_count = $checks.Count; failed_checks = $failedChecks; report = $reportPath; log = $logPath
    }
    $resultPath = Join-Path $run 'runner-result.json'
    [IO.File]::WriteAllText($resultPath, ($result | ConvertTo-Json -Depth 20), (New-Object Text.UTF8Encoding($false)))
    Write-Host "Evidence: $run"
    Write-Host "Exit: $($process.ExitCode); timed out: $timedOut; checks: $($checks.Count); failed: $($failedChecks.Count)"
    if ($process.ExitCode -ne 0 -or $timedOut -or !$report -or !$report.passed -or $failedChecks.Count) { exit 1 }
    exit 0
} catch {
    [IO.File]::WriteAllText((Join-Path $run 'runner-error.txt'), ($_ | Out-String), (New-Object Text.UTF8Encoding($false)))
    throw
} finally {
    if ($process -and !$process.HasExited) { $process.Kill(); $process.WaitForExit() }
}
