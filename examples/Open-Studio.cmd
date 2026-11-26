@echo off
setlocal
if exist "%~dp0MeshShade.exe" (
    start "" "%~dp0MeshShade.exe" --open "%~dp0examples\Studio.meshshade"
) else (
    start "" "%~dp0bin\meshshade.exe" --open "%~dp0examples\Studio.meshshade"
)
