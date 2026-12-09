@echo off
setlocal
set "SRC=%~dp0"
set "VS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
call "%VS%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 exit /b %errorlevel%
if not defined FANTASY_QT_DIR set "FANTASY_QT_DIR=C:\Qt\6.8.3\msvc2022_64"
if not defined FANTASY_JAVA_HOME set "FANTASY_JAVA_HOME=%JAVA_HOME%"
if not defined FANTASY_JAVA_HOME (
    for /d %%J in ("%LOCALAPPDATA%\Temp\opencode\fantasy-build-tools\jdk17\jdk-*") do set "FANTASY_JAVA_HOME=%%~fJ"
)
if not exist "%FANTASY_JAVA_HOME%\bin\javac.exe" (
    echo JDK 17 not found. Set FANTASY_JAVA_HOME to a JDK 17 directory.
    exit /b 2
)
if not exist "%FANTASY_QT_DIR%\bin\Qt6Core.dll" (
    echo Qt x64 not found. Set FANTASY_QT_DIR to your Qt msvc2022_64 directory.
    exit /b 2
)
set "JAVA_HOME=%FANTASY_JAVA_HOME%"
set "PATH=%JAVA_HOME%\bin;%FANTASY_QT_DIR%\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
set "VCPKG_DOWNLOADS=%LOCALAPPDATA%\Temp\opencode\fantasy-build-tools\vcpkg-downloads"
"%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -S "%SRC%." -B "%SRC%build-fantasy" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=%FANTASY_QT_DIR%" "-DCMAKE_TOOLCHAIN_FILE=%VS%\VC\vcpkg\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows -DBUILD_TESTING=ON -DENABLE_LTO=OFF
exit /b %errorlevel%
