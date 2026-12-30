@echo off
setlocal
cd /d "%~dp0"
if not exist "..\MeshShade.exe" exit /b 1
if not exist "Confluence.meshshade" exit /b 1
set "LOCALAPPDATA=%~dp0..\Profile"
start "" "..\MeshShade.exe" --open "%~dp0Confluence.meshshade"
