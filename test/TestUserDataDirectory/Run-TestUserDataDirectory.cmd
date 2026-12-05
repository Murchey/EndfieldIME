@echo off
setlocal EnableExtensions
rem Build and run the registry-free EndfieldUserData helper tests.
rem Requirements: Visual Studio 2022 C++ tools. No EndfieldIME installation or
rem registry state is read or written by this test.

set "ROOT=%~dp0..\.."
set "VCVARS="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS (
  echo FAIL: Visual Studio C++ tools were not found.
  exit /b 2
)

call "%VCVARS%" x64 >nul
if errorlevel 1 (
  echo FAIL: vcvarsall.bat failed.
  exit /b 2
)

set "OUT=%TEMP%\EndfieldIME-UserDataTest.exe"
cl /nologo /std:c++17 /EHsc /W4 /I"%ROOT%\include" /Fo:"%TEMP%\EndfieldIME-UserDataTest.obj" /Fe:"%OUT%" "%~dp0TestUserDataDirectory.cpp" /link shell32.lib ole32.lib
if errorlevel 1 (
  echo FAIL: compilation failed.
  exit /b 1
)

"%OUT%"
set "RESULT=%ERRORLEVEL%"
del "%OUT%" >nul 2>nul
exit /b %RESULT%
