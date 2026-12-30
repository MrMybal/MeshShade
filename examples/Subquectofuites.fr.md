# Confluence · Fuites subquectométriques

**MeshShade · Lot 31**  |  [Contrôle de la coque](Recette/ControleSubquecto.json)  |  [Loupe de F8](Recette/CarreSaisiSubquecto.png)  |  [Recette piétonne](Recette/subquectofuites.json)

Le contrôle des 339 modules de doublage ne relève aucun contour de fuite sur le projet livré. Les neuf entrées restent libres. Après obturation virtuelle des accès volontaires, aucun des 17 témoins intérieurs n’est exposé. Les défauts d’essai ont été créés sur des copies.

## Examiner et corriger une fente

Extraire le dossier complet sous Windows, puis lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite et le contrôle de coque fonctionnent sans Python.

1. Appuyer sur **F8** et ouvrir **Coque → Fentes**. Le compteur indique le nombre de contours résiduels du doublage. Pour un panneau manquant, ouvrir **Joints de coque**.
2. Pour un essai, sélectionner **hull.0137**, rouvrir **Fentes**, régler les deux champs puis choisir **Découper une fente d’essai**. Cette commande modifie la géométrie.
3. Rouvrir **Fentes**. **Suivante** parcourt les défauts. La loupe montre les arêtes mesurées à la même échelle sur les deux axes. Les extrémités d’une [longue fente](Recette/DiagnosticSubquecto.png) peuvent sortir du cadre. **Localiser** centre le plan sur le défaut.
4. **Colmater** retire les découpes associées au contour sélectionné. Si une même découpe déborde des deux côtés d’un évent, ses deux bords sont réparés ensemble. **Colmater ce panneau** retire toutes les découpes non protégées du module sélectionné.
5. Pour réserver une ouverture, choisir **Protéger**. Le passage reste ouvert dans la géométrie de la visite. **Gérer les passages réservés → Libérer** permet de retirer cette protection. Un écart sans découpe associée demande d’examiner la déformation du module.
6. L’édition, l’annulation et le rétablissement actualisent les collisions et le guidage. Avant de sauvegarder avec **Ctrl+S**, colmater ou annuler les découpes d’essai. Lancer ensuite **Verifier-Coque.cmd**. Le compte rendu `Controle-Coque.json` est enregistré à côté du lanceur. Le dossier `Recette` conserve les résultats de la livraison.

### Valeurs à saisir

Les deux champs utilisent le **quectomètre (qm)**. Pour les petites découpes, le pas vaut **0,001 qm**, soit 10⁻³³ m. Utiliser le point pour les décimales dans F8. La loupe et le plan choisissent l’unité en fonction de la dimension mesurée.

| Essai | Largeur (qm) | Longueur (qm) |
|---|---:|---:|
| Carré de 0,001 qm de côté | `0.001` | `0.001` |
| Fente de 0,001 qm sur 120 mm | `0.001` | `1.2e+29` |
| Réglage initial de 0,1 qm sur 120 mm | `0.1` | `1.2e+29` |
| Carré de 1 qm de côté | `1` | `1` |

## Résultats sur la station

| Géométrie contrôlée | Témoins exposés sur la grille de 1 m | Après contrôle local |
|---|---:|---:|
| [Projet livré](Recette/ControleSubquecto.json) | 0 sur 17 | 0 sur 17 |
| [Fente oblique de 0,001 qm sur 120 mm](Recette/UnSubquectometre.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 0,001 qm de côté](Recette/TrouCarreSubquecto.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 1 qm du lot 30](Recette/TrouCarreQuecto.json) | 0 sur 17 | 17 sur 17 |
| [Deux fuites de 0,001 qm au bord d’un évent de 0,003 qm](Recette/EventSubquecto.json) | 0 sur 17 | 17 sur 17 |
| [Bords colmatés et évent conservé](Recette/EventConserveSubquecto.json) | 0 sur 17 | 0 sur 17 |
| [Géométrie initiale rétablie](Recette/RepareSubquecto.json) | 0 sur 17 | 0 sur 17 |

Le [test de sauvegarde dans F8](Recette/SauvegardeSubquecto.json) crée un carré de 0,001 qm de côté sur une copie. Après **Ctrl+S** et réouverture, les deux dimensions valent toujours 10⁻³³ m. Après colmatage et deuxième sauvegarde, le [rapport final](Recette/CarreFinalSubquecto.json) est identique au contrôle du projet livré.

Le contrôle a retrouvé [dix fentes sur cinq modules](Recette/DixFentesSubquecto.json). Leurs largeurs en qm sont de 0,001, 0,002, 0,005, 0,007, 0,010, 0,025, 0,100, 0,150, 0,500 et 0,999. Cinq présentent une liaison d’air locale à travers l’assemblage. Les cinq autres restent signalées comme défauts géométriques du doublage.

À la proue, à X = 539,36 m, une bande de 0,001 qm sépare les fentes de 0,005 et 0,007 qm. Le [colmatage sélectif](Recette/ColmatageSubquecto.json) ferme celle de 0,005 qm et conserve celle de 0,007 qm. Une fois les autres fuites corrigées, le [contrôle final](Recette/OuverturesSubquecto.json) retrouve la porte, deux découpes protégées de 0,003 et 0,05 qm et les neuf entrées libres.

Sur le module **hull.0137**, les centres de [trois fentes de 0,001 qm](Recette/PositionsLocalesSubquecto.json) espacés de 0,002 qm ont la même position globale après arrondi. Dans F8, [le numéro de découpe et son décalage signé](Recette/DecalageSubquecto.png) permettent de les distinguer. Le contrôle des positions locales confirme que l’on peut [fermer la fente centrale](Recette/PositionCentraleRepareeSubquecto.json) sans déplacer les deux autres. Après réparation de ces deux fentes, [l’évent volontaire reste protégé](Recette/PositionReserveeSubquecto.json).

L’[essai aux deux limites du décalage](Recette/DecalagesExtremesSubquecto.json) place quatre fentes obliques de 0,001 qm près de deux évents volontaires de 1 qm et 1 rm. Les évents sont centrés à +1 µm et −1 µm du point d’ancrage, sur le même axe incliné de 32°. Les centres des deux fentes qui bordent chaque évent sont espacés de 0,002 qm. Après [la première correction](Recette/ColmatageExtremesSubquecto.json), une fente reste de chaque côté. Après [la seconde correction](Recette/EventsExtremesSubquecto.json), les deux évents restent protégés et les sondes ne détectent plus de liaison d’air parasite.

Dans la [vue de F8](Recette/BordsLimitesSubquecto.png), chaque décalage s’affiche en qm avec trois décimales à côté de la découpe. Avec les quatre fentes et les deux évents sur le même panneau, **Colmater ce panneau** supprime les quatre fentes. L’[essai de l’historique](Recette/LimitesF8Subquecto.json) vérifie que l’annulation rétablit les quatre fentes et que le rétablissement les referme, tout en conservant les deux évents.

L’[essai de protection dans F8](Recette/ProtectionSubquecto.json) part de trois découpes de 0,001 qm dont celle du milieu est réservée. L’utilisateur protège l’une de ses voisines et colmate l’autre, puis sauvegarde. Après réouverture, les deux ouvertures volontaires conservent leurs décalages exacts. Le [contrôle de la coque sauvegardée](Recette/EventsSauvesSubquecto.json) ne signale plus de fuite.

L’[essai de capacité du panneau](Recette/PanneauCompletSubquecto.json) utilise les 16 découpes disponibles sur **hull.0137**. Il répartit douze fentes et quatre évents protégés sur une même face. Chaque découpe mesure 0,001 qm de largeur et laisse 0,001 qm de matière jusqu’à la suivante. Les douze fentes ont la même position globale après arrondi. Le script colmate une fente sur deux, puis les six restantes. Après chaque sauvegarde et réouverture, il vérifie les contours et les quatre évents. La même opération est répétée à l’autre limite du décalage, dans l’ordre inverse.

Sur le trajet vers la Vigie, l’ajout et le retrait d’une fente de 0,01 qm conservent les cellules piétonnes et le trajet actif. Une ouverture de 90 cm sur le même module modifie six cellules au niveau −40 m. Le trajet est recalculé à l’ouverture, à la fermeture, à l’annulation et au rétablissement. Les [contrôles en visite](Recette/subquectofuites.json) comparent les masques synchronisés à une reconstruction complète.

La [vérification du réseau](Recette/controle.json) couvre 231 destinations, 330 couples de départ et d’arrivée, 21 niveaux et 16 ascenseurs. Le trajet vers la [Vigie](Recette/Vigie.png) atteint +85,5 m. Les [27 gabarits](Recette/Gabarits.json) couvrent les accès piétons et les voies de vol des trois bras et des portiques.

## Portée de la mesure

Le lot 31 utilise le format 36 sur une copie du lot 30. La dimension minimale d’une découpe est de **0,001 qm**, soit 10⁻³³ m. La tolérance de rapprochement des sommets vaut **0,00001 qm**. Les [formats 26 à 35](Recette/Compatibilite.json) conservent leurs seuils respectifs de 1 mm, 1 µm, 1 nm, 1 pm, 1 fm, 1 am, 1 zm, 1 ym, 1 rm et 1 qm.

Les découpes, les contours et les sondes d’air utilisent les coordonnées locales du panneau. Chaque coordonnée conserve trois nombres en double précision, la valeur principale et deux résidus d’arrondi successifs. Les axes de découpe sont rendus orthogonaux avant le calcul des intersections. Cette précaution permet de distinguer des bords que la conversion en coordonnées globales arrondirait au même point.

Le champ `max_joint_m` indique l’écart entre les positions proposées par les modules avant leur raccordement. Les triangles adjacents partagent ensuite un même sommet. Le contrôle des fentes porte sur la géométrie ainsi raccordée.

Le contrôle compare les arêtes orientées des triangles produits avec celles du doublage de référence et annule les intervalles communs après subdivision aux jonctions. Une largeur projetée dans le plan du contour peut différer de la largeur locale sur une surface très courbe. L’affichage 3D à hauteur humaine utilise des sommets en simple précision. Pour examiner ces très petits écarts, utiliser la loupe de F8.

Le contrôle d’air obture virtuellement les seuls passages déclarés volontaires. En complément de la grille de 1 m, des sondes cherchent deux segments libres de part et d’autre du centre d’un contour fermé. Le contrôle teste au plus 64 contours par passage et signale aussi les défauts non sondés. Une fuite sinueuse peut échapper aux sondes. La grille de circulation conserve son pas de 25 cm.

Le seuil de 0,001 qm s’applique aux petites découpes numériques testées sur le doublage. Les dimensions saisies en mètres et enregistrées en double précision ne représentent pas chaque millième de quectomètre sur une longueur de plusieurs mètres. Pour régler un espacement aussi fin, utiliser le décalage entier décrit plus bas. La précision des données d’origine reste celle des maillages fournis. Le contrôle géométrique ne modélise ni le transport moléculaire ni le débit et ne certifie pas la tenue en pression.

Dans `fine_gaps`, les champs `width_qm`, `length_qm` et `area_qm2` donnent les dimensions et l’aire du contour. Le rapport indique aussi le pas `subqm_m` en mètres. Les champs `width_subqm`, `length_subqm` et `area_subqm2` expriment les mêmes mesures en pas de 0,001 qm ou en pas carrés. `outline_um` reste en micromètres. Pour comparer deux positions proches, vérifier leur origine commune `origin_m`. Soustraire les composantes correspondantes de `local_m` puis ajouter les différences des résidus `local_residual_m` et `local_tail_m` avant de convertir en quectomètres. Le champ `point` est la position globale arrondie en mètres. `air_link` signale une liaison locale détectée. `exposed_coarse` et `exposed_after` donnent les deux comptages de témoins.

## Reproduire les essais

Exécuter les commandes suivantes dans PowerShell depuis le dossier extrait. Les scripts de recette utilisent Python 3 et NumPy.

```powershell
.\Verifier-Coque.cmd --auto
python -B tests/visit_subquectometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_quectometre.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_rontometre.py MeshShade.exe Projet/Confluence.meshshade Verification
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

Pour générer une autre copie, indiquer à `examples/build_subquectometre.py` le fichier du lot 30 et une destination inutilisée en `.meshshade`. L’API `walk.seal` donne la dimension minimale `minimum_cut_m` du projet et les faces de référence pour un `id`. L’API `walk.wall` remplace la liste `lining_cuts` du module avec la révision courante. Chaque entrée précise la face, les coordonnées barycentriques `u` et `v`, les dimensions en mètres, l’angle en degrés et le booléen `protected`. Le champ optionnel `offset_subqm` décale le centre le long de l’axe de largeur après rotation. Cet entier signé en pas de 0,001 qm est limité à ±10²⁷, soit ±1 µm. Les découpes précédentes peuvent garder leur champ `offset_qm`, `offset_rm`, `offset_ym`, `offset_zm`, `offset_am` ou `offset_fm`. Une découpe accepte un seul décalage. Pour espacer des fentes très proches, garder la même face, les mêmes coordonnées barycentriques et le même angle puis changer ce décalage. Lors d’une correction par script, conserver les entrées protégées.

### Précision des décalages

Une distance de 1 µm représente 10²⁷ pas de 0,001 qm et dépasse la capacité d’un entier sur 64 bits. Dans `offset_subqm`, employer une chaîne de chiffres décimaux pour couvrir toute la plage. Écrire par exemple `"999999999999999999999999498"` ou `"-999999999999999999999499998"`. Écrire les chiffres sans zéro initial. Seul le signe moins est admis. Écrire zéro sous la forme `"0"`, sans signe. Le moteur accepte également les petits entiers JSON. Une décimale ou un exposant dans ce champ est refusé pour éviter un arrondi silencieux.

Dans le [test automatisé](tests/visit_subquectometre.py), les décalages `"999999999999999999999999498"` et `"999999999999999999999999496"` diffèrent de 0,002 qm. La paire négative reproduit le même espacement. Pour les deux paires, le contrôle vérifie les valeurs après enregistrement et réouverture, puis la position des fentes qui restent après le colmatage sélectif.
