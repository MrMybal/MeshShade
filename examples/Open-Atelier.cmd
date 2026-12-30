@echo off
setlocal
cd /d "%~dp0"
if not exist "MeshShade.exe" exit /b 1
if not exist "examples\Atelier.meshshade" exit /b 1
set "LOCALAPPDATA=%~dp0Profile"
start "" "MeshShade.exe" --open "%~dp0examples\Atelier.meshshade"
