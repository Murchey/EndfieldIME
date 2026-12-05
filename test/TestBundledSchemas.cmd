@echo off
setlocal
set "ROOT=%~dp0.."
for %%I in ("%ROOT%") do set "ROOT=%%~fI"
set "OUT=%ROOT%\dist\schema-verification"
if not exist "%OUT%" mkdir "%OUT%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cl /nologo /EHsc /std:c++17 /utf-8 /MT /O2 /I"%ROOT%\include" "%~dp0TestBundledSchemas.cpp" /Fo"%OUT%\TestBundledSchemas.obj" /Fe"%OUT%\TestBundledSchemas.exe" /link /LIBPATH:"%ROOT%\lib64" rime.lib
if errorlevel 1 exit /b 1
copy /y "%ROOT%\output\rime.dll" "%OUT%\rime.dll" >nul
"%OUT%\TestBundledSchemas.exe" "%ROOT%\output\bundled-data" "%OUT%\profile-%RANDOM%-%RANDOM%"
exit /b %ERRORLEVEL%
