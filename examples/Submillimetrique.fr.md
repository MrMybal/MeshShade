# Confluence · Fuites submillimétriques

**MeshShade · Lot 22**  |  [Rapport du projet livré](Recette/ControleMicron.json)  |  [Diagnostic dans F8](Recette/DiagnosticMicron.png)  |  [Recette complète](Recette/submillimetrique.json)

Extraire le dossier complet sur Windows puis lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite et le diagnostic fonctionnent sans Python.

Cette copie au format 27 reprend le projet du lot 21. Les dimensions et les positions de la station sont exprimées en mètres. Dans **F8 → Coque → Fentes**, les deux champs de découpe utilisent le micromètre (µm). Un millimètre vaut 1 000 µm.

## Examiner et réparer

1. Ouvrir **F8 → Coque → Fentes**. Le compteur regroupe les contours ouverts du doublage. Les panneaux manquants relèvent du menu voisin **Joints de coque**.
2. Pour un essai, sélectionner le panneau **hull.0137**, rouvrir **Fentes**, conserver 100 µm de largeur sur 120 000 µm de longueur et choisir **Découper une fente d’essai**. Cette commande modifie la géométrie. Annuler ou colmater avant de sauvegarder si l’essai doit rester temporaire.
3. Rouvrir **Fentes**. **Suivante** parcourt les défauts. La vue de détail agrandit la partie centrale du contour mesuré dans son plan, à la même échelle sur les deux axes. Les extrémités d’une longue fente peuvent sortir du cadre. La cote orange donne la largeur. **Localiser** centre le plan sur le défaut.
4. **Colmater** retire les découpes associées au contour sélectionné. **Colmater ce panneau** traite toutes les découpes non protégées du module sélectionné. **Protéger** réserve un passage intentionnel. Utiliser **Gérer les passages réservés → Libérer** pour revenir sur cette décision. Un écart sans découpe associée demande l’examen de la déformation du module.
5. Les collisions et le guidage se synchronisent après modification, annulation et rétablissement. Enregistrer avec **Ctrl+S** puis lancer **Verifier-Coque.cmd** pour le contrôle global. Le fichier `Controle-Coque.json` est actualisé à côté du lanceur. Les rapports dans `Recette` restent les témoins de la livraison d’origine.

## Ce que les essais établissent

Le projet livré ne contient aucune fente d’essai. L’audit initial ne signale aucun contour résiduel. Tous les défauts ci-dessous ont été créés sur des copies.

| Scénario | Grille de 1 m seule | Avec contrôle local |
|---|---:|---:|
| [Projet livré](Recette/ControleMicron.json) | 0 témoin exposé sur 17 | 0 sur 17 |
| [Fente inclinée de 1 µm sur 120 mm](Recette/UnMicrometre.json) | 0 sur 17 | 17 sur 17 |
| [Trou carré de 1 µm de côté](Recette/TrouCarre.json) | 0 sur 17 | 17 sur 17 |
| [Après colmatage](Recette/RepareMicron.json) | 0 sur 17 | 0 sur 17 |

- Les [dix fentes](Recette/DixFentes.json) réparties sur cinq modules mesurent 1, 2, 5, 7, 10, 25, 100, 150, 500 et 999 µm. Cinq présentent une liaison d’air locale à travers l’assemblage. Les cinq autres sont signalées comme défauts géométriques du doublage.
- À la proue, à 539,36 m de l’origine sur l’axe X, deux fentes de 5 et 7 µm sont séparées par une bande de 1 µm. Le [colmatage sélectif](Recette/ColmatageSelectif.json) referme celle de 5 µm en conservant celle de 7 µm. Le [contrôle final](Recette/OuverturesMicron.json) conserve la porte, les découpes protégées de 3 et 50 µm et les neuf entrées de vol.
- Dans la [recette piétonne](Recette/submillimetrique.json), la découpe de 10 µm ne change aucune cellule de collision. Sur le même module, une ouverture de 90 cm modifie six cellules au niveau −40 m. Le trajet vers la Vigie se recalcule à l’ouverture comme à la fermeture. Les résultats synchronisés sont comparés à une reconstruction complète.
- Les [27 gabarits](Recette/Gabarits.json) couvrent les trois bras, les deux quais de chaque bras et les trois portiques. Le [contrôle de visite](Recette/controle.json) vérifie 231 destinations, 330 couples de départ et d’arrivée, 21 niveaux et 16 ascenseurs. Le trajet jusqu’à la [Vigie](Recette/Vigie.png) atteint +85,5 m.

## Précision et limites

Le calcul conserve les sommets et les découpes en double précision pour le contrôle des contours, les chemins d’air et la projection des obstacles. Seuls les sommets destinés à l’affichage 3D sont convertis en simple précision. Une ouverture de quelques micromètres est généralement invisible à hauteur humaine. Sa largeur se lit dans le détail de F8.

Le contrôle compare les arêtes orientées de la géométrie produite avec celles de référence. Les segments communs sont annulés après subdivision aux jonctions. La tolérance de rapprochement est de 0,01 µm. La dimension minimale admise pour une découpe est de 1 µm. Les mesures sont projetées dans le plan moyen du contour. Une fente très courbe peut donner une largeur projetée différente de sa largeur locale.

Le contrôle d’air conserve la grille de 1 m et essaie de relier deux cellules voisines à travers le centre de chaque contour fermé. Seuls les segments libres de tout obstacle sont retenus. Les entrées et les ouvertures volontaires sont obturées uniquement dans ce calcul, selon leurs contours réels. Tous les défauts géométriques restent signalés. Jusqu’à 64 contours sont sondés par contrôle. Une liaison indirecte ou sinueuse peut échapper aux sondes. Une liaison géométrique ne donne ni débit ni garantie de tenue en pression.

Dans `fine_gaps`, les champs `width_um`, `length_um` et `outline_um` sont en micromètres, `area_mm2` en millimètres carrés et `point` en mètres. `air_link` indique si une liaison locale a été trouvée. `exposed_coarse` et `exposed_after` donnent les deux comptages. Le maillage de circulation conserve son pas de 25 cm.

## Reproduire les essais

Depuis le dossier extrait, sous PowerShell. Les scripts de recette utilisent Python 3 et NumPy.

```powershell
.\MeshShade.exe --check-seal .\Projet\Confluence.walk .\Controle-Coque.json
python -B tests/visit_submillimetre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_microleaks.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_seal_geometry.py Projet/Confluence.meshshade Gabarits.json
python -B tests/visit_seal.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Verification
```

Pour générer une autre copie, indiquer à `examples/build_submillimetre.py` le fichier du lot 21 et un nouveau chemin de destination en `.meshshade`. L’API `walk.seal` donne la dimension minimale `minimum_cut_m` du projet et les faces de référence pour un `id`. L’API `walk.wall` remplace la liste `lining_cuts` du module avec la révision courante. Chaque entrée précise la face, les coordonnées barycentriques `u` et `v`, la largeur et la hauteur en mètres, l’angle en degrés et le booléen `protected`. Conserver les entrées protégées lors d’une correction par script.
