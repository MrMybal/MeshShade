[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $AppDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [Parameter(Mandatory)] [string] $CyInstall,
    [string] $Previous
)

$ErrorActionPreference = 'Stop'
$app = Get-Item -LiteralPath (Join-Path $AppDir 'MeshShade.exe')
$version = $app.VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'MeshShade.exe must contain the application version.' }
$arguments = @('build', '--engine', $CyInstall, '--app-dir', $AppDir, '--out', $OutDir, '--version', $version)
if ($Previous) { $arguments += @('--previous', $Previous) }
& python (Join-Path $PSScriptRoot 'package-cyinstaller.py') @arguments
if ($LASTEXITCODE) { throw "CyInstaller packaging failed (exit $LASTEXITCODE)." }
