@echo off
setlocal
cd /d "%~dp0"
if not exist "..\MeshShade.exe" exit /b 1
if not exist "Escale.meshshade" exit /b 1
set "LOCALAPPDATA=%~dp0..\Profile"
start "" "..\MeshShade.exe" --open "%~dp0Escale.meshshade"
