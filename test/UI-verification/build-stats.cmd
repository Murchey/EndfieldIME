@echo off
setlocal
set "ROOT=%~dp0..\.."
for %%I in ("%ROOT%") do set "ROOT=%%~fI"
set "OUT=%ROOT%\test\UI-verification\out\stats"
if not exist "%OUT%" mkdir "%OUT%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /utf-8 /MT /O2 /DNDEBUG /DUNICODE /D_UNICODE /I"%ROOT%\include" /I"%ROOT%\WeaselDeployer" /Fo"%OUT%\stats_preview.obj" /Fe"%OUT%\stats_preview.exe" "%~dp0stats_preview.cpp" /link user32.lib gdi32.lib comctl32.lib uxtheme.lib advapi32.lib
exit /b %ERRORLEVEL%
