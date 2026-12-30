# Confluence · Édition de la topologie de coque

**MeshShade · Lot 17**  |  [Éditeur](Recette/Topologie.png)  |  [Arête libre](Recette/AreteLibre.png)  |  [Recette](Recette/topologie.json)  |  [Catalogue](Recette/catalogue_topologie.json)

Extraire le dossier complet sur Windows et lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Confluence.meshshade`, `Confluence.walk` et le dossier `Confluence.assets`. La visite et l’édition fonctionnent sans Python. La copie livrée reprend la géométrie intacte du lot 16.

## Subdiviser la proue et sculpter le nouveau sommet

1. Appuyer sur **F8**, choisir **Coque** et ouvrir la liste des modules. Rechercher `0428` puis sélectionner **hull.0428 / Proue niveau 01**.
2. Choisir **Modifier la topologie**. Dans **Faces**, saisir **2362** dans le champ **Face** et valider avec **Entrée**. Cliquer sur **Cadrer le point**. Le triangle du vitrage appartient à la pièce **631**. Ses sommets A, B et C portent les numéros 1523, 1524 et 1112.
3. Choisir **Diviser en trois**. Un sommet est placé au centre de la face et trois triangles remplacent celle-ci. Le module passe de 1 698 à 1 699 sommets et de 2 822 à 2 824 faces.
4. Cliquer sur **Sculpter le point 1698**, puis sur **−** à côté de X pour rentrer le vitrage de 10 cm. **Aperçu et profils** montre le résultat avec les courbes et les baies.
5. **Retour au plan** affiche les réglages de la coque et les passages libres. **F8** revient à la visite. **Annuler** et **Rétablir** parcourent les opérations. **Ctrl+S** enregistre dans le projet.

![Subdivision du triangle de la proue, avec le nouveau sommet 1698 et ses voisins](Recette/Topologie.png)

## Construire ou retirer une surface

Le panneau montre le maillage local avant profils et découpes. Faire glisser avec le bouton droit pour tourner, avec le bouton central pour décaler la vue. La molette zoome autour du curseur. Les vues **XY**, **XZ** et **YZ** aident à séparer les éléments superposés. **Rayons X** permet d’atteindre des sommets et arêtes masqués. Pour une face cachée, tourner la pièce ou entrer son numéro.

| Sélection | Ajouter ou subdiviser | Supprimer |
| --- | --- | --- |
| **Sommets** | Saisir X, Y, Z en mètres dans le repère du module. **Copier le point** reprend la position du point actif. Modifier les cotes, puis choisir **Ajouter le sommet**. | **Supprimer le sommet et ses faces** enlève les arêtes incidentes et leurs triangles. Les autres numéros restent stables. |
| **Arêtes** | Indiquer A et B puis choisir **Ajouter l’arête AB**. **Couper au milieu** partage une arête et toutes ses faces entre les deux demi-arêtes. Les faces utilisent le même nouveau sommet. | **Supprimer AB** enlève l’arête et les faces qui l’utilisent. Le panneau affiche leur nombre avant l’opération. |
| **Faces** | Choisir trois points distincts A, B et C, puis la pièce qui fournit le matériau. **Inverser B et C** change le sens de la future normale. **Ajouter la face** crée le triangle et complète ses arêtes. | **Supprimer la face** conserve son contour. Cliquer sur **Ajouter la face** pour refermer le trou avec les trois mêmes points. |

- En mode **Sommets**, les clics remplissent A, B et C dans l’ordre. Le bouton coloré désigne la prochaine case. Cliquer sur une lettre pour la réaffecter. Les numéros peuvent aussi être saisis au clavier avec **Entrée**. La valeur −1 indique une sélection vide.
- Une arête libre apparaît en turquoise. Elle peut servir à construire une face. Seules les surfaces participent à la géométrie physique. Pour remplacer une diagonale, supprimer l’arête commune aux deux triangles puis construire les deux faces de l’autre diagonale.
- **Topologie initiale** efface les opérations de topologie du module et les déplacements des points créés. Les décalages encore présents sur les sommets d’origine, les profils et les baies sont conservés. Pour retrouver un déplacement effacé avec son sommet, utiliser **Annuler**.
- Les identifiants sont locaux au module. Une suppression laisse un numéro vacant. Les autres exemplaires du même maillage conservent leurs propres réglages.

## Planchers, baies et guidage

**F7** modifie les contours des planchers. Avec **Suivre le plancher**, le module suit le déplacement de sa fixation près du bord. **F6** modifie les altitudes. Les nouvelles faces suivent ces changements comme les faces d’origine. Les planchers restent pilotés par leurs propres contours. Retirer un vitrage ne supprime pas le sol derrière lui.

Les baies découpent les surfaces dans le repère de référence. Les points créés sur leurs bords reprennent les déplacements interpolés de la sculpture. Les points de découpe et de cintrage restent pilotés par les ouvertures et les profils. Pour contrôler le passage, sélectionner une destination avec **M**, modifier la coque puis revenir à la visite avec **F8**. **Espace** lance la marche guidée.

### Reproduire le contrôle du Belvédère

Sur une copie intacte, rechercher `belvedere` avec **M** puis sélectionner **Belvédère**. Ouvrir la topologie de `hull.0428`. En mode **Sommets**, ajouter ces quatre points dans l’ordre. Les valeurs sont locales, en mètres.

| Sommet | X | Y | Z |
| --- | ---: | ---: | ---: |
| 1698 | −4,195 | −2,40 | −5,49 |
| 1699 | −4,195 | −2,40 | −1,98 |
| 1700 | −4,195 | 2,40 | −5,49 |
| 1701 | −4,195 | 2,40 | −1,98 |

1. En mode **Arêtes**, indiquer 1698 et 1701 puis ajouter AB. Cette arête seule laisse le passage libre.
2. En mode **Faces**, sélectionner la pièce 631. Ajouter les triangles **1698, 1700, 1701** puis **1698, 1701, 1699**. Le vitrage bloque l’accès à la destination.
3. Revenir au plan et choisir **+ Ouverture**. Laisser le centre à 50 %, la largeur à 2,40 m, la hauteur à 2,70 m et l’allège à zéro. Le guidage retrouve les **322,50 m** de marche.
4. Décocher **Ouverte** pour refermer la baie. Supprimer l’arête commune 1698–1701 pour retirer les deux nouveaux triangles. Les quatre arêtes restantes ne bloquent pas le trajet.

## Contrôles et limites

L’éditeur travaille sur des triangles. Il écarte les références supprimées, les doublons, les triangles dégénérés, les arêtes libres de longueur nulle et l’ajout d’une troisième face sur une même arête. Il protège les faces contre les retournements pendant la sculpture. Les trous volontaires et les arêtes libres sont autorisés. L’étanchéité et l’absence d’intersections entre faces éloignées restent à contrôler. Un module conserve au moins un sommet. Le format accepte jusqu’à 65 535 numéros de sommet et 4 096 opérations de topologie par module depuis sa dernière remise à zéro.

## Projet et automatisation

Le format 22 référence les maillages du lot 16 et enregistre les opérations par module. Pour convertir une copie d’un projet version 21, même déjà sculptée, utiliser un nouveau dossier et conserver le nom du fichier. Les anciens projets gardent leur version lors d’une sauvegarde ordinaire.

```powershell
python -B examples/build_topology.py ..\Sculpture-Lot16\Projet\Confluence.meshshade Copie\Confluence.meshshade
```

Dans une session SDK ayant ouvert la version 22, cet exemple divise une face et sculpte le sommet obtenu dans la même transaction.

```python
module = "hull.0428"
etat = client.invoke("walk.topology", id=module, start=2362, limit=1)
assert etat["triangles"][0]["face"] == 2362
client.invoke("walk.wall", expected_revision=etat["revision"], changes=[{
    "id": module,
    "topology": [{"op": "split_face", "face": 2362}],
    "sculpt": [{"vertex": etat["next_vertex"], "delta": [-0.1, 0, 0]}]
}])
```

`walk.topology` renvoie les compteurs, les prochains identifiants, les triangles et les arêtes avec leurs faces. `start` désigne le premier numéro de face à considérer et le décalage dans les arêtes triées. `walk.vertices` donne les positions et voisins courants. Dans `walk.wall`, les opérations sont exécutées dans l’ordre avant la sculpture. Une liste `topology` vide rétablit la topologie initiale. Un échec annule toute la transaction.

| Opération | Paramètres |
| --- | --- |
| `add_vertex`, `delete_vertex` | `position` contient X, Y, Z pour l’ajout. `vertex` identifie le point à supprimer. |
| `add_edge`, `delete_edge`, `split_edge` | `vertices` contient les deux numéros. |
| `add_face` | `vertices` contient les trois numéros ordonnés. `part` identifie la pièce du module. |
| `delete_face`, `split_face` | `face` identifie le triangle. |

## Recette reproductible

```powershell
python -B tests/visit_topology.py MeshShade.exe Projet/Confluence.meshshade Essais/Topologie
```

Les 8 scénarios du lot 17 comparent 41 états à une reconstruction complète. Ils couvrent les commandes F8, les collisions, le guidage, l’historique, les niveaux, les profils et la réouverture. Le test vérifie aussi 17 modifications invalides et une révision périmée. Deux contrôles du réseau vérifient chacun 231 destinations, 231 collisions, 330 liaisons, 21 niveaux et 16 ascenseurs.

Le contrôle complémentaire du catalogue subdivise une face sur chacune des 938 pièces des 627 modules, puis ouvre la copie dans la visite. Les opérations et les compteurs par module figurent dans [le relevé du catalogue](Recette/catalogue_topologie.json).

[Topologie](Recette/topologie.json) · [Sculpture](Recette/sculpture.json) · [Profils](Recette/profils.json) · [Parois](Recette/parois.json) · [Contours](Recette/contours.json) · [Niveaux](Recette/niveaux.json) · [Aménagement](Recette/amenagement.json) · [Synchronisation](Recette/synchronisation.json) · [Visite](Recette/controle.json)
