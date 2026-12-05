@echo off
setlocal
set ROOT=%~dp0..\..
for %%I in ("%ROOT%") do set ROOT=%%~fI
set OUT=%~dp0out
if not exist "%OUT%" mkdir "%OUT%"
if not defined BOOST_ROOT set "BOOST_ROOT=%ROOT%\deps\boost_1_84_0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 2
cl /nologo /std:c++17 /EHsc /utf-8 /MT /O2 /DNDEBUG /DUNICODE /D_UNICODE /DWIN32 ^
  /I"%ROOT%\include" /I"%BOOST_ROOT%" /I"%ROOT%\WeaselUI" /I"%ROOT%\WeaselDeployer" ^
  "%~dp0candidate_preview.cpp" /Fo"%OUT%\candidate_preview.obj" /Fe:"%OUT%\candidate_preview.exe" ^
  /link /SUBSYSTEM:WINDOWS ^
  "%ROOT%\msbuild\Release\x64\WeaselUI.lib" ^
  "%ROOT%\msbuild\Release\x64\WeaselIPC.lib" ^
  "%ROOT%\msbuild\Release\x64\RimeWithWeasel.lib" ^
  "%ROOT%\msbuild\Release\x64\WeaselDeployer\WeaselDeployer.res" ^
  d2d1.lib dwrite.lib d3d11.lib dxgi.lib windowscodecs.lib ^
  shlwapi.lib shell32.lib dcomp.lib shcore.lib comctl32.lib gdiplus.lib user32.lib gdi32.lib ^
  ole32.lib oleaut32.lib uuid.lib bcrypt.lib advapi32.lib
if errorlevel 1 exit /b 1
echo built: %OUT%\candidate_preview.exe