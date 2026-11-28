@echo off
rem Builds payload\acu-hook.addon64 and payload\acu-guard.addon64 against the ReShade 6.8.0 add-on headers.
rem Needs Visual Studio 2022+ (or Build Tools) with the C++ x64 tools. The patched DLSS5-Feeder add-on is built
rem separately: see tools\build-feeder.md.
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if not defined VS (echo Visual Studio C++ tools not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set SRC=%~dp0src
set INC=%~dp0build\reshade-include
set OBJ=%~dp0build\obj
set OUT=%~dp0payload
if not exist "%INC%\reshade.hpp" powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\Get-ReShadeHeaders.ps1" -Destination "%INC%" || exit /b 1
if not exist "%OBJ%" mkdir "%OBJ%"
pushd "%OBJ%"
cl /nologo /std:c++20 /EHsc /O2 /MD /LD "/I%INC%" "%SRC%\acu_hook.cpp" /Fe:"%OUT%\acu-hook.addon64" /link /DLL user32.lib d3d11.lib || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /MD /LD "/I%INC%" "%SRC%\acu_guard.cpp" /Fe:"%OUT%\acu-guard.addon64" /link /DLL user32.lib || exit /b 1
popd
del "%OUT%\*.lib" "%OUT%\*.exp" 2>nul
echo Built: %OUT%\acu-hook.addon64, %OUT%\acu-guard.addon64
