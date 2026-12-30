# Confluence · Fuites submicrométriques

**MeshShade · Lot 23**  |  [Contrôle de la coque](Recette/ControleNano.json)  |  [Écran de diagnostic](Recette/DiagnosticNano.png)  |  [Essais dans la visite](Recette/nanofuites.json)

La station livrée conserve ses neuf entrées. Le contrôle des 339 modules de doublage ne relève aucun contour de fuite et aucun des 17 témoins intérieurs n’est exposé après obturation virtuelle des accès volontaires. Les défauts documentés ci-dessous ont été créés sur des copies d’essai.

## Ouvrir et examiner la coque

Extraire tout le dossier sous Windows puis lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite et le contrôle de coque fonctionnent sans Python.

1. Appuyer sur **F8** puis ouvrir **Coque → Fentes**. Le compteur indique le nombre de contours résiduels du doublage. Pour un panneau manquant, ouvrir **Joints de coque**.
2. Pour reproduire un défaut, sélectionner **hull.0137**, rouvrir **Fentes**, puis choisir **Découper une fente d’essai**. La largeur est en nanomètres et la longueur en micromètres. La valeur par défaut de 100 nm sur 120 000 µm correspond à une fente de 0,1 µm sur 120 mm. Pour un [trou carré de 1 nm](Recette/CarreSaisi.png), saisir `1` et `0.001` respectivement.
3. Rouvrir **Fentes**. La loupe montre les arêtes mesurées à la même échelle sur les deux axes. Les extrémités d’une longue fente peuvent sortir du cadre. **Suivante** parcourt les défauts et **Localiser** centre le plan sur le module.
4. **Colmater** retire les découpes associées au contour sélectionné. Une découpe qui longe les deux côtés d’un évent peut créer deux contours. Dans ce cas, le colmatage des deux bords est simultané. **Colmater ce panneau** retire toutes les découpes non protégées du module sélectionné.
5. Pour réserver une ouverture, choisir **Protéger**. Le passage reste ouvert dans la géométrie de la visite. **Gérer les passages réservés → Libérer** permet de retirer cette protection. Un écart sans découpe associée demande d’examiner la déformation du module.
6. L’édition, l’annulation et le rétablissement actualisent les collisions et le guidage. Avant de sauvegarder avec **Ctrl+S**, colmater ou annuler toute découpe d’essai. Lancer ensuite **Verifier-Coque.cmd**. Le compte rendu `Controle-Coque.json` est créé à côté du lanceur. Le dossier `Recette` conserve les résultats de la livraison d’origine.

## Essais sur la station

| Géométrie contrôlée | Témoins exposés sur la grille de 1 m | Après contrôle local |
|---|---:|---:|
| [Projet livré](Recette/ControleNano.json) | 0 sur 17 | 0 sur 17 |
| [Fente oblique de 1 nm sur 120 mm](Recette/UnNanometre.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 1 nm de côté](Recette/TrouCarreNano.json) | 0 sur 17 | 17 sur 17 |
| [Deux fuites de 1 nm le long d’un évent protégé de 3 nm](Recette/EventNano.json) | 0 sur 17 | 17 sur 17 |
| [Bords colmatés et évent conservé](Recette/EventConserve.json) | 0 sur 17 | 0 sur 17 |
| [Retour à la géométrie initiale](Recette/RepareNano.json) | 0 sur 17 | 0 sur 17 |

Le contrôle a retrouvé [dix fentes sur cinq modules](Recette/DixFentesNano.json) de 1, 2, 5, 7, 10, 25, 100, 150, 500 et 999 nm. Cinq présentent une liaison d’air locale à travers l’assemblage. Les cinq autres restent signalées comme défauts géométriques du doublage.

À la proue, à X = 539,36 m, une bande de 1 nm sépare les fentes de 5 et 7 nm. Le [colmatage sélectif](Recette/ColmatageNano.json) ferme celle de 5 nm et conserve celle de 7 nm. Une fois les autres fuites corrigées, le [contrôle final](Recette/OuverturesNano.json) retrouve la porte, deux découpes protégées de 3 et 50 nm et les neuf entrées libres.

Sur le trajet vers la Vigie, l’ajout et le retrait d’une fente de 10 nm conservent les cellules piétonnes et le trajet actif. Une ouverture de 90 cm sur le même module modifie six cellules au niveau −40 m. Le trajet est recalculé à l’ouverture, à la fermeture, à l’annulation et au rétablissement. Les [contrôles en visite](Recette/nanofuites.json) comparent les masques synchronisés à une reconstruction complète.

La [vérification du réseau](Recette/controle.json) couvre 231 destinations, 330 couples de départ et d’arrivée, 21 niveaux et 16 ascenseurs. Le trajet vers la [Vigie](Recette/Vigie.png) atteint +85,5 m. Les [27 gabarits](Recette/Gabarits.json) couvrent les accès piétons et les voies de vol des trois bras et des portiques.

## Portée de la mesure

Le lot 23 active le format 28 sur une copie du lot 22. La dimension minimale d’une découpe est de **1 nm**, soit 10⁻⁹ m. La tolérance de rapprochement des sommets vaut **0,01 nm**. Les formats 26 et 27 gardent leurs seuils respectifs de 1 mm et 1 µm.

La découpe s’effectue dans un repère local en double précision. Le contrôle compare les arêtes orientées des triangles produits avec celles du doublage de référence et annule les intervalles communs après subdivision aux jonctions. La largeur mesurée dans le plan du contour peut différer de la largeur locale sur une surface très courbe. La vue 3D à hauteur humaine utilise des sommets en simple précision. Pour lire de si petits écarts, utiliser la loupe de F8.

Le calcul d’air ferme virtuellement les seuls passages déclarés volontaires. En complément de la grille de 1 m, des sondes cherchent deux segments libres de part et d’autre du centre d’un contour fermé. Le contrôle teste au plus 64 contours par passage et signale aussi les défauts non sondés. Une fuite sinueuse peut échapper aux sondes. Ce test géométrique ne mesure aucun débit et ne certifie pas la tenue en pression. La grille de circulation conserve son pas de 25 cm.

Les champs `width_nm`, `length_nm` et `area_nm2` donnent les dimensions et l’aire du contour. `outline_um` reste en micromètres et `point` en mètres. `air_link` signale une liaison locale détectée. `exposed_coarse` et `exposed_after` donnent les deux comptages de témoins.

## Reproduire les essais

Depuis le dossier extrait, sous PowerShell avec Python 3 et NumPy pour les scripts de recette.

```powershell
.\Verifier-Coque.cmd --auto
python -B tests/visit_nanometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_submillimetre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_microleaks.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_seal_geometry.py Projet/Confluence.meshshade Gabarits.json
python -B tests/visit_seal.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Verification
```

Pour générer une autre copie, indiquer à `examples/build_nanometre.py` le fichier du lot 22 et une destination inutilisée en `.meshshade`. L’API `walk.seal` donne la dimension minimale `minimum_cut_m` du projet et les faces de référence pour un `id`. L’API `walk.wall` remplace la liste `lining_cuts` du module avec la révision courante. Chaque entrée précise la face, les coordonnées barycentriques `u` et `v`, les dimensions en mètres, l’angle en degrés et le booléen `protected`. Lors d’une correction par script, conserver les entrées protégées.
