# Confluence · Sculpture de la coque

**MeshShade · Lot 16**  |  [Sculpture de la proue](Recette/Sculpture.png)  |  [Aperçu et profils](Recette/ApercuSculpte.png)  |  [Rapport des essais](Recette/sculpture.json)

Extraire le dossier complet sur Windows et lancer **Open-Visite.cmd** avec un pilote Vulkan. Conserver ensemble `Confluence.meshshade`, `Confluence.walk` et le dossier `Confluence.assets`. La visite et l’édition fonctionnent sans Python. Le projet fourni s’ouvre sur la géométrie intacte du lot 15.

## Déplacer un sommet de la proue

1. Appuyer sur **F8**, choisir **Coque**, ouvrir la liste des modules et saisir `0428`. Sélectionner **hull.0428 / Proue niveau 01**, puis **Sculpter les sommets**.
2. Saisir **1524** dans le champ **Sommet**, valider avec **Entrée** et cliquer sur **Cadrer le point**. Le cercle orange marque le point du vitrage. Les trois triangles qui l’utilisent sont surlignés. Les points verts sont ses voisins.
3. Choisir l’axe **X**. Glisser le cercle et relâcher pour appliquer le déplacement en une opération. Pour reproduire la mesure, saisir `-4` sur la ligne **X** et valider avec **Entrée**. Le bas de la vitre passe de 539,588 à 535,588 m sur l’axe X de la station. Les deux autres proues gardent leur forme.
4. Cliquer sur **Aperçu et profils** pour voir la pièce assemblée avec ses découpes et ses courbes. Faire glisser l’aperçu inférieur pour le faire pivoter. **Retour au plan** affiche la coque et les passages libres. **F8** revient à la visite.
5. Utiliser **Annuler** ou **Rétablir** pour parcourir l’historique. **Ctrl+S** enregistre le projet. Le sommet conserve son numéro après réouverture.

![Déplacement du sommet 1524 sur l’axe X dans l’éditeur de coque](Recette/Sculpture.png)

## Commandes de sculpture

| Commande | Utilisation |
| --- | --- |
| Clic gauche et glissement | Sélectionner un sommet visible puis le déplacer. En mode **Libre**, le mouvement suit le plan de l’écran. **X**, **Y** et **Z** contraignent le glissement à un axe local. |
| Clic droit, bouton central, molette | Faire tourner la vue, déplacer le cadrage, zoomer autour du curseur. Les vues **XY**, **XZ** et **YZ** donnent des projections orthographiques. |
| **Maillage**, **Rayons X** | Afficher les arêtes, puis autoriser la sélection à travers les faces. Pour distinguer des points superposés, tourner la pièce ou entrer le numéro. |
| **Sommets voisins** | Passer directement à un autre sommet d’une face liée. Les boutons **<** et **>** parcourent les numéros du module à partir de zéro. |
| Cotes **X**, **Y**, **Z** et **Pas** | Entrer un décalage total depuis la position d’origine, en mètres. Les boutons **−** et **+** le réduisent ou l’augmentent du pas choisi. |
| **Origine du point**, **Origine des points** | Effacer le déplacement sélectionné ou tous les déplacements du module. Les profils et ouvertures sont conservés. Le bouton **Origine** du plan F8 réinitialise le module entier. |

## Vérifier un passage piéton

Depuis le départ, ouvrir **M** et rechercher `belvedere`. Sélectionner **Belvédère**. Sur la proue `0428` sans ouverture ni profil, régler le décalage **X** des sommets **1523** et **1524** à **−7 m**. La vitre passe devant la destination et le guidage signale un trajet interrompu.

Revenir au plan F8 et cliquer sur **+ Ouverture**. Laisser le centre à 50 %, la largeur à 2,40 m, la hauteur à 2,70 m et l’allège à zéro. Le guidage retrouve le trajet de **322,50 m**. Décocher **Ouverte** coupe de nouveau le passage. **Espace** lance la marche guidée dans la visite. La largeur, la hauteur, le sol et les obstacles voisins déterminent si le passage est praticable.

## Liaison au bâtiment

- Le maillage de sculpture représente les sommets d’origine dans le repère du module. Les 627 modules réunissent 938 pièces, 225 maillages de référence et 504 838 positions éditables. Les coins exactement confondus au sein d’un module bougent ensemble. Les exemplaires qui utilisent le même maillage restent indépendants.
- Une ouverture conserve sa position sur la surface d’origine. Les points créés sur ses bords interpolent le déplacement des sommets voisins. Le profil, l’échelle, la rotation et l’adaptation au plancher s’appliquent à l’ensemble. **Aperçu et profils** présente le résultat de ces transformations.
- **F7** modifie le contour d’un plancher. Avec **Suivre le plancher**, une fixation proche du bord mobile suit son déplacement dans une bande de 5 m. Le moteur adapte aussi les zones en contact avec le bord. **F6** ajuste les altitudes. Les déplacements saisis restent exprimés dans le repère d’origine.
- Chaque validation met à jour la géométrie de visite, les collisions et le guidage concerné. Dans l’essai sur le sommet 1524, seul le vitrage 631 est reconstruit et 171 cellules de marche changent. La grille de collision a un pas de 25 cm.
- Le nombre de sommets d’origine reste fixe. Les points produits par les découpes et les profils sont recalculés automatiquement. Pour modifier ces points, régler la baie ou le profil. Le contrôle refuse les décalages de plus de 60 m par axe et les déplacements qui écrasent ou retournent une face d’origine non dégénérée. Il ne garantit pas l’absence d’intersection entre des faces éloignées.

## Projets et automatisation

Le format 21 ajoute les correspondances entre les coins de triangles et les sommets. Les anciens projets gardent leur version lors de l’enregistrement. Pour ajouter la sculpture à une **copie du lot 15** avec Python et NumPy, choisir un nouveau dossier et conserver le nom du fichier. Les réglages déjà enregistrés, y compris les ouvertures et les profils, sont repris.

```powershell
python -B examples/build_sculpt.py ..\Profils-Lot15\Projet\Confluence.meshshade Copie\Confluence.meshshade
```

Dans une session SDK ayant ouvert le projet version 21, `walk.vertices` donne les coordonnées source, la position locale déplacée, les voisins et les pièces concernées. L’exemple suivant sculpte les deux points et crée la baie dans la même opération.

```python
etat = client.invoke("walk.vertices", id="hull.0428", start=1523, limit=2)
client.invoke("walk.wall", expected_revision=etat["revision"], changes=[{
    "id": "hull.0428",
    "sculpt": [{"vertex": 1523, "delta": [-7, 0, 0]},
               {"vertex": 1524, "delta": [-7, 0, 0]}],
    "openings": [{"at": 0.5, "width": 2.4, "height": 2.7, "sill": 0, "open": True}]
}])
```

Chaque `delta` remplace le décalage précédent de ce sommet. Les autres sommets gardent leurs valeurs. Un décalage `[0, 0, 0]` restaure un point. Une liste `sculpt` vide restaure tous les points de la pièce. Une liste `openings` fournie remplace toutes les baies du module.

## Recette

Depuis le dossier extrait, cette commande rejoue les contrôles avec l’application Windows et écrit les captures et mesures dans un dossier séparé.

```powershell
python -B tests/visit_sculpt.py MeshShade.exe Projet/Confluence.meshshade Essais/Sculpture
```

Les 8 scénarios du lot 16 comparent 27 états à une reconstruction complète. Ils couvrent les 938 pièces, les trois orientations de la proue, le glissement, les cotes, l’historique, les ouvertures et la sauvegarde. Le test vérifie aussi le rejet de dix modifications invalides et d’une révision périmée.

| Essai | Résultat observé |
| --- | --- |
| Trois proues | Chaque sommet suit les axes locaux de son bras à 0°, 120° et 240°. La remise à zéro du deuxième bras préserve les deux autres. |
| Bord déplacé de 10 m | Le vitrage sculpté et la baie avancent de 10 m. Fermer la baie rétablit la collision au nouvel emplacement. |
| Profil et étage relevé de 6 à 8 m | La hauteur du point passe de 1,420 à 1,871 m. Après réouverture, les faces, les passages et la longueur du trajet correspondent à l’état enregistré. |
| Deux contrôles du réseau | Pour le sommet seul puis pour la proue cintrée et percée, 231 destinations, 231 contrôles de collision, 330 liaisons, 21 niveaux et 16 ascenseurs sont vérifiés. |

[Sculpture](Recette/sculpture.json) · [Profils](Recette/profils.json) · [Parois](Recette/parois.json) · [Contours](Recette/contours.json) · [Niveaux](Recette/niveaux.json) · [Aménagement](Recette/amenagement.json) · [Synchronisation](Recette/synchronisation.json) · [Visite](Recette/controle.json)
