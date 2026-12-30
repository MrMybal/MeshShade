@echo off
setlocal
cd /d "%~dp0"
set "PROJECT=%~dp0Projet\Confluence.meshshade"
if not "%~1"=="" set "PROJECT=%~f1"
if not exist "MeshShade.exe" exit /b 1
if not exist "%PROJECT%" exit /b 1
for %%F in ("%PROJECT%") do if not exist "%%~dpnF.walk" exit /b 1
set "LOCALAPPDATA=%~dp0Profile"
start "" "MeshShade.exe" --open "%PROJECT%" --visit
