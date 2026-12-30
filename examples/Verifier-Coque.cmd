@echo off
setlocal
cd /d "%~dp0"
set "LOCALAPPDATA=%~dp0Profile"
echo Controle de la coque et des acces de Confluence
echo Controle fin des fentes et des chemins d'air. Les entrees restent libres dans la visite.
"MeshShade.exe" --check-seal "Projet\Confluence.walk" "Controle-Coque.json"
if errorlevel 1 goto failed
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; $r=Get-Content -LiteralPath 'Controle-Coque.json' -Raw -Encoding UTF8 | ConvertFrom-Json; Write-Host ('Points exposes avant doublage  ' + $r.exposed_before + ' / ' + $r.air.Count); Write-Host ('Points exposes sur la grille seule  ' + $r.exposed_coarse + ' / ' + $r.air.Count); Write-Host ('Points exposes apres analyse fine  ' + $r.exposed_after + ' / ' + $r.air.Count); Write-Host ('Entrees libres  ' + ($r.ports - $r.obstructed) + ' / ' + $r.ports); Write-Host ('Panneaux en defaut  ' + $r.missing.Count); Write-Host ('Panneaux reserves  ' + $r.protected.Count); Write-Host ('Decoupes fines protegees  ' + $r.protected_cuts); Write-Host ('Intersections de la peau  ' + $r.physical_intersections); Write-Host ('Tolerance de raccord  ' + ('{0:F50}' -f ($r.weld_mm*1e27)) + ' qm'); Write-Host ('Fentes detectees  ' + $r.fine_gaps.Count); foreach ($g in $r.fine_gaps) { $ids=($g.cuts | ForEach-Object { 1 + $_ }) -join ', '; Write-Host ('F8  Coque  Fentes   {0}   largeur {1:N50} qm   X {2:N12} Y {3:N12} Z {4:N12}   decoupe(s) {5}' -f $g.module,($g.width_mm*1e27),$g.point[0],$g.point[1],$g.point[2],$ids) }; foreach ($id in $r.missing) { Write-Host ('F8  Coque  Joints de coque  ' + $id) }; if (!$r.satisfactory) { exit 2 }"
if errorlevel 1 goto failed
echo Controle reussi. Rapport dans Controle-Coque.json
if /I not "%~1"=="--auto" pause
exit /b 0
:failed
echo Controle en echec. Verifier le projet et les joints dans F8.
if /I not "%~1"=="--auto" pause
exit /b 1
