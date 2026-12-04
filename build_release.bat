@echo off
setlocal EnableExtensions DisableDelayedExpansion
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\release\Build-Release.ps1" %*
exit /b %ERRORLEVEL%
