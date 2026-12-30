@echo off
setlocal
cd /d "%~dp0"
if not exist "..\MeshShade.exe" exit /b 1
if not exist "Transit-0-10m.meshshade" exit /b 1
rem Keep the study's recent files and interface settings separate from the installed editor.
set "LOCALAPPDATA=%~dp0..\Profile"
start "" "..\MeshShade.exe" --open "%~dp0Transit-0-10m.meshshade"
