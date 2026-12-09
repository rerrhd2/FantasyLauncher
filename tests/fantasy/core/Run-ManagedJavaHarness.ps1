<#
Build: .\tests\fantasy\core\Build-ManagedJavaHarness.cmd
Relink after an external Launcher_logic.lib rebuild: same command, optionally -RelinkOnly.
Run: powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tests\fantasy\core\Run-ManagedJavaHarness.ps1
Pinned rerun: add -ManifestPath <previous-run>\manifest.json.
Archives are fetched ONLY by the production Java::ArchiveDownloadTask, never by this script.
Every run creates a new empty data directory and its own executable/jars copy.
Exit: 0=PASS, 1=test failure, 2=Application/isolation failure, 3=manifest failure,
64=unsafe harness invocation, 70=runner/build failure, 124=overall timeout.
#>
[CmdletBinding()]
param(
    [switch]$BuildOnly,
    [switch]$RelinkOnly,
    [string]$ProjectRoot,
    [string]$BuildDirectory,
    [string]$OutputDirectory = (Join-Path $env:LOCALAPPDATA 'Temp\opencode\fantasy-managed-java-core-v2'),
    [string]$ManifestPath,
    [string]$QtRoot,
    [ValidateRange(1, 86400)][int]$TimeoutSeconds = 1500
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$utf8 = New-Object Text.UTF8Encoding($false)
function Write-Utf8([string]$Path, [string]$Text) { [IO.File]::WriteAllText($Path, $Text, $utf8) }
function Write-Json([string]$Path, $Value) { Write-Utf8 $Path ($Value | ConvertTo-Json -Depth 40) }
function Sha256([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
function Require($Condition, [string]$Message) { if (!$Condition) { throw $Message } }
function Ninja-Value([string]$Block, [string]$Key) {
    $match = [regex]::Match($Block, '(?m)^  ' + [regex]::Escape($Key) + ' = ([^\r\n]+)')
    Require $match.Success "Cannot find $Key in the existing Ninja rule."
    $match.Groups[1].Value.Trim()
}

$run = $null
try {
    if (!$ProjectRoot) { $ProjectRoot = Join-Path $PSScriptRoot '..\..\..' }
    $ProjectRoot = [IO.Path]::GetFullPath($ProjectRoot)
    if (!$BuildDirectory) { $BuildDirectory = Join-Path $ProjectRoot 'build-fantasy' }
    $BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
    $OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
    $source = Join-Path $PSScriptRoot 'ManagedJavaHarness.cpp'
    $logic = Join-Path $BuildDirectory 'launcher\Launcher_logic.lib'
    $realJar = Join-Path $BuildDirectory 'jars\JavaCheck.jar'
    $exe = Join-Path $OutputDirectory 'ManagedJavaHarness.exe'
    $buildProvenancePath = Join-Path $OutputDirectory 'build-provenance.json'
    $rebuild = '"' + (Join-Path $PSScriptRoot 'Build-ManagedJavaHarness.cmd') + '" -BuildDirectory "' + $BuildDirectory + '"'
    $cache = [IO.File]::ReadAllText((Join-Path $BuildDirectory 'CMakeCache.txt'))
    Require ($cache -match '(?m)^CMAKE_BUILD_TYPE:STRING=Release\r?$') 'An existing Release build is required.'
    if (!$QtRoot) {
        $qt = [regex]::Match($cache, '(?m)^Qt6_DIR:PATH=([^\r\n]+)')
        Require $qt.Success 'Cannot find Qt6_DIR in CMakeCache.txt.'
        $QtRoot = [IO.Path]::GetFullPath((Join-Path $qt.Groups[1].Value '..\..\..'))
    }
    Require (Test-Path -LiteralPath $logic -PathType Leaf) 'Build Launcher_logic.lib externally first; this script never builds it.'
    Require (Test-Path -LiteralPath $realJar -PathType Leaf) 'Missing build jars/JavaCheck.jar (no system-Java fallback is allowed).'

    if ($BuildOnly) {
        [void][IO.Directory]::CreateDirectory($OutputDirectory)
        $ninja = [IO.File]::ReadAllText((Join-Path $BuildDirectory 'build.ninja'))
        $compile = [regex]::Match($ninja, '(?m)^build .*LauncherTests\.dir\\Commandline_test\.cpp\.obj:[^\r\n]*\r?\n((?:  [^\r\n]*\r?\n)+)')
        $link = [regex]::Match($ninja, '(?m)^build LauncherTests\.exe:[^\r\n]*\r?\n((?:  [^\r\n]*\r?\n)+)')
        Require ($compile.Success -and $link.Success) 'Existing LauncherTests rules are required to reuse the exact flags/libraries.'
        $defines = Ninja-Value $compile.Groups[1].Value 'DEFINES'
        $defines = $defines -replace ' -Dmain=\S+', '' -replace ' -DQT_TESTCASE_(?:BUILDDIR|SOURCEDIR)=\S+', ''
        $compileRsp = Join-Path $OutputDirectory 'compile.rsp'
        $linkRsp = Join-Path $OutputDirectory 'link.rsp'
        $obj = Join-Path $OutputDirectory 'harness.obj'
        Write-Utf8 $compileRsp ('/nologo /c ' + $defines + ' ' + (Ninja-Value $compile.Groups[1].Value 'FLAGS') + ' ' +
            (Ninja-Value $compile.Groups[1].Value 'INCLUDES') + ' /Fo"' + $obj + '" "' + $source + '"' + "`r`n")
        Write-Utf8 $linkRsp ('/nologo ' + (Ninja-Value $link.Groups[1].Value 'LINK_FLAGS') + ' /OUT:"' + $exe + '" "' + $obj + '" ' +
            (Ninja-Value $link.Groups[1].Value 'LINK_LIBRARIES') + "`r`n")
        if ($RelinkOnly) {
            $old = Get-Content -Raw -LiteralPath $buildProvenancePath | ConvertFrom-Json
            Require ((Sha256 $source) -eq $old.source_sha256 -and (Test-Path -LiteralPath $obj)) 'Source changed: omit -RelinkOnly to compile again.'
        }
        $vcvars = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
        Require (Test-Path -LiteralPath $vcvars) "Cannot find $vcvars"
        $commands = @('@echo off', ('call "' + $vcvars + '"'), 'if errorlevel 1 exit /b %errorlevel%')
        if (!$RelinkOnly) { $commands += @(('cl.exe @"' + $compileRsp + '"'), 'if errorlevel 1 exit /b %errorlevel%') }
        $commands += @(('link.exe @"' + $linkRsp + '"'), 'exit /b %errorlevel%')
        $cmd = Join-Path $OutputDirectory 'build.cmd'
        Write-Utf8 $cmd (($commands -join "`r`n") + "`r`n")
        $logicHash = Sha256 $logic
        Push-Location $BuildDirectory
        try {
            & $env:ComSpec /d /c "`"$cmd`"" 2>&1 | Tee-Object -FilePath (Join-Path $OutputDirectory 'build.log')
            $buildExit = $LASTEXITCODE
        } finally { Pop-Location }
        Require ($buildExit -eq 0) "Harness compile/link failed: $buildExit; see $OutputDirectory\build.log"
        Require ((Sha256 $logic) -eq $logicHash) 'Launcher_logic.lib changed during linking. Repeat the harness build after the external build finishes.'
        $provenance = [ordered]@{
            completed_utc = [DateTime]::UtcNow.ToString('o'); build_exit_code = $buildExit
            build_directory = $BuildDirectory; qt_root = $QtRoot; source_sha256 = (Sha256 $source)
            launcher_logic_sha256 = $logicHash; exe_sha256 = (Sha256 $exe); checker_jar_sha256 = (Sha256 $realJar)
            compile_response = $compileRsp; link_response = $linkRsp; no_cmake_or_ninja_invoked = $true
        }
        Write-Json $buildProvenancePath $provenance
        Write-Host "Built harness ONLY: $exe"
        exit 0
    }
    Require (!$RelinkOnly) '-RelinkOnly requires -BuildOnly (or Build-ManagedJavaHarness.cmd).'
    Require (Test-Path -LiteralPath $buildProvenancePath) "Build the harness first: $rebuild"
    $buildProvenance = Get-Content -Raw -LiteralPath $buildProvenancePath | ConvertFrom-Json
    Require ((Sha256 $source) -eq $buildProvenance.source_sha256) "Harness source changed. Recompile/relink: $rebuild"
    Require ((Sha256 $logic) -eq $buildProvenance.launcher_logic_sha256) "Launcher_logic.lib changed. Relink: $rebuild -RelinkOnly"
    Require ((Sha256 $exe) -eq $buildProvenance.exe_sha256) 'Harness binary does not match build provenance.'
    Require ((Sha256 $realJar) -eq $buildProvenance.checker_jar_sha256) 'Original checker JAR changed since harness build.'

    $tests = Join-Path $ProjectRoot 'fantasy-managed-java-tests'
    if (!$ManifestPath) {
        $previousRun = (Get-Content -Raw -LiteralPath (Join-Path $tests 'latest-run.txt')).Trim()
        $ManifestPath = Join-Path $previousRun 'manifest.json'
    }
    $ManifestPath = [IO.Path]::GetFullPath($ManifestPath)
    $manifest = Get-Content -Raw -LiteralPath $ManifestPath | ConvertFrom-Json
    Require ((($manifest.runtimes.major | Sort-Object) -join ',') -eq '8,17,21') 'Manifest must contain exactly JRE 8/17/21.'
    $run = Join-Path $tests ('run-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ') + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 6))
    [void][IO.Directory]::CreateDirectory($run)
    Write-Host "Evidence: $run"
    $metadataDir = Split-Path -Parent $ManifestPath
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    foreach ($runtime in $manifest.runtimes) {
        $major = $runtime.major
        $url = [Uri]$runtime.package_url
        Require ($url.Scheme -eq 'https' -and $url.Host -eq 'github.com' -and
            $url.AbsolutePath.StartsWith("/adoptium/temurin$major-binaries/releases/download/") -and
            $url.AbsolutePath.EndsWith('.zip')) 'Manifest contains a non-official runtime URL.'
        Require ($runtime.sha256 -cmatch '^[0-9a-f]{64}$') 'Invalid SHA256 in manifest.'
        Require ($runtime.checksum_url -eq ($runtime.package_url + '.sha256.txt')) 'Unexpected official checksum URL.'
        $metadataPath = Join-Path $metadataDir "jre$major-official-api.json"
        $metadata = @(Get-Content -Raw -LiteralPath $metadataPath | ConvertFrom-Json)
        Require ($metadata.Count -eq 1) 'Expected one pinned official Adoptium asset.'
        $asset = $metadata[0]
        Require ($asset.binary.architecture -eq 'x64' -and $asset.binary.os -eq 'windows' -and $asset.binary.image_type -eq 'jre' -and
            $asset.version.major -eq $major -and $asset.binary.package.link -eq $runtime.package_url -and
            $asset.binary.package.checksum -eq $runtime.sha256 -and $asset.binary.package.size -eq $runtime.size) 'Official metadata disagrees with the pinned manifest.'
        Copy-Item -LiteralPath $metadataPath -Destination (Join-Path $run "jre$major-official-api.json")
        $checksumPath = Join-Path $run "jre$major-official-checksum.txt"
        # This small text request is NOT a runtime archive download.
        Invoke-WebRequest -UseBasicParsing -Uri $runtime.checksum_url -OutFile $checksumPath -TimeoutSec 60 -Headers @{'User-Agent' = 'Prism-Managed-Java-Harness'}
        $checksum = ((Get-Content -Raw -LiteralPath $checksumPath).Trim() -split '\s+')[0].ToLowerInvariant()
        Require ($checksum -eq $runtime.sha256) 'Fresh official checksum TXT disagrees with the pinned manifest.'
    }
    $manifestCopy = Join-Path $run 'manifest.json'
    Write-Json $manifestCopy ([ordered]@{prepared_utc = [DateTime]::UtcNow.ToString('o'); pinned_manifest_source = $ManifestPath; runtimes = $manifest.runtimes})
    $harnessDir = Join-Path $run 'harness'
    $jarDir = Join-Path $harnessDir 'jars'
    [void][IO.Directory]::CreateDirectory($jarDir)
    $childExe = Join-Path $harnessDir 'ManagedJavaHarness.exe'
    $childJar = Join-Path $jarDir 'JavaCheck.jar'
    Copy-Item -LiteralPath $exe -Destination $childExe
    Copy-Item -LiteralPath $realJar -Destination $childJar
    $data = Join-Path $run 'data'
    [void][IO.Directory]::CreateDirectory($data)
    Require (@(Get-ChildItem -LiteralPath $data -Force).Count -eq 0) 'Refusing a non-empty data directory.'
    $reportPath = Join-Path $run 'managed-java-report.json'
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = $childExe
    $start.Arguments = '--dir "' + $data + '"'
    $start.WorkingDirectory = $run
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $removed = @()
    foreach ($key in @('JAVA_TOOL_OPTIONS', 'JDK_JAVA_OPTIONS', '_JAVA_OPTIONS', 'CLASSPATH', 'JAVA_HOME', 'JDK_HOME', 'JRE_HOME')) {
        if ($start.EnvironmentVariables.ContainsKey($key)) { $removed += $key; $start.EnvironmentVariables.Remove($key) }
    }
    $start.EnvironmentVariables['PATH'] = (Join-Path $QtRoot 'bin') + ';' + (Join-Path $BuildDirectory 'vcpkg_installed\x64-windows\bin') + ';' +
        $BuildDirectory + ';' + (Join-Path $env:SystemRoot 'System32') + ';' + $env:SystemRoot
    $start.EnvironmentVariables['QT_PLUGIN_PATH'] = Join-Path $QtRoot 'plugins'
    $start.EnvironmentVariables['QT_QPA_PLATFORM_PLUGIN_PATH'] = Join-Path $QtRoot 'plugins\platforms'
    $start.EnvironmentVariables['QT_QPA_PLATFORM'] = 'offscreen'
    $start.EnvironmentVariables['FANTASY_MANAGED_JAVA_MANIFEST'] = $manifestCopy
    $start.EnvironmentVariables['FANTASY_MANAGED_JAVA_REPORT'] = $reportPath
    $start.EnvironmentVariables['FANTASY_MANAGED_JAVA_DATA_ROOT'] = $data
    $start.EnvironmentVariables['FANTASY_MANAGED_JAVA_CHECKER_JAR'] = $childJar
    $provenance = [ordered]@{
        command = @($childExe, '--dir', $data); manifest = $manifestCopy; started_utc = [DateTime]::UtcNow.ToString('o')
        removed_child_environment_keys = $removed; child_path = $start.EnvironmentVariables['PATH']; data_root_empty_before = $true
        network_archives_downloaded_by = 'Original Java::ArchiveDownloadTask ONLY; script fetches official checksum TXT, not archives.'
        production_files_modified = $false; global_environment_modified = $false; minecraft_launch_requested = $false
        source_sha256 = (Sha256 $source); launcher_logic_sha256 = $buildProvenance.launcher_logic_sha256
        exe_sha256 = (Sha256 $childExe); checker_jar_sha256 = (Sha256 $childJar); original_checker_jar = $realJar
    }
    Write-Json (Join-Path $run 'provenance.json') $provenance
    Copy-Item -LiteralPath $buildProvenancePath -Destination (Join-Path $run 'build-provenance.json')
    $process = New-Object Diagnostics.Process
    $process.StartInfo = $start
    [void]$process.Start()
    # Asynchronous stream drains avoid pipe deadlocks; WaitForExit blocks, never polls/sleeps.
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $timedOut = !$process.WaitForExit($TimeoutSeconds * 1000)
    if ($timedOut) { $process.Kill() }
    $process.WaitForExit()
    $exitCode = $process.ExitCode
    if ($timedOut) { $exitCode = 124 }
    Write-Utf8 (Join-Path $run 'harness-output.log') ($stdout.GetAwaiter().GetResult())
    Write-Utf8 (Join-Path $run 'harness-error.log') ($stderr.GetAwaiter().GetResult())
    $jarUnchanged = (Sha256 $realJar) -eq $provenance.checker_jar_sha256
    $copiedJarRestored = (Test-Path -LiteralPath $childJar) -and (Sha256 $childJar) -eq $provenance.checker_jar_sha256
    $summary = [ordered]@{harness_exit_code = $exitCode; timed_out = $timedOut; completed_utc = [DateTime]::UtcNow.ToString('o')
        original_checker_jar_unchanged = $jarUnchanged; copied_checker_jar_restored = $copiedJarRestored; report = $reportPath}
    Write-Json (Join-Path $run 'runner-result.json') $summary
    Write-Utf8 (Join-Path $tests 'latest-run.txt') $run
    Write-Host "Harness exit code: $exitCode"
    Write-Host "Report: $reportPath"
    Require ($jarUnchanged -and $copiedJarRestored) 'Checker JAR integrity/restoration check failed.'
    if (Test-Path -LiteralPath $reportPath) {
        $report = Get-Content -Raw -LiteralPath $reportPath | ConvertFrom-Json
        if ($report.PSObject.Properties['runtimes']) {
            foreach ($runtime in $report.runtimes) {
                Write-Host "JRE $($runtime.major): passed=$($runtime.passed), version=$($runtime.java_checker.version), vendor=$($runtime.java_checker.vendor), cache_before=$($runtime.cache_existed_before)"
            }
        }
        if ($report.PSObject.Properties['all_negative_tests_passed']) {
            Write-Host "All negatives: $($report.all_negative_tests_passed); missing JAR: $($report.missing_checker_jar_handled); overall: $($report.passed)"
        }
        if ($exitCode -eq 0) { Require ($report.passed -and $report.uncached_archive_download_count -eq 3) 'Exit 0 without a complete passing report.' }
    } else { Require ($exitCode -ne 0) 'Exit 0 without a JSON report.' }
    exit $exitCode
} catch {
    if ($run) { Write-Utf8 (Join-Path $run 'runner-error.txt') ($_ | Out-String) }
    [Console]::Error.WriteLine(($_ | Out-String))
    exit 70
}
