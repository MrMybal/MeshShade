@echo off
setlocal
if exist "%~dp0..\MeshShade.exe" if exist "%~dp0Studio.meshshade" (
    start "" "%~dp0..\MeshShade.exe" --open "%~dp0Studio.meshshade"
    exit /b
)
if exist "%~dp0MeshShade.exe" (
    start "" "%~dp0MeshShade.exe" --open "%~dp0examples\Studio.meshshade"
) else (
    start "" "%~dp0bin\meshshade.exe" --open "%~dp0examples\Studio.meshshade"
)
