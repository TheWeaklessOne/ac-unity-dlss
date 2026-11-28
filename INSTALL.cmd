@echo off
echo DLAA works without Neural Rendering. For DLSS 5 Neural Rendering, paste the full path to your nvngx_dlssnr.dll
echo (see README). Leave it empty and press Enter for DLAA only.
set "NR="
set /p NR=nvngx_dlssnr.dll path (optional): 
if defined NR (
  powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0acu-dlss.ps1" install -NrDll "%NR:"=%" %*
) else (
  powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0acu-dlss.ps1" install %*
)
pause
