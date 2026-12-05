@echo off
rem Builds adIRC (incrementally) and launches the local Windows build.
rem Arguments are passed on, e.g. a separate test profile:
rem     run.bat --profile D:\adirc-test
rem Qt location can be overridden before running, e.g.:
rem     set QT_DIR=D:\Qt\6.8.3\msvc2022_64
setlocal
cd /d "%~dp0"

if not defined QT_DIR set "QT_DIR=C:\Qt\6.8.3\msvc2022_64"
if not exist "%QT_DIR%\bin\Qt6Core.dll" (
    echo Qt not found in "%QT_DIR%". Set QT_DIR to your Qt msvc kit.
    goto :fail
)

rem Visual Studio C++ environment
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo Visual Studio with C++ tools not found.
    goto :fail
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

if not exist "build\build.ninja" (
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="%QT_DIR%" || goto :fail
)
cmake --build build || goto :fail

set "PATH=%QT_DIR%\bin;%PATH%"
start "" "build\adIRC.exe" %*
exit /b 0

:fail
echo.
echo Build failed.
pause
exit /b 1
