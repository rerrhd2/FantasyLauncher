<#
.SYNOPSIS
Checks the pinned authlib-injector bootstrap on explicitly provided Java runtimes.
.DESCRIPTION
No Minecraft, account login, credentials or user launcher directory is used.
The agent fetches only public Ely.by metadata. Requires a new output directory.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$AgentJar,
    [Parameter(Mandatory = $true)][string[]]$JavaExecutables,
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [ValidateRange(10, 120)][int]$TimeoutSeconds = 45
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$AgentJar = [IO.Path]::GetFullPath($AgentJar)
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
$expected = '9c7f4343e6c82034958ffb48c14a2cb0c85928be7283103ce17da00c6d5a7b10'
if (!(Test-Path -LiteralPath $AgentJar -PathType Leaf) -or (Get-FileHash -LiteralPath $AgentJar -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expected) {
    throw 'Agent must be the official pinned authlib-injector 1.2.8 JAR with the expected SHA-256.'
}
if (Test-Path -LiteralPath $OutputDirectory) { throw 'Refusing to reuse an existing output directory.' }
foreach ($java in $JavaExecutables) {
    if (!(Test-Path -LiteralPath $java -PathType Leaf)) { throw "Java executable not found: $java" }
}
[void][IO.Directory]::CreateDirectory($OutputDirectory)
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'fantasy-test-disposable.txt'), 'Ely.by Java agent bootstrap only; no Minecraft or account login.')
$agentDirectory = Join-Path $OutputDirectory 'agent path with spaces'
[void][IO.Directory]::CreateDirectory($agentDirectory)
$agent = Join-Path $agentDirectory 'authlib-injector-1.2.8.jar'
Copy-Item -LiteralPath $AgentJar -Destination $agent
$results = @()
$number = 0
foreach ($java in $JavaExecutables) {
    $number++
    $java = [IO.Path]::GetFullPath($java)
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = $java
    $start.Arguments = '"-javaagent:' + $agent + '=https://account.ely.by/api/authlib-injector" -version'
    $start.WorkingDirectory = $OutputDirectory
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    foreach ($key in @('JAVA_TOOL_OPTIONS', 'JDK_JAVA_OPTIONS', '_JAVA_OPTIONS', 'CLASSPATH', 'JAVA_HOME', 'JDK_HOME', 'JRE_HOME')) {
        if ($start.EnvironmentVariables.ContainsKey($key)) { $start.EnvironmentVariables.Remove($key) }
    }
    $process = New-Object Diagnostics.Process
    $process.StartInfo = $start
    [void]$process.Start()
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $timedOut = !$process.WaitForExit($TimeoutSeconds * 1000)
    if ($timedOut) { $process.Kill() }
    $process.WaitForExit()
    $log = $stdout.GetAwaiter().GetResult() + "`r`n" + $stderr.GetAwaiter().GetResult()
    $logPath = Join-Path $OutputDirectory ("java-$number.log")
    [IO.File]::WriteAllText($logPath, $log, (New-Object Text.UTF8Encoding($false)))
    $passed = !$timedOut -and $process.ExitCode -eq 0 -and $log.Contains('[authlib-injector]') -and $log.Contains('Version: 1.2.8')
    $results += [pscustomobject]@{ java = $java; exit_code = $process.ExitCode; timed_out = $timedOut; passed = $passed; log = $logPath }
    $process.Dispose()
}
$report = [ordered]@{
    scope = 'JVM bootstrap with pinned agent and public Ely.by metadata; NOT a Minecraft or account login test'
    sha256 = $expected
    completed_utc = [DateTime]::UtcNow.ToString('o')
    checks = @($results)
}
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'report.json'), ($report | ConvertTo-Json -Depth 6), (New-Object Text.UTF8Encoding($false)))
$results | Select-Object java, exit_code, timed_out, passed | Format-Table -AutoSize
Write-Output "Evidence: $OutputDirectory"
if (@($results | Where-Object { !$_.passed }).Count) { exit 1 }
