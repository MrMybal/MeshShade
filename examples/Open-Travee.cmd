@echo off
setlocal
cd /d "%~dp0"
if not exist "MeshShade.exe" exit /b 1
if not exist "Travee\Travee-17.meshshade" exit /b 1
set "LOCALAPPDATA=%~dp0Profile"
start "" "MeshShade.exe" --open "%~dp0Travee\Travee-17.meshshade"
