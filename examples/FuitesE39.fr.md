# Confluence · Contrôle des fuites jusqu’à 10⁻³⁹ m

**MeshShade · Lot 33**  |  [Contrôle de la coque](Recette/ControleE39.json)  |  [Loupe de F8](Recette/CarreSaisiE39.png)  |  [Visite et collisions](Recette/e39fuites.json)

Le contrôle du projet livré ne relève aucun contour de fuite sur les 339 modules de doublage. Les neuf entrées restent libres. Après obturation virtuelle des accès volontaires, aucun des 17 témoins intérieurs n’est exposé. Les défauts d’essai ont été créés sur des copies.

Le pas minimal est de **10⁻³⁹ m**, soit **0,000000001 qm**. La tolérance de rapprochement des sommets et des sondes vaut 10⁻⁴¹ m. Ces valeurs concernent les calculs locaux sur le doublage. La précision des données d’origine reste celle des maillages fournis. Le contrôle ne mesure aucun débit et ne certifie pas la tenue en pression.

## Examiner et corriger une fente

Extraire le dossier complet sous Windows, puis lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite et le contrôle de coque fonctionnent sans Python.

1. Appuyer sur **F8** et ouvrir **Coque → Fentes**. Le compteur indique le nombre de contours résiduels du doublage. Pour un panneau manquant, ouvrir **Joints de coque**.
2. Pour un essai, sélectionner **hull.0137**, rouvrir **Fentes**, régler les deux champs puis choisir **Découper une fente d’essai**. Cette commande modifie la géométrie.
3. Rouvrir **Fentes**. **Suivante** parcourt les défauts. La loupe montre les arêtes mesurées à la même échelle sur les deux axes. Les extrémités d’une [longue fente](Recette/DiagnosticE39.png) peuvent sortir du cadre. **Localiser** centre le plan sur le défaut.
4. **Colmater** retire les découpes associées au contour sélectionné. Si une même découpe déborde des deux côtés d’un évent, ses deux bords sont réparés ensemble. **Colmater ce panneau** retire toutes les découpes non protégées du module sélectionné.
5. Pour réserver une ouverture, choisir **Protéger**. Le passage reste ouvert dans la géométrie de la visite. **Gérer les passages réservés → Libérer** permet de retirer cette protection. Un écart sans découpe associée demande d’examiner la déformation du module.
6. L’édition, l’annulation et le rétablissement actualisent les collisions et le guidage. Avant de sauvegarder avec **Ctrl+S**, colmater ou annuler les découpes d’essai. Lancer ensuite **Verifier-Coque.cmd**. Le compte rendu `Controle-Coque.json` est enregistré à côté du lanceur. Le dossier `Recette` conserve les résultats de la livraison.

### Valeurs à saisir dans F8

Les deux champs utilisent le quectomètre (qm). Pour essayer le seuil minimal, saisir `0.000000001` dans chaque champ en utilisant le point décimal.

| Découpe | Largeur (qm) | Longueur (qm) |
|---|---:|---:|
| Carré de 10⁻³⁹ m de côté | `0.000000001` | `0.000000001` |
| Fente de 10⁻³⁹ m sur 120 mm | `0.000000001` | `1.2e+29` |
| Réglage initial de 100 pas sur 120 mm | `0.0000001` | `1.2e+29` |
| Carré de 10⁻³⁶ m de côté | `0.000001` | `0.000001` |

## Résultats sur la station

| Géométrie contrôlée | Témoins exposés sur la grille de 1 m | Après contrôle local |
|---|---:|---:|
| [Projet livré](Recette/ControleE39.json) | 0 sur 17 | 0 sur 17 |
| [Fente oblique de 10⁻³⁹ m sur 120 mm](Recette/UnE39metre.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 10⁻³⁹ m de côté](Recette/TrouCarreE39.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 10⁻³⁶ m du lot 32](Recette/Format37/TrouCarreE36.json) | 0 sur 17 | 17 sur 17 |
| [Deux fuites d’un pas au bord d’un évent de trois pas](Recette/EventE39.json) | 0 sur 17 | 17 sur 17 |
| [Bords colmatés et évent conservé](Recette/EventConserveE39.json) | 0 sur 17 | 0 sur 17 |
| [Géométrie initiale rétablie](Recette/RepareE39.json) | 0 sur 17 | 0 sur 17 |

L’[essai de seuil](Recette/SeuilE39.json) place quatre trous carrés d’un pas et deux évents carrés protégés près des limites de ±1 µm. Il retrouve quatre liaisons d’air, puis deux, puis aucune après les deux colmatages. Chaque trou mesuré a une aire de 10⁻⁷⁸ m². L’essai vérifie également que le moteur refuse une largeur ou une hauteur égale à la valeur en double précision immédiatement inférieure au minimum, sans modifier le projet.

Le contrôle a retrouvé [dix fentes sur cinq modules](Recette/DixFentesE39.json) de 1, 2, 5, 7, 10, 25, 100, 150, 500 et 999 pas. Les sondes d’air ont détecté cinq liaisons locales à travers l’assemblage. Les cinq autres défauts géométriques restent signalés.

À la proue, à X = 539,36 m, un seul pas sépare les fentes de 5 et 7 pas. Le [colmatage sélectif](Recette/ColmatageE39.json) ferme celle de 5 pas et conserve celle de 7 pas. Une fois les autres fuites corrigées, le [contrôle final](Recette/OuverturesE39.json) retrouve la porte, deux découpes protégées de 3 et 50 pas et les neuf entrées libres.

Sur **hull.0137**, les centres de [trois fentes](Recette/PositionsLocalesE39.json) distants de deux pas ont la même position globale après arrondi. Le [numéro de découpe et le décalage signé](Recette/DecalageE39.png) permettent de les distinguer dans F8. Après [fermeture de la fente centrale](Recette/PositionCentraleRepareeE39.json), le contrôle vérifie la position des deux autres. Une fois les trois fentes colmatées, [l’évent volontaire reste protégé](Recette/PositionReserveeE39.json).

### Ouvertures, historique et sauvegarde

- Le [test du carré dans F8](Recette/SauvegardeE39.json) vérifie que les deux dimensions valent toujours 10⁻³⁹ m après **Ctrl+S** et réouverture. Après réparation et deuxième sauvegarde, le [rapport final](Recette/CarreFinalE39.json) est identique au contrôle du projet livré.
- Le [test de protection](Recette/ProtectionE39.json) part de trois découpes d’un pas dont celle du milieu est réservée. Il protège une voisine et colmate l’autre dans F8. Après réouverture, les deux ouvertures volontaires conservent leurs décalages exacts. Le [contrôle de la coque sauvegardée](Recette/EventsSauvesE39.json) ne signale plus de fuite.
- L’[essai aux deux limites du décalage](Recette/DecalagesExtremesE39.json) place quatre fentes obliques d’un pas près de deux évents de 10⁻³⁶ et 10⁻³³ m, centrés à +1 µm et −1 µm sur un axe incliné de 32°. Après [la première correction](Recette/ColmatageExtremesE39.json), une fente reste de chaque côté. Après [la seconde](Recette/EventsExtremesE39.json), les deux évents restent protégés et les sondes ne détectent plus de liaison d’air parasite.
- Dans la [vue de F8](Recette/BordsLimitesE39.png), le décalage en qm s’affiche avec neuf décimales. **Colmater ce panneau** supprime les quatre fentes. L’[essai de l’historique](Recette/LimitesF8E39.json) vérifie que l’annulation les rétablit et que le rétablissement les referme en conservant les deux évents.
- L’[essai à pleine capacité](Recette/PanneauCompletE39.json) place douze fentes et quatre évents protégés sur une seule face. Chaque découpe mesure un pas et laisse un pas de matière jusqu’à la suivante. Le premier colmatage ferme une fente sur deux, le deuxième ferme les six restantes. Le contrôle est répété à l’autre limite du décalage en inversant l’ordre des découpes.

### Collisions et trajets

Vers la Vigie, l’ajout et le retrait d’une fente de 10⁻³⁸ m conservent les cellules piétonnes et le trajet actif. Une ouverture de 90 cm sur le même module modifie six cellules au niveau −40 m. Le trajet est recalculé à l’ouverture, à la fermeture, à l’annulation et au rétablissement. Les [contrôles en visite](Recette/e39fuites.json) comparent les masques synchronisés à une reconstruction complète.

La [vérification du réseau](Recette/controle.json) couvre 231 destinations, 330 couples de départ et d’arrivée, 21 niveaux et 16 ascenseurs. Le trajet vers la [Vigie](Recette/Vigie.png) atteint +85,5 m. Les [27 gabarits](Recette/Gabarits.json) couvrent les accès piétons et les voies de vol des trois bras et des portiques.

## Portée de la mesure

Les découpes, les contours et les sondes d’air utilisent les coordonnées locales du panneau. Chaque coordonnée conserve trois nombres en double précision, la valeur principale et deux résidus d’arrondi successifs. Les axes de découpe sont rendus orthogonaux avant le calcul des intersections. Cette précaution permet de distinguer des bords que la conversion en coordonnées globales arrondirait au même point.

Le champ `max_joint_m` indique l’écart entre les positions proposées par les modules avant leur raccordement. Les triangles adjacents partagent ensuite un même sommet. Le contrôle des fentes porte sur la géométrie ainsi raccordée.

Le contrôle compare les arêtes orientées des triangles produits avec celles du doublage de référence et annule les intervalles communs après subdivision aux jonctions. Une largeur projetée dans le plan du contour peut différer de la largeur locale sur une surface très courbe. L’affichage 3D à hauteur humaine utilise des sommets en simple précision. Pour examiner ces très petits écarts, utiliser la loupe de F8.

Le contrôle d’air obture virtuellement les seuls passages déclarés volontaires. En complément de la grille de 1 m, des sondes cherchent deux segments libres de part et d’autre du centre d’un contour fermé. Le contrôle teste au plus 64 contours par passage et signale aussi les défauts non sondés. Une fuite sinueuse peut échapper aux sondes. La grille de circulation conserve son pas de 25 cm.

## Format du projet et automatisation

Le format 38 utilise un pas de `1e-39` m dans le champ `cut_step_m` du doublage. Le moteur refuse d’ouvrir un fichier dont le pas ne correspond pas à la version indiquée. Le projet livré provient d’une copie du lot 32. Les [formats 26 à 37](Recette/Compatibilite.json) conservent leurs seuils. Pour générer une autre copie, indiquer à `examples/build_e39.py` le fichier du lot 32 et une destination inutilisée en `.meshshade`.

Le script de conversion multiplie par 1 000 les valeurs `offset_steps` du format 37, y compris celles des découpes protégées. Un pas du format 37 correspond à 1 000 pas du format 38. Les autres unités de décalage sont conservées. L’[essai de conversion](Recette/MigrationE39.json) vérifie que les trois défauts conservent leurs positions, puis que les trois évents restent protégés après le colmatage, la sauvegarde et la réouverture.

L’API `walk.seal` donne la dimension minimale `minimum_cut_m` et les faces de référence pour un `id`. L’API `walk.wall` remplace la liste `lining_cuts` du module avec la révision courante. Chaque entrée précise la face, les coordonnées barycentriques `u` et `v`, les dimensions en mètres, l’angle en degrés et le booléen `protected`. Lors d’une correction par script, conserver les entrées protégées.

### Décalages sans perte de chiffres

Pour placer deux découpes très proches, garder la même face, les mêmes coordonnées barycentriques et le même angle puis changer `offset_steps`. Cet entier signé déplace le centre sur l’axe de largeur après rotation. Un pas vaut 10⁻³⁹ m. Le décalage maximal est de ±10³³ pas, soit ±1 µm. Les anciennes découpes peuvent garder `offset_subqm`, `offset_qm`, `offset_rm`, `offset_ym`, `offset_zm`, `offset_am` ou `offset_fm`. Une découpe accepte un seul champ de décalage.

Employer une chaîne décimale pour les grands entiers. Le moteur refuse le signe plus, les zéros initiaux, le zéro négatif, les décimales et les exposants dans la chaîne. Les petits entiers JSON sont aussi acceptés. Dans le [test des limites](tests/visit_yoctometre.py), les décalages `"999999999999999999999999999999498"` et `"999999999999999999999999999999496"` diffèrent de deux pas. Une conversion préalable en double précision perdrait cet espacement.

Dans `fine_gaps`, les champs `width_steps`, `length_steps` et `area_steps2` donnent les dimensions en pas et l’aire en pas carrés. Les champs en qm restent disponibles. `outline_um` est en micromètres et `point` donne la position globale arrondie en mètres. Pour deux points d’origine commune `origin_m`, soustraire les composantes correspondantes de `local_m` puis ajouter les différences de `local_residual_m` et `local_tail_m` avant la conversion en pas. Le champ `air_link` signale une liaison locale détectée. Les champs `exposed_coarse` et `exposed_after` donnent les deux comptages de témoins.

## Reproduire les essais

Exécuter les commandes suivantes dans PowerShell depuis le dossier extrait. Les scripts de recette utilisent Python 3 et NumPy.

```powershell
.\Verifier-Coque.cmd --auto
python -B tests/visit_e39.py MeshShade.exe Projet/Confluence.meshshade Verification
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
python -B tests/visit_sanitation.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Verification
```

Pour répéter le contrôle de migration et la [recette au format 37](Recette/Format37/e36fuites.json), indiquer le chemin du projet précédent. Les commandes ci-dessous supposent que les dossiers des lots 32 et 33 sont voisins.

```powershell
$ancien = '..\FuitesE36-Lot32\Projet\Confluence.meshshade'
python -B tests/visit_e36.py MeshShade.exe $ancien Verification/Format37
python -B tests/visit_e39.py MeshShade.exe Projet/Confluence.meshshade Verification --previous $ancien
```
