@echo off
cd /d "%~dp0"
set /p "SERVER_IP=Server IPv4 address: "
if not defined SERVER_IP exit /b 1
imgclient.exe --host "%SERVER_IP%" --port 9090 --user alice --pass alice123 --submit sample_input.png --op gaussian_blur --priority normal --tile-size 64 --delay-ms 350 --wait --out result.png
if errorlevel 1 (
  echo Task failed. Check the server address, port 9090, and LAN connectivity.
) else (
  echo Result saved to result.png on THIS computer. Server dashboard shows the same Job ID.
)
pause
