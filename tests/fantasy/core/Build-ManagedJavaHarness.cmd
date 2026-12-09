@echo off
rem Compile/relink ONLY the isolated harness against the existing Release libraries.
rem Never invokes CMake, Ninja or the launcher build.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Run-ManagedJavaHarness.ps1" -BuildOnly %*
exit /b %errorlevel%
