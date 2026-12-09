param([switch]$NoArchive)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root 'build-fantasy'
$finalDist = Join-Path $root 'dist\FantasyLauncher'
# Never package a previously launched portable directory: it may contain accounts
# and user instances. Build a new staging directory and preserve the old one.
$dist = Join-Path $root ('dist\.fantasy-package-' + [guid]::NewGuid().ToString('N'))
$exe = Join-Path $build 'prismlauncher.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw 'Build-Fantasy.cmd must succeed first.' }
New-Item -ItemType Directory -Path $dist -Force | Out-Null
Copy-Item -LiteralPath $exe -Destination $dist
$helper = Join-Path $build 'prismlauncher_filelink.exe'
if (-not (Test-Path -LiteralPath $helper)) { throw "Required helper missing: $helper" }
Copy-Item -LiteralPath $helper -Destination $dist
New-Item -ItemType Directory -Path (Join-Path $dist 'jars') -Force | Out-Null
foreach ($jar in @('JavaCheck.jar', 'NewLaunch.jar', 'NewLaunchLegacy.jar')) {
    $path = Join-Path $build "jars\$jar"
    if (-not (Test-Path -LiteralPath $path)) { throw "Required helper missing: $path" }
    Copy-Item -LiteralPath $path -Destination (Join-Path $dist 'jars')
}
$qt = if ($env:FANTASY_QT_DIR) { $env:FANTASY_QT_DIR } else { 'C:\Qt\6.8.3\msvc2022_64' }
$deploy = Join-Path $qt 'bin\windeployqt.exe'
& $deploy --release --no-translations --compiler-runtime (Join-Path $dist 'prismlauncher.exe')
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed: $LASTEXITCODE" }
$runtime = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC'
$crt = Get-ChildItem -LiteralPath $runtime -Directory | Sort-Object Name -Descending | ForEach-Object {
    $candidate = Join-Path $_.FullName 'x64\Microsoft.VC143.CRT'
    if (Test-Path -LiteralPath $candidate) { $candidate }
} | Select-Object -First 1
if ($crt) { Get-ChildItem -LiteralPath $crt -Filter '*.dll' | Copy-Item -Destination $dist }
# The DLL-based SVG decoder is necessary for illustrations and line icons.
$svg = Join-Path $dist 'imageformats\qsvg.dll'
if (-not (Test-Path -LiteralPath $svg)) { throw 'Qt SVG image plugin was not deployed.' }
if (-not (Test-Path -LiteralPath (Join-Path $dist 'imageformats\qjpeg.dll'))) { throw 'Qt JPEG image plugin was not deployed.' }
[System.IO.File]::WriteAllText((Join-Path $dist 'portable.txt'), '')
foreach ($name in @('LICENSE', 'COPYING.md', 'FANTASY-README.md')) {
    Copy-Item -LiteralPath (Join-Path $root $name) -Destination $dist
}
$instructions = @'
FANTASY LAUNCHER

1. Extract the entire folder, then run prismlauncher.exe.
2. The interface is Fantasy; the Minecraft engine and instance manager are Prism.
3. Open Mods to create/import/select a Minecraft instance.
4. Home -> Launch starts the selected instance through Prism, without fake progress.
5. Accounts and Settings open the real Prism dialogs.
6. Settings -> Java -> Installations -> Download installs managed Java.
7. Use Java 21 for Minecraft 1.20.5+, 17 for 1.18-1.20.4, and 8 for older supported versions.
   Minecraft 1.17 normally needs Java 16/17; check the instance requirements.
8. Select bin\javaw.exe, not a directory. Use the Java Test button after selection.
9. Release news describe launcher functions. Artwork does not install game content, cosmetics or a server.
10. Minecraft, Microsoft credentials, game content and a Java runtime are NOT bundled.

No administrator rights are required. User settings stay inside the portable folder.
For source, build instructions and license attribution, see FANTASY-README.md and the source folder.
'@
[System.IO.File]::WriteAllText((Join-Path $dist 'START-HERE.txt'), $instructions, (New-Object System.Text.UTF8Encoding($false)))
$start = @'
@echo off
cd /d "%~dp0"
start "Fantasy Launcher" "%~dp0prismlauncher.exe" %*
'@
[System.IO.File]::WriteAllText((Join-Path $dist 'Start-Fantasy.cmd'), ($start.Replace("`r`n", "`n").Replace("`n", "`r`n") + "`r`n"), [System.Text.Encoding]::ASCII)
Copy-Item -LiteralPath (Join-Path $root 'launcher\resources\fantasy\artwork-manifest.json') -Destination (Join-Path $dist 'ARTWORK-SOURCES.json')
foreach ($privatePath in @('accounts.json', 'prismlauncher.cfg', 'instances', 'java', 'logs', 'cache', 'metacache')) {
    if (Test-Path -LiteralPath (Join-Path $dist $privatePath)) { throw "Private or runtime data unexpectedly present in new package: $privatePath" }
}
$checksums = Get-ChildItem -LiteralPath $dist -File -Recurse | Sort-Object FullName | ForEach-Object {
    [pscustomobject]@{ path = $_.FullName.Substring($dist.Length + 1).Replace('\', '/'); sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(); size = $_.Length }
}
[System.IO.File]::WriteAllText((Join-Path $dist 'package-manifest.json'), (ConvertTo-Json -InputObject @($checksums) -Depth 4), (New-Object System.Text.UTF8Encoding($false)))
if (Test-Path -LiteralPath $finalDist) {
    $backup = $finalDist + '.previous-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')
    Move-Item -LiteralPath $finalDist -Destination $backup
    Write-Output "Previous portable preserved: $backup"
}
Move-Item -LiteralPath $dist -Destination $finalDist
$dist = $finalDist
if (-not $NoArchive) {
    $zip = Join-Path ([Environment]::GetFolderPath('Desktop')) 'FantasyLauncher-Portable.zip'
    Compress-Archive -LiteralPath $dist -DestinationPath $zip -Force
    Write-Output "Archive: $zip"
    $zipHash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    [System.IO.File]::WriteAllText(($zip + '.sha256'), ($zipHash + '  ' + [System.IO.Path]::GetFileName($zip) + "`r`n"), [System.Text.Encoding]::ASCII)
}
Write-Output "Portable: $dist"
