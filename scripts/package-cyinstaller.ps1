[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $AppDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [Parameter(Mandatory)] [string] $KeyFile,
    [string] $PublicKeyFile,
    [string] $DistributionRepo,
    [string] $Previous,
    [string] $Changelog,
    [string] $CyInstall,
    [switch] $NoWebSetup
)

$ErrorActionPreference = 'Stop'
$source = Split-Path -Parent $PSScriptRoot
if (!$CyInstall) {
    $CyInstall = Join-Path (Split-Path -Parent $source) 'CyInstaller/build/bin/Release/cyinstall.exe'
}
$engine = (Resolve-Path -LiteralPath $CyInstall).Path
$engineUi = Join-Path (Split-Path -Parent $engine) 'cyinstall-ui.exe'
if (!(Test-Path -LiteralPath $engineUi -PathType Leaf)) { throw 'cyinstall-ui.exe is required next to cyinstall.exe.' }

$payload = (Resolve-Path -LiteralPath $AppDir).Path
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
if ($output.Equals($payload, [StringComparison]::OrdinalIgnoreCase) -or
    $output.StartsWith($payload.TrimEnd('\', '/') + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Choose a release output directory outside the application payload.'
}
if (Test-Path -LiteralPath (Join-Path $payload '_cyinstall')) { throw 'Use a staged portable payload.' }
$app = Get-Item -LiteralPath (Join-Path $payload 'MeshShade.exe')
$version = $app.VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'MeshShade.exe must contain the application version.' }
$key = (Resolve-Path -LiteralPath $KeyFile).Path
if (!$PublicKeyFile) { $PublicKeyFile = Join-Path (Split-Path -Parent $key) 'publisher.pub' }
if (!$Changelog) { $Changelog = Join-Path $source 'CHANGELOG.md' }
$notes = (Resolve-Path -LiteralPath $Changelog).Path

$scratch = Join-Path ([IO.Path]::GetTempPath()) ('meshshade-cyi-' + [guid]::NewGuid().ToString('N'))
$assets = Join-Path $scratch 'assets'
New-Item -ItemType Directory -Path $assets | Out-Null
try {
    $sourceAssets = @((Join-Path $source 'assets/meshshade.ico'), (Join-Path $source 'LICENSE'))
    Copy-Item -LiteralPath $sourceAssets -Destination $assets
    $manifest = Get-Content -LiteralPath (Join-Path $source '.cyinstaller/cyinstaller.json') -Raw |
        ConvertFrom-Json -AsHashtable
    if ($DistributionRepo) { $manifest.source.github = $DistributionRepo }
    $publisherKey = (Get-Content -LiteralPath $PublicKeyFile -Raw).Trim()
    if ($manifest.signing.publisher_key -cne $publisherKey) {
        throw 'The supplied key does not match the MeshShade publisher key in the manifest.'
    }
    $manifestPath = Join-Path $scratch 'cyinstaller.json'
    $manifest | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $manifestPath -Encoding utf8NoBOM

    & $engine manifest validate $manifestPath
    if ($LASTEXITCODE) { throw "CyInstaller manifest validation failed (exit $LASTEXITCODE)." }
    $releaseArgs = @('release', '--platform', 'win-x64', '--manifest', $manifestPath, '--changelog', $notes,
                     '--app-dir', $payload, '--version', $version, '--out', $output, '--key', $key)
    if ($Previous) { $releaseArgs += @('--previous', (Resolve-Path -LiteralPath $Previous).Path) }
    if ($NoWebSetup) { $releaseArgs += '--no-websetup' }
    & $engine @releaseArgs
    if ($LASTEXITCODE) { throw "CyInstaller release generation failed (exit $LASTEXITCODE)." }
} finally {
    Remove-Item -LiteralPath @((Join-Path $assets 'meshshade.ico'), (Join-Path $assets 'LICENSE'),
        (Join-Path $scratch 'cyinstaller.json'), $assets, $scratch) -ErrorAction SilentlyContinue
}
