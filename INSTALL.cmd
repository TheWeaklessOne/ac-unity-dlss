@echo off
set /p NR=Full path to your nvngx_dlssnr.dll (see README): 
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0acu-dlss.ps1" install -NrDll "%NR:"=%" %*
pause
