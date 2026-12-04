@echo off
setlocal
pushd "%~dp0"
if not exist EndfieldIMEServer.exe (
  echo EndfieldIME package not found. Use the EndfieldIME uninstaller.
  popd
  exit /b 1
)
if exist uninstall.exe (
  uninstall.exe
) else (
  call stop_service.bat
  WeaselSetup.exe /u
)
set "result=%ERRORLEVEL%"
popd
exit /b %result%
