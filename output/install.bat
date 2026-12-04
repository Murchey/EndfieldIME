@echo off
setlocal
pushd "%~dp0"
if not exist EndfieldIMEServer.exe (
  echo EndfieldIME package not found. Use the EndfieldIME installer.
  popd
  exit /b 1
)
set "profile=/si"
if /i "%~1"=="/s" set "profile=/s"
if /i "%~1"=="/t" set "profile=/t"
call stop_service.bat
WeaselSetup.exe %profile% || goto failed
WeaselDeployer.exe /deploy || goto failed
call start_service.bat
popd
exit /b 0
:failed
popd
exit /b 1
