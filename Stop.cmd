@echo off
setlocal
title ParallelImgOS - Stop Server
pushd "%~dp0"
if errorlevel 1 exit /b 1
docker compose stop
if errorlevel 1 (
  echo.
  echo The stop command failed. Check Docker Desktop and try again.
  popd
  pause
  exit /b 1
)
popd
echo.
echo Server stopped. Saved jobs, images, and backups are preserved.
pause
exit /b 0
