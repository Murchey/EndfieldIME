@echo off
setlocal EnableExtensions DisableDelayedExpansion

if /i "%~1"=="-Help" goto run_build
rem Load the same local dependency/toolchain settings as build.bat.
if exist "%~dp0env.bat" call "%~dp0env.bat"
if exist "%LOCALAPPDATA%\EndfieldIME\tools\nuget.exe" set "PATH=%LOCALAPPDATA%\EndfieldIME\tools;%PATH%"
if defined VSCMD_VER goto run_build
set "_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%_VSWHERE%" (
  echo Error: Visual Studio 2022 Build Tools with the C++ workload is required.
  goto setup_error
)
for /f "usebackq tokens=*" %%V in (`"%_VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "_VSINSTALL=%%V"
if not defined _VSINSTALL (
  echo Error: Visual Studio 2022 C++ x86/x64 tools were not found.
  goto setup_error
)
if not exist "%_VSINSTALL%\Common7\Tools\VsDevCmd.bat" (
  echo Error: VsDevCmd.bat was not found under "%_VSINSTALL%".
  goto setup_error
)
call "%_VSINSTALL%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64 -host_arch=x64
if errorlevel 1 (
  echo Error: Visual Studio could not initialize the x64 build environment.
  goto setup_error
)

:run_build
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\release\Build-Release.ps1" %*
set "_BUILD_EXIT=%ERRORLEVEL%"
if not "%_BUILD_EXIT%"=="0" (
  echo.
  echo EndfieldIME release build failed with exit code %_BUILD_EXIT%.
  if not defined CI pause
)
exit /b %_BUILD_EXIT%

:setup_error
if not defined CI pause
exit /b 1
