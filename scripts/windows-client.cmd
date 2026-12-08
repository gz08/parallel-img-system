@echo off
cd /d "%~dp0"
set /p "SERVER_IP=Server IPv4 address: "
if not defined SERVER_IP exit /b 1
echo Example: submit sample_input.png gaussian_blur normal 64 350
echo Then: jobs, status JOB_ID, history JOB_ID TILE_ID, download JOB_ID result.png
echo The server owner's admin dashboard shows the same jobs and real worker PIDs.
imgclient.exe --host "%SERVER_IP%" --port 9090 --user alice --pass alice123
pause
