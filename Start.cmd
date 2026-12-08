@echo off
setlocal
title ParallelImgOS - Start Server
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\start-server.ps1"
if errorlevel 1 (
  echo.
  echo The server could not start. See the error above.
  pause
  exit /b 1
)
echo.
echo The browser is open. Closing this window will NOT stop the server.
pause
exit /b 0
