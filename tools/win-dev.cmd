@echo off
rem Run a command inside the MSVC x64 developer environment.
rem Usage: tools\win-dev.cmd cmake --preset local ^&^& cmake --build --preset local
if defined VCToolsInstallDir goto run
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VSINSTALL=%%i"
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
:run
%*
