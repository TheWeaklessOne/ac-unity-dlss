@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0acu-dlss.ps1" uninstall %*
pause
