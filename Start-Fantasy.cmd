@echo off
setlocal
cd /d "%~dp0"
if exist "%~dp0dist\FantasyLauncher\prismlauncher.exe" (
    start "Fantasy Launcher" "%~dp0dist\FantasyLauncher\prismlauncher.exe"
    exit /b 0
)
if exist "%~dp0build-fantasy\prismlauncher.exe" (
    set "PATH=C:\Qt\6.8.3\msvc2022_64\bin;%PATH%"
    start "Fantasy Launcher" "%~dp0build-fantasy\prismlauncher.exe" --dir "%~dp0FantasyUserData"
    exit /b 0
)
echo Build Fantasy Launcher first: Build-Fantasy.cmd
pause
exit /b 1
