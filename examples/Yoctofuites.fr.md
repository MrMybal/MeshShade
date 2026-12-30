# Confluence · Fuites subzeptométriques

**MeshShade · Lot 28**  |  [Contrôle de la coque](Recette/ControleYocto.json)  |  [Loupe de F8](Recette/CarreSaisiYocto.png)  |  [Recette piétonne](Recette/yoctofuites.json)

Le projet livré conserve les neuf entrées de Confluence. Le contrôle des 339 modules de doublage ne relève aucun contour de fuite et aucun des 17 témoins intérieurs n’est exposé après obturation virtuelle des accès volontaires. Les défauts d’essai ont été créés sur des copies.

## Examiner et corriger une fente

Extraire le dossier complet sous Windows, puis lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite et le contrôle de coque fonctionnent sans Python.

1. Appuyer sur **F8** et ouvrir **Coque → Fentes**. Le compteur indique le nombre de contours résiduels du doublage. Pour un panneau manquant, ouvrir **Joints de coque**.
2. Pour un essai, sélectionner **hull.0137**, rouvrir **Fentes**, régler les deux champs puis choisir **Découper une fente d’essai**. Cette commande modifie la géométrie.
3. Rouvrir **Fentes**. **Suivante** parcourt les défauts. La loupe montre les arêtes mesurées à la même échelle sur les deux axes. Les extrémités d’une [longue fente](Recette/DiagnosticYocto.png) peuvent sortir du cadre. **Localiser** centre le plan sur le défaut.
4. **Colmater** retire les découpes associées au contour sélectionné. Si une même découpe déborde des deux côtés d’un évent, ses deux bords sont réparés ensemble. **Colmater ce panneau** retire toutes les découpes non protégées du module sélectionné.
5. Pour réserver une ouverture, choisir **Protéger**. Le passage reste ouvert dans la géométrie de la visite. **Gérer les passages réservés → Libérer** permet de retirer cette protection. Un écart sans découpe associée demande d’examiner la déformation du module.
6. L’édition, l’annulation et le rétablissement actualisent les collisions et le guidage. Avant de sauvegarder avec **Ctrl+S**, colmater ou annuler les découpes d’essai. Lancer ensuite **Verifier-Coque.cmd**. Le compte rendu `Controle-Coque.json` est enregistré à côté du lanceur. Le dossier `Recette` conserve les résultats de la livraison.

### Valeurs à saisir

La largeur est exprimée en **yoctomètres** et la longueur en **zeptomètres**. Un zeptomètre vaut 1 000 yoctomètres. Pour les décimales, utiliser le point dans les champs de F8.

| Essai | Largeur (ym) | Longueur (zm) |
|---|---:|---:|
| Carré de 1 ym de côté | `1` | `0.001` |
| Fente de 1 ym sur 120 mm | `1` | `120000000000000000000` |
| Réglage initial de 100 ym sur 120 mm | `100` | `120000000000000000000` |
| Carré de 1 zm de côté | `1000` | `1` |

## Résultats sur la station

| Géométrie contrôlée | Témoins exposés sur la grille de 1 m | Après contrôle local |
|---|---:|---:|
| [Projet livré](Recette/ControleYocto.json) | 0 sur 17 | 0 sur 17 |
| [Fente oblique de 1 ym sur 120 mm](Recette/UnYoctometre.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 1 ym de côté](Recette/TrouCarreYocto.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 1 zm du lot 27](Recette/TrouCarreZepto.json) | 0 sur 17 | 17 sur 17 |
| [Deux fuites de 1 ym au bord d’un évent de 3 ym](Recette/EventYocto.json) | 0 sur 17 | 17 sur 17 |
| [Bords colmatés et évent conservé](Recette/EventConserveYocto.json) | 0 sur 17 | 0 sur 17 |
| [Géométrie initiale rétablie](Recette/RepareYocto.json) | 0 sur 17 | 0 sur 17 |

Le [test de sauvegarde dans F8](Recette/SauvegardeYocto.json) crée un carré de 1 ym de côté sur une copie. Après **Ctrl+S** et réouverture, les deux dimensions valent toujours 10⁻²⁴ m. Après colmatage et deuxième sauvegarde, le [rapport final](Recette/CarreFinalYocto.json) est identique au contrôle du projet livré.

Le contrôle a retrouvé [dix fentes sur cinq modules](Recette/DixFentesYocto.json) de 1, 2, 5, 7, 10, 25, 100, 150, 500 et 999 ym. Cinq présentent une liaison d’air locale à travers l’assemblage. Les cinq autres restent signalées comme défauts géométriques du doublage.

À la proue, à X = 539,36 m, une bande de 1 ym sépare les fentes de 5 et 7 ym. Le [colmatage sélectif](Recette/ColmatageYocto.json) ferme celle de 5 ym et conserve celle de 7 ym. Une fois les autres fuites corrigées, le [contrôle final](Recette/OuverturesYocto.json) retrouve la porte, deux découpes protégées de 3 et 50 ym et les neuf entrées libres.

Sur le module **hull.0137**, les centres de [trois fentes de 1 ym](Recette/PositionsLocalesYocto.json) espacés de 2 ym ont la même position globale après arrondi. Dans F8, [le numéro de découpe et son décalage signé](Recette/DecalageYocto.png) permettent de les distinguer. Le contrôle des positions locales confirme que l’on peut [fermer la fente centrale](Recette/PositionCentraleRepareeYocto.json) sans déplacer les deux autres. Après réparation de ces deux fentes, [l’évent volontaire reste protégé](Recette/PositionReserveeYocto.json).

L’[essai aux deux limites du décalage](Recette/DecalagesExtremesYocto.json) place quatre fentes obliques de 1 ym près de deux évents volontaires de 1 zm et 1 am. Les évents sont centrés à +1 µm et −1 µm du point d’ancrage, sur le même axe incliné de 32°. Les centres des deux fentes qui bordent chaque évent sont espacés de 2 ym. Après [la première correction](Recette/ColmatageExtremesYocto.json), une fente reste de chaque côté. Après [la seconde correction](Recette/EventsExtremesYocto.json), les deux évents restent protégés et les sondes ne détectent plus de liaison d’air parasite.

Dans la [vue de F8](Recette/BordsLimitesYocto.png), chaque décalage s’affiche en entier à côté de la découpe. Avec les quatre fentes et les deux évents sur le même panneau, **Colmater ce panneau** supprime les quatre fentes. L’[essai de l’historique](Recette/LimitesF8Yocto.json) vérifie que l’annulation rétablit les quatre fentes et que le rétablissement les referme, tout en conservant les deux évents.

Sur le trajet vers la Vigie, l’ajout et le retrait d’une fente de 10 ym conservent les cellules piétonnes et le trajet actif. Une ouverture de 90 cm sur le même module modifie six cellules au niveau −40 m. Le trajet est recalculé à l’ouverture, à la fermeture, à l’annulation et au rétablissement. Les [contrôles en visite](Recette/yoctofuites.json) comparent les masques synchronisés à une reconstruction complète.

La [vérification du réseau](Recette/controle.json) couvre 231 destinations, 330 couples de départ et d’arrivée, 21 niveaux et 16 ascenseurs. Le trajet vers la [Vigie](Recette/Vigie.png) atteint +85,5 m. Les [27 gabarits](Recette/Gabarits.json) couvrent les accès piétons et les voies de vol des trois bras et des portiques.

## Portée de la mesure

Le lot 28 utilise le format 33 sur une copie du lot 27. La dimension minimale d’une découpe est de **1 ym**, soit 10⁻²⁴ m. La tolérance de rapprochement des sommets vaut **0,01 ym**. Les [formats 26 à 32](Recette/Compatibilite.json) conservent leurs seuils respectifs de 1 mm, 1 µm, 1 nm, 1 pm, 1 fm, 1 am et 1 zm.

Les découpes, les contours et les sondes d’air utilisent les coordonnées locales du panneau. Chaque coordonnée conserve deux nombres en double précision, la valeur principale et le résidu d’arrondi. Les axes de découpe sont rendus orthogonaux avant le calcul des intersections. Cette précaution permet de distinguer des bords que la conversion en coordonnées globales arrondirait au même point.

Le champ `max_joint_m` indique l’écart entre les positions proposées par les modules avant leur raccordement. Les triangles adjacents partagent ensuite un même sommet. Le contrôle des fentes porte sur la géométrie ainsi raccordée.

Le contrôle compare les arêtes orientées des triangles produits avec celles du doublage de référence et annule les intervalles communs après subdivision aux jonctions. Une largeur projetée dans le plan du contour peut différer de la largeur locale sur une surface très courbe. L’affichage 3D à hauteur humaine utilise des sommets en simple précision. Pour examiner ces très petits écarts, utiliser la loupe de F8.

Le contrôle d’air obture virtuellement les seuls passages déclarés volontaires. En complément de la grille de 1 m, des sondes cherchent deux segments libres de part et d’autre du centre d’un contour fermé. Le contrôle teste au plus 64 contours par passage et signale aussi les défauts non sondés. Une fuite sinueuse peut échapper aux sondes. La grille de circulation conserve son pas de 25 cm.

Le seuil de 1 ym s’applique aux petites découpes numériques testées sur le doublage. Les dimensions saisies en mètres et enregistrées en double précision ne représentent pas chaque yoctomètre sur une longueur de plusieurs mètres. Pour régler un espacement aussi fin, utiliser le décalage entier décrit plus bas. La précision des données d’origine reste celle des maillages fournis. Le contrôle géométrique ne modélise ni le transport moléculaire ni le débit et ne certifie pas la tenue en pression.

Dans `fine_gaps`, les champs `width_ym`, `length_ym` et `area_ym2` donnent les dimensions et l’aire du contour. `outline_um` reste en micromètres. Pour comparer deux positions proches, vérifier leur origine commune `origin_m`. Soustraire les composantes correspondantes de `local_m` puis ajouter la différence des résidus `local_residual_m` avant de convertir en yoctomètres. Le champ `point` est la position globale arrondie en mètres. `air_link` signale une liaison locale détectée. `exposed_coarse` et `exposed_after` donnent les deux comptages de témoins.

## Reproduire les essais

Depuis le dossier extrait, sous PowerShell avec Python 3 et NumPy pour les scripts de recette.

```powershell
.\Verifier-Coque.cmd --auto
python -B tests/visit_yoctometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_zeptometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_attometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_femtometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_picometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_nanometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_submillimetre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_microleaks.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_seal_geometry.py Projet/Confluence.meshshade Gabarits.json
python -B tests/visit_seal.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Verification
```

Pour générer une autre copie, indiquer à `examples/build_yoctometre.py` le fichier du lot 27 et une destination inutilisée en `.meshshade`. L’API `walk.seal` donne la dimension minimale `minimum_cut_m` du projet et les faces de référence pour un `id`. L’API `walk.wall` remplace la liste `lining_cuts` du module avec la révision courante. Chaque entrée précise la face, les coordonnées barycentriques `u` et `v`, les dimensions en mètres, l’angle en degrés et le booléen `protected`. Le champ optionnel `offset_ym` décale le centre le long de l’axe de largeur après rotation. Cet entier signé en yoctomètres est limité à ±1 000 000 000 000 000 000, soit ±1 µm. Les découpes précédentes peuvent garder leur champ `offset_zm`, `offset_am` ou `offset_fm`. Une découpe accepte un seul décalage. Pour espacer des fentes très proches, garder la même face, les mêmes coordonnées barycentriques et le même angle puis changer ce décalage. Lors d’une correction par script, conserver les entrées protégées.

### Précision des décalages

Pour le champ `offset_ym`, conserver les entiers dès la lecture du fichier. Employer par exemple `int` et le module `json` de Python. Au-delà de 2⁵³, la conversion en nombre flottant sur 64 bits peut donner la même valeur à deux décalages voisins. Le moteur lit l’entier signé sur 64 bits et sépare ses deux parties avant de le convertir en mètres. Le facteur 10²⁴ est lui aussi calculé en précision étendue.

Dans le [test automatisé](tests/visit_yoctometre.py), les décalages `999999999999999498` et `999999999999999496` diffèrent de 2 ym. La paire négative reproduit le même espacement. Pour les deux paires, le contrôle vérifie les valeurs après enregistrement et réouverture, puis la position des fentes qui restent après le colmatage sélectif.
