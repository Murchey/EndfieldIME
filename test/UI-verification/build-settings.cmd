@echo off
setlocal
set "ROOT=%~dp0..\.."
for %%I in ("%ROOT%") do set "ROOT=%%~fI"
set "OUT=%ROOT%\test\UI-verification\out\settings"
if not defined BOOST_ROOT set "BOOST_ROOT=%ROOT%\deps\boost_1_84_0"
if not exist "%OUT%" mkdir "%OUT%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /utf-8 /MT /O2 /DNDEBUG /DUNICODE /D_UNICODE /I"%ROOT%\include" /I"%BOOST_ROOT%" /I"%ROOT%\WeaselDeployer" /Fo"%OUT%\settings_preview.obj" /Fe"%OUT%\settings_preview.exe" "%~dp0settings_preview.cpp" "%ROOT%\msbuild\Release\x64\WeaselDeployer\ManagementService.obj" "%ROOT%\msbuild\Release\x64\WeaselDeployer\ZipArchive.obj" "%ROOT%\msbuild\Release\x64\WeaselDeployer\EndfieldSettingsWindow.obj" "%ROOT%\msbuild\Release\x64\WeaselDeployer\UIStyleSettings.obj" "%ROOT%\msbuild\Release\x64\WeaselDeployer\stdafx.obj" /link /LIBPATH:"%ROOT%\lib64" /LIBPATH:"%BOOST_ROOT%\stage\lib" "%ROOT%\msbuild\Release\x64\WeaselUI.lib" "%ROOT%\msbuild\Release\x64\WeaselIPC.lib" "%ROOT%\msbuild\Release\x64\RimeWithWeasel.lib" "%ROOT%\msbuild\Release\x64\WeaselDeployer\WeaselDeployer.res" "%ROOT%\msbuild\Release\x64\WeaselDeployer\EndfieldResources.res" rime.lib d2d1.lib dwrite.lib d3d11.lib dxgi.lib windowscodecs.lib shlwapi.lib shell32.lib dcomp.lib shcore.lib comctl32.lib gdiplus.lib user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib bcrypt.lib advapi32.lib uxtheme.lib
if errorlevel 1 exit /b 1
copy /y "%ROOT%\output\rime.dll" "%OUT%\" >nul
"%OUT%\settings_preview.exe" "%ROOT%\output\bundled-data" "%OUT%\profile" --test
exit /b %ERRORLEVEL%
