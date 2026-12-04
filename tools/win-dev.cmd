@echo off
rem Run a command inside the MSVC x64 developer environment.
rem Usage: tools\win-dev.cmd cmake --preset local ^&^& cmake --build --preset local
rem Header dependencies: Ninja matches the localized /showIncludes prefix stored at
rem configure time byte for byte. cl writes it in the console code page, so a different
rem code page (Czech OEM vs UTF-8) silently breaks header tracking: stale objects, stack
rem corruption. Pin UTF-8 for configure and build alike. If a build still prints
rem "Note: including file:" lines, delete build\dev\CMakeCache.txt + CMakeFiles and reconfigure.
chcp 65001 >nul
if defined VCToolsInstallDir goto run
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VSINSTALL=%%i"
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
:run
%*
