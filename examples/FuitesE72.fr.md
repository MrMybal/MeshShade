# Confluence · Contrôle des fuites jusqu’à 10⁻⁷² m

**MeshShade · Lot 44**  |  [Contrôle de la coque](Recette/ControleE72.json)  |  [Loupe de F8](Recette/CarreSaisiE72.png)  |  [Visite et collisions](Recette/e72fuites.json)

Le contrôle du projet livré ne relève aucun contour de fuite sur les 339 modules de doublage. Les neuf entrées restent libres. Après obturation virtuelle des accès volontaires, aucun des 17 témoins intérieurs n’est exposé. Les défauts d’essai ont été créés sur des copies.

Le [bilan de recette](Recette/BilanLot44.json) réunit les contrôles du projet livré et les résultats des essais sur copies. Le fichier du lot 43 est conservé séparément.

Le pas minimal est de **10⁻⁷² m**, soit **0,000000000000000000000000000000000000000001 qm**. La tolérance de rapprochement des sommets et des sondes vaut 10⁻⁷⁴ m. Ces valeurs concernent les calculs locaux sur le doublage. La précision des données d’origine reste celle des maillages fournis. Le contrôle ne mesure aucun débit et ne certifie pas la tenue en pression.

## Examiner et corriger une fente

Extraire le dossier complet sous Windows, puis lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite et le contrôle de coque fonctionnent sans Python.

1. Appuyer sur **F8** et ouvrir **Coque → Fentes**. Le panneau indique la tolérance en mètres. Le compteur indique le nombre de contours résiduels du doublage. Pour un panneau manquant, ouvrir **Joints de coque**.
2. Pour un essai, sélectionner **hull.0137**, rouvrir **Fentes**, régler les deux champs puis choisir **Découper une fente d’essai**. Cette commande modifie la géométrie.
3. Rouvrir **Fentes**. **Suivante** parcourt les défauts. La loupe montre les arêtes mesurées à la même échelle sur les deux axes. Les extrémités d’une [longue fente](Recette/DiagnosticE72.png) peuvent sortir du cadre. **Localiser** centre le plan sur le défaut.
4. **Colmater** retire les découpes associées au contour sélectionné. Si une même découpe déborde des deux côtés d’un évent, ses deux bords sont réparés ensemble. **Colmater ce panneau** retire toutes les découpes non protégées du module sélectionné.
5. Pour réserver une ouverture, choisir **Protéger**. Le passage reste ouvert dans la géométrie de la visite. Le [menu des passages réservés](Recette/PassageReserveE72.png) indique la face et la largeur. **Libérer** retire la protection. Un écart sans découpe associée demande d’examiner la déformation du module.
6. L’édition, l’annulation et le rétablissement actualisent les collisions et le guidage. Avant de sauvegarder avec **Ctrl+S**, colmater ou annuler les découpes d’essai. Lancer ensuite **Verifier-Coque.cmd**. Le compte rendu `Controle-Coque.json` est enregistré à côté du lanceur. Le dossier `Recette` conserve les résultats de la livraison.

### Valeurs à saisir dans F8

Les deux champs utilisent le quectomètre (qm). Les résultats s’affichent en mètres dans le panneau. Pour [essayer le seuil minimal](Recette/SaisieE72.png), saisir `1e-42` ou `0.000000000000000000000000000000000000000001` dans chaque champ. La loupe affiche cette dimension sous la forme `1.000e-72 m`. À cette échelle, un clic sur **+** ajoute un pas de 10⁻⁷² m. Le bouton **−** s’arrête au minimum. Les [essais des réglages dans F8](Recette/ReglagesE72.json) vérifient chacun des deux champs sur des carrés d’un pas et sur des rectangles d’un pas par deux.

| Découpe | Largeur (qm) | Longueur (qm) |
|---|---:|---:|
| Carré de 10⁻⁷² m de côté | `0.000000000000000000000000000000000000000001` | `0.000000000000000000000000000000000000000001` |
| Fente de 10⁻⁷² m sur 120 mm | `0.000000000000000000000000000000000000000001` | `1.2e+29` |
| Réglage initial de 100 pas sur 120 mm | `0.0000000000000000000000000000000000000001` | `1.2e+29` |
| Carré de 10⁻⁶⁹ m de côté | `0.000000000000000000000000000000000000001` | `0.000000000000000000000000000000000000001` |

## Résultats sur la station

| Géométrie contrôlée | Témoins exposés sur la grille de 1 m | Après contrôle local |
|---|---:|---:|
| [Projet livré](Recette/ControleE72.json) | 0 sur 17 | 0 sur 17 |
| [Fente oblique de 10⁻⁷² m sur 120 mm](Recette/UnE72metre.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 10⁻⁷² m de côté](Recette/TrouCarreE72.json) | 0 sur 17 | 17 sur 17 |
| [Carré de 10⁻⁶⁹ m du lot 43](Recette/Format48/TrouCarreE69.json) | 0 sur 17 | 17 sur 17 |
| [Deux fuites d’un pas au bord d’un évent de trois pas](Recette/EventE72.json) | 0 sur 17 | 17 sur 17 |
| [Bords colmatés et évent conservé](Recette/EventConserveE72.json) | 0 sur 17 | 0 sur 17 |
| [Géométrie initiale rétablie](Recette/RepareE72.json) | 0 sur 17 | 0 sur 17 |

L’[essai sur les 339 modules](Recette/ModulesE72.json) utilise une copie de la station. Sur la première face de chaque module, il place un trou carré de 10⁻⁷² m de côté près d’un évent protégé de même taille. Un pas de matière les sépare. Le contrôle procède par groupes de 64 modules au maximum pour sonder chaque contour. Sur les 339 trous détectés, les sondes trouvent 43 liaisons d’air locales. Après chaque série, le script retire uniquement les découpes signalées, enregistre le projet et le rouvre. À la fin, les 339 évents d’essai sont intacts et aucun défaut ne subsiste.

L’[essai de seuil](Recette/SeuilE72.json) place quatre trous carrés d’un pas et deux évents carrés protégés près des limites de ±1 µm. Il retrouve quatre liaisons d’air, puis deux, puis aucune après les deux colmatages. Chaque trou a une aire nominale de 10⁻¹⁴⁴ m². L’essai vérifie également que le moteur refuse une largeur ou une hauteur égale à la valeur en double précision immédiatement inférieure au minimum, sans modifier le projet.

L’[essai à six orientations](Recette/RotationsE72.json) place six paires de découpes sur la même face, à 0°, 17°, 45°, 73°, 90° et 132°. Chaque paire associe un trou carré d’un pas à un évent protégé de même taille. Un pas de matière les sépare. Le contrôle retrouve six liaisons d’air, puis trois et enfin aucune après les deux réparations. Les six évents et les neuf accès restent libres après chaque sauvegarde et réouverture.

L’[essai de changement d’origine](Recette/OriginesE72.json) réordonne neuf découpes réparties en trois groupes sur la même face. Chaque groupe comprend deux fentes et un évent protégé. Le contrôle recompose les positions en mètres avec 108 chiffres de précision. Sur dix comparaisons après changement d’origine ou réparation, le plus grand déplacement mesuré pour une fente conservée vaut 5,11 × 10⁻²⁵ pas. Quand il ne subsiste qu’un contour sans liaison d’air détectée, aucun témoin n’est exposé mais la coque reste signalée en défaut. Seule la dernière correction valide la coque et conserve les trois évents.

Le contrôle a retrouvé [dix fentes sur cinq modules](Recette/DixFentesE72.json) de 1, 2, 5, 7, 10, 25, 100, 150, 500 et 999 pas. Les sondes d’air ont détecté cinq liaisons locales à travers l’assemblage. Les cinq autres défauts géométriques restent signalés.

À la proue, à X = 539,36 m, un seul pas sépare les fentes de 5 et 7 pas. Le [colmatage sélectif](Recette/ColmatageE72.json) ferme celle de 5 pas et conserve celle de 7 pas. Une fois les autres fuites corrigées, le [contrôle final](Recette/OuverturesE72.json) retrouve la porte, deux découpes protégées de 3 et 50 pas et les neuf entrées libres.

Sur **hull.0137**, les centres de [trois fentes](Recette/PositionsLocalesE72.json) distants de deux pas ont la même position globale après arrondi. Le [numéro de découpe et le décalage signé](Recette/DecalageE72.png) permettent de les distinguer dans F8. Après [fermeture de la fente centrale](Recette/PositionCentraleRepareeE72.json), le contrôle vérifie la position des deux autres. Une fois les trois fentes colmatées, [l’évent volontaire reste protégé](Recette/PositionReserveeE72.json).

### Ouvertures, historique et sauvegarde

L’[essai sur les quatre bords d’un évent](Recette/QuatreBordsE72.json) utilise une ouverture carrée protégée de trois pas de côté, inclinée à 32°. Quatre découpes débordent de l’évent, chacune sur un carré d’un pas de côté. Dans F8, **Suivante** puis **Colmater** retirent la deuxième découpe signalée. Après sauvegarde et réouverture, les [trois autres fuites](Recette/BordChoisiE72.png) restent détectables. **Colmater ce panneau** les ferme. L’annulation les rétablit et le rétablissement les referme. Une nouvelle sauvegarde puis une réouverture confirment que seul l’évent initial subsiste. Les dix contrôles de la visite retrouvent le trajet vers la Vigie et les mêmes collisions.

- Le [test du carré dans F8](Recette/SauvegardeE72.json) vérifie que les deux dimensions valent toujours 10⁻⁷² m après **Ctrl+S** et réouverture. Après réparation et deuxième sauvegarde, le [rapport final](Recette/CarreFinalE72.json) est identique au contrôle du projet livré.
- Le [test de protection](Recette/ProtectionE72.json) part de trois découpes d’un pas dont celle du milieu est réservée. Il protège une voisine et colmate l’autre dans F8. Après réouverture, les deux ouvertures volontaires conservent leurs décalages exacts. Le [contrôle de la coque sauvegardée](Recette/EventsSauvesE72.json) ne signale plus de fuite.
- L’[essai aux deux limites du décalage](Recette/DecalagesExtremesE72.json) place quatre fentes obliques d’un pas près de deux évents de 10⁻⁶⁹ et 10⁻⁶⁶ m, centrés à +1 µm et −1 µm sur un axe incliné de 32°. Après [la première correction](Recette/ColmatageExtremesE72.json), une fente reste de chaque côté. Après [la seconde](Recette/EventsExtremesE72.json), les deux évents restent protégés et les sondes ne détectent plus de liaison d’air parasite.
- Dans la [vue de F8](Recette/BordsLimitesE72.png), le décalage en qm s’affiche avec quarante-deux décimales. **Colmater ce panneau** supprime les quatre fentes. L’[essai de l’historique](Recette/LimitesF8E72.json) vérifie que l’annulation les rétablit et que le rétablissement les referme en conservant les deux évents.
- L’[essai à pleine capacité](Recette/PanneauCompletE72.json) place douze fentes et quatre évents protégés sur une seule face. Chaque découpe mesure un pas et laisse un pas de matière jusqu’à la suivante. Le premier colmatage ferme une fente sur deux, le deuxième ferme les six restantes. Le contrôle est répété à l’autre limite du décalage en inversant l’ordre des découpes.

### Collisions et trajets

Dans l’[essai de circulation sur les 339 modules](Recette/CirculationE72.json), chaque série commence avec le guidage vers la Vigie. Le test compare la grille synchronisée avec une reconstruction complète avant les découpes, après leur création et après le colmatage. Les 18 comparaisons concordent. Les trous et les évents de 10⁻⁷² m ne changent aucune cellule et laissent le trajet actif.

L’[essai des trois bras](Recette/BrasE72.json) ouvre une porte protégée dans le noyau, puis place un évent et une fente de 10⁻⁷² m sur chacun des bras. Il répare le deuxième bras, annule et rétablit la correction, puis colmate les deux autres. Le nombre de défauts passe de 3 à 2, revient à 3, puis descend à 2, 1 et 0. Le [contrôle après réouverture](Recette/BrasColmatesE72.json) confirme la conservation des trois évents et de la porte.

Le contrôle des bras tournés à 120° et 240° vérifie le correctif du lot 41. Modifier le seul doublage laisse les sommets de la coque extérieure en place. Pendant l’essai, seule la porte de 90 cm modifie la grille de circulation. Les six modifications suivantes conservent le trajet vers la Vigie.

L’[essai des deux montants](Recette/MontantsE72.json) protège un passage de 90 cm de large et 3 m de haut au niveau −40 m. Deux découpes décalées en sens opposés débordent chacune de 10⁻⁷² m sur 25 cm de hauteur. Les sondes repèrent [deux liaisons d’air](Recette/MontantsOuvertsE72.json). Après le [colmatage des montants](Recette/PassageColmateE72.json), les deux liaisons disparaissent et le passage reste praticable. Le test vérifie les collisions et le trajet actif après chaque correction, puis les collisions après sauvegarde et réouverture.

L’[essai de réparation dans F8](Recette/PassageF8E72.json) ajoute un évent réservé sur ce même module. Avec le guidage vers la Vigie actif, **Colmater** ferme un des deux défauts puis **Colmater ce panneau** ferme le second. L’annulation et le rétablissement conservent les deux ouvertures. Après sauvegarde et [réouverture de la visite](Recette/ReprisePassageE72.png), une nouvelle demande de guidage vers la Vigie retrouve les six cellules praticables et la même distance restante. Le [rapport de coque](Recette/PassageEtEventE72.json) confirme que les deux découpes sont protégées.

Vers la Vigie, l’ajout et le retrait de fentes de 10⁻⁷² m et de 10⁻⁷¹ m conservent les cellules piétonnes et le trajet actif. Une ouverture de 90 cm sur le même module modifie six cellules au niveau −40 m. Le trajet est recalculé à l’ouverture, à la fermeture, à l’annulation et au rétablissement. Les [contrôles en visite](Recette/e72fuites.json) comparent les masques synchronisés à une reconstruction complète.

La [vérification du réseau](Recette/controle.json) couvre 231 destinations, 330 couples de départ et d’arrivée, 21 niveaux et 16 ascenseurs. Le trajet vers la [Vigie](Recette/Vigie.png) atteint +85,5 m. Les [27 gabarits](Recette/Gabarits.json) couvrent les accès piétons et les voies de vol des trois bras et des portiques.

## Portée de la mesure

Les découpes, les contours et les sondes d’air utilisent les coordonnées locales du panneau. Chaque coordonnée conserve six nombres en double précision, la valeur principale et cinq résidus d’arrondi successifs. Le calcul conserve le dernier résidu quand il ajoute au centre du panneau un déplacement incliné proche de ±1 µm. Il peut ainsi distinguer deux décalages consécutifs après cette addition. Le moteur calcule la normale à partir des arêtes du triangle, puis projette l’axe de découpe sur cette face avant de déplacer le centre. Cette opération évite de déformer les distances sur un panneau incliné.

Un [contrôle indépendant des positions](Recette/PrecisionE72.json) recompose les centres à partir des six composantes enregistrées. Il utilise un calcul décimal à 116 chiffres et compare 169 distances aux écarts attendus entre les décalages entiers. Il vérifie aussi la position des 14 centres restants après un premier colmatage. L’écart maximal mesuré vaut 2,96 × 10⁻²⁵ pas sur les distances et 2,45 × 10⁻²⁴ pas sur les centres conservés. Le seuil de validation est de 10⁻¹² pas.

L’[essai de lecture des six composantes](Recette/DistancesE72.json) compare trois paires de fentes dans deux repères successifs. Les centres d’une même paire sont distants de quatre pas. Une lecture qui omet le dernier résidu donne un écart maximal de 3,44 × 10⁻¹⁰ pas. Avec les six composantes, l’écart maximal vaut 9,27 × 10⁻²⁶ pas. Ces valeurs mesurent l’erreur de reconstruction numérique sur ces six distances.

Sur six des contours conservés, le nombre de segments change après le retrait d’une fente voisine. Pour calculer le centre du contour, le moteur pondère le milieu de chaque segment par sa longueur. Dans ce calcul, il affine à chaque itération la racine carrée et le diviseur qui sert à la corriger. Une arête subdivisée conserve ainsi son poids total. Le tableau `changed_subdivisions` du rapport donne les décalages signés, le nombre de segments avant et après, et le déplacement mesuré pour chaque centre.

Le champ `max_joint_m` indique l’écart entre les positions proposées par les modules avant leur raccordement. Les triangles adjacents partagent ensuite un même sommet. Le contrôle des fentes porte sur la géométrie ainsi raccordée.

Le contrôle compare les arêtes orientées des triangles produits avec celles du doublage de référence et annule les intervalles communs après subdivision aux jonctions. Une largeur projetée dans le plan du contour peut différer de la largeur locale sur une surface très courbe. L’affichage 3D à hauteur humaine utilise des sommets en simple précision. Pour examiner ces très petits écarts, utiliser la loupe de F8. Le seuil de 10⁻⁷² m s’applique aux découpes modélisées localement. Un écart déjà perdu dans les coordonnées du maillage importé ne peut pas être reconstitué.

Le contrôle d’air obture virtuellement les seuls passages déclarés volontaires. En complément de la grille de 1 m, des sondes cherchent deux segments libres de part et d’autre du centre d’un contour fermé. Le contrôle teste au plus 64 contours par passage et signale aussi les défauts non sondés. Une fuite sinueuse peut échapper aux sondes. La grille de circulation conserve son pas de 25 cm.

## Format du projet et automatisation

Le format 49 utilise un pas de `1e-72` m dans le champ `cut_step_m` du doublage. Le moteur refuse d’ouvrir un fichier dont le pas ne correspond pas à la version indiquée. Le projet livré provient d’une copie du lot 43. Les [formats 26 à 48](Recette/Compatibilite.json) conservent leurs seuils. Pour générer une autre copie, indiquer à `examples/build_e72.py` le fichier du lot 43 et une destination inutilisée en `.meshshade`.

Le script de conversion multiplie par 1 000 les valeurs `offset_steps` du format 48, dans les panneaux d’origine et leurs modifications, y compris les découpes protégées. Un pas du format 48 correspond à 1 000 pas du format 49. Les autres unités de décalage sont conservées. L’[essai de conversion](Recette/MigrationE72.json) vérifie que les trois défauts conservent leurs positions, puis que les trois évents restent protégés après le colmatage, la sauvegarde et la réouverture.

L’[essai de réparation après conversion](Recette/EventsMigresE72.json) place deux évents protégés de 10⁻⁶⁹ m de large sur 120 mm de long dans une copie du format 48. Ils sont inclinés de 32° et proches des décalages limites de ±1 µm. Après passage au format 49, deux découpes de même taille que chaque évent débordent de 10⁻⁷² m sur ses bords opposés. Les sondes retrouvent quatre liaisons d’air, puis deux, puis aucune après réparation. La vérification des découpes enregistrées après chaque réouverture confirme que les deux évents conservent leurs dimensions et leurs décalages.

L’API `walk.seal` donne la dimension minimale `minimum_cut_m` et les faces de référence pour un `id`. L’API `walk.wall` remplace la liste `lining_cuts` du module avec la révision courante. Chaque entrée précise la face, les coordonnées barycentriques `u` et `v`, les dimensions en mètres, l’angle en degrés et le booléen `protected`. Lors d’une correction par script, conserver les entrées protégées.

### Décalages sans perte de chiffres

Pour placer deux découpes très proches, garder la même face, les mêmes coordonnées barycentriques et le même angle puis changer `offset_steps`. Cet entier signé déplace le centre sur l’axe de largeur après rotation. Un pas vaut 10⁻⁷² m. Le décalage maximal est de ±10⁶⁶ pas, soit ±1 µm. Les anciennes découpes peuvent garder `offset_subqm`, `offset_qm`, `offset_rm`, `offset_ym`, `offset_zm`, `offset_am` ou `offset_fm`. Une découpe accepte un seul champ de décalage.

Employer une chaîne décimale pour les grands entiers. Le moteur refuse le signe plus, les zéros initiaux, le zéro négatif, les décimales et les exposants dans la chaîne. Les petits entiers JSON sont aussi acceptés. Dans le [test des limites](tests/visit_yoctometre.py), les décalages `"999999999999999999999999999999999999999999999999999999999999999498"` et `"999999999999999999999999999999999999999999999999999999999999999496"` diffèrent de deux pas. Une conversion préalable en double précision perdrait cet espacement.

Dans `fine_gaps`, les champs `width_steps`, `length_steps` et `area_steps2` donnent les dimensions en pas et l’aire en pas carrés. Les champs en qm restent disponibles. `outline_um` est en micromètres et `point` donne la position globale arrondie en mètres. Pour deux points d’origine commune `origin_m`, soustraire les composantes correspondantes de `local_m` puis ajouter les différences de `local_residual_m`, `local_tail_m`, `local_guard_m`, `local_extra_m` et `local_remainder_m` avant la conversion en pas. Le champ `local_extra_m` existe depuis le format 43 et `local_remainder_m` depuis le format 48. Pour lire les formats précédents, compter les composantes absentes comme nulles. Le champ `air_link` signale une liaison locale détectée. Les champs `exposed_coarse` et `exposed_after` donnent les deux comptages de témoins.

## Reproduire les essais

Exécuter les commandes suivantes dans PowerShell depuis le dossier extrait. Les scripts de recette utilisent Python 3.10 ou plus récent et NumPy.

```powershell
.\Verifier-Coque.cmd --auto
python -B tests/visit_e72.py MeshShade.exe Projet/Confluence.meshshade Verification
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

Pour répéter le contrôle de migration et la [recette au format 48](Recette/Format48/e69fuites.json), indiquer le chemin du projet précédent. Les commandes ci-dessous supposent que les dossiers des lots 43 et 44 sont voisins.

```powershell
$ancien = '..\FuitesE69-Lot43\Projet\Confluence.meshshade'
python -B tests/visit_e69.py MeshShade.exe $ancien Verification/Format48
python -B tests/visit_e72.py MeshShade.exe Projet/Confluence.meshshade Verification --previous $ancien
```
