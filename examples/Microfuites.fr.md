# Confluence · Fuites inférieures au mètre

**MeshShade · Lot 21**  |  [Rapport initial](Recette/EtancheiteFine.json)  |  [Essai à 1 mm](Recette/UnMillimetre.json)  |  [Mesures après réparation](Recette/Colmatage.json)

Extraire le dossier complet sur Windows puis lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite et le contrôle fonctionnent sans Python.

Le projet livré est une copie du lot 20 passée au format 26. Aucun défaut fin n’a été trouvé sur les panneaux en place à l’ouverture. Les fentes utilisées pour la recette ne sont pas enregistrées dans la livraison.

## Inspecter et colmater

1. Dans la visite, ouvrir **F8 → Coque → Fentes**. Le compteur indique les contours résiduels mesurés sur le doublage. Les panneaux entiers manquants relèvent du menu voisin **Joints de coque**.
2. Pour reproduire un défaut, sélectionner **hull.0137** dans la liste des modules et rouvrir **Fentes**. Laisser 10 mm sur 240 mm, puis cliquer sur **Découper une fente d’essai**. La découpe suit la face du panneau qui offre le plus de place.
3. Rouvrir **Fentes** et choisir **Localiser**. Le cercle rouge marque la position en plan. L’altitude est indiquée en mètres. Utiliser **Suivante** pour parcourir les défauts. La [vue de diagnostic](Recette/DiagnosticFin.png) donne les dimensions mesurées et les coordonnées de la fente d’essai de 1 mm.
4. **Colmater** retire les découpes à l’origine du contour sélectionné. **Colmater ce panneau** traite les découpes non protégées du module sélectionné. **Protéger** réserve le passage. Pour revenir sur cette décision, choisir **Gérer les passages réservés → Libérer** puis colmater si nécessaire. Les commandes **Annuler** et **Rétablir** restent disponibles.
5. Enregistrer avec **Ctrl+S** puis lancer **Verifier-Coque.cmd** pour vérifier l’ensemble de la station. Le lanceur écrit `Controle-Coque.json` à côté de l’exécutable. Les rapports d’origine restent dans `Recette`.

## Résultats

| Scénario | Grille de 1 m seule | Après analyse locale |
|---|---:|---:|
| [Lot 21 à l’ouverture](Recette/EtancheiteFine.json) | 0 témoin exposé sur 17 | 0 sur 17 |
| [Fente inclinée de 1 mm](Recette/UnMillimetre.json) | 0 sur 17 | 17 sur 17 |
| [Huit fentes sur cinq modules](Recette/FentesMultiples.json) | 0 sur 17 | 17 sur 17 |
| [Colmatage avec deux ouvertures conservées](Recette/OuverturesFines.json) | 0 sur 17 | 0 sur 17 |

La fente nominale de 1 mm mesure 1,002 mm sur le maillage. Après colmatage, le rapport est identique au rapport initial. Les huit largeurs nominales de 1, 5, 10, 20, 50, 80, 300 et 900 mm ont toutes été détectées avec un écart inférieur à 0,01 mm sur ces cas. Cinq contours présentent une liaison d’air locale. Pour les trois autres, le test local ne confirme pas de traversée de l’assemblage. Toute anomalie géométrique reste signalée.

La [recette de la visite](Recette/microfuites.json) vérifie séparément la géométrie, les collisions et le guidage. La fente de 900 mm au noyau modifie six cellules au niveau −40 m. Le trajet vers la Vigie se recalcule à la découpe et au colmatage. La fente de 1 mm conserve les mêmes cellules et le même trajet. Les masques synchronisés concordent avec une reconstruction complète. La porte en proue et le passage fin réservé dans le noyau restent ouverts après réparation, sauvegarde et réouverture.

Les [27 gabarits](Recette/Gabarits.json) couvrent les trois bras, les six quais et les trois portiques. Le [contrôle piéton](Recette/controle.json) vérifie 231 destinations, 330 couples de départ et d’arrivée, 21 niveaux et 16 ascenseurs. Il inclut la montée à la [Vigie](Recette/Vigie.png) à +85,5 m. Les recettes des [joints de coque](Recette/joints.json) et des [assemblages](Recette/assainissement.json) sont conservées.

## Interpréter le diagnostic

- Le contrôle compare les arêtes orientées des triangles de référence à celles du doublage réellement produit. Il subdivise les arêtes aux jonctions et annule les intervalles communs. La tolérance de rapprochement est de 0,15 mm. Les dimensions indiquées sont projetées dans le plan moyen du contour. Elles sont approximatives sur des raccords fortement courbes.
- Les passages volontaires sont fermés temporairement pendant le test d’air. Le calcul utilise uniquement les triangles réellement retirés pour chaque ouverture. Les obturateurs n’apparaissent ni dans la visite ni dans les collisions. Les neuf entrées de vol restent libres.
- `fine_gaps` contient les coordonnées, le module et les dimensions mesurées. Pour chaque contour fermé sondé, deux segments passent par son centre et rejoignent des cellules voisines. Un segment qui heurte un triangle de la coque, du doublage ou d’un obturateur est écarté. `air_link` indique si une liaison locale a été trouvée. La propagation depuis l’extérieur reprend ensuite à travers les liaisons validées. `exposed_coarse` et `exposed_after` donnent les deux comptages.
- Tous les contours géométriques résiduels font échouer le contrôle. Le calcul des chemins d’air locaux examine au plus 64 contours par passage. Un contour ouvert, une fente très sinueuse, des cavités non sondées ou un chemin indirect peuvent échapper aux segments locaux. Le test ne mesure ni pression ni débit. La largeur minimale d’essai dans l’éditeur est de 1 mm.

## Refaire les contrôles

Depuis le dossier extrait, sous PowerShell. Les scripts de recette nécessitent Python 3 et NumPy.

```powershell
.\MeshShade.exe --check-seal .\Projet\Confluence.walk .\Controle-Coque.json
python -B tests/visit_microleaks.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_seal_geometry.py Projet/Confluence.meshshade Gabarits.json
python -B tests/visit_seal.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_sanitation.py MeshShade.exe Projet/Confluence.meshshade Verification
```

Pour préparer une autre copie, indiquer à `examples/build_microleaks.py` le fichier du lot 20 et un chemin de destination libre en `.meshshade`. L’API `walk.seal` avec `id` expose les faces de référence. `walk.wall` avec `expected_revision` remplace la liste `lining_cuts` du module. Chaque entrée précise la face, les coordonnées barycentriques `u` et `v`, la largeur et la hauteur en mètres, l’angle en degrés et le booléen `protected`. Conserver les entrées protégées lors d’une correction par script.
