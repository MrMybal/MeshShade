# Confluence · Formes libres et profils de coque

**MeshShade · Lot 15**  |  [Coque de proue](Recette/CoqueLibre.png)  |  [Éditeur de courbes](Recette/Courbes.png)  |  [Visite après réouverture](Recette/ProfilRouvert.png)  |  [Rapport](Recette/profils.json)

Extraire le dossier complet sur Windows et lancer **Open-Visite.cmd** avec un pilote Vulkan. Le projet version 20 s’ouvre sur la rue des comptoirs. La copie de départ conserve la géométrie du lot 14. Garder ensemble `Confluence.meshshade`, `Confluence.walk` et le dossier `Confluence.assets`.

## Cintrer la proue en conservant son pied

1. Appuyer sur **F8** et choisir **Coque**. Dérouler la liste des modules, saisir `0428` puis sélectionner **hull.0428 / Proue niveau 01**. Le pivot de ce module dessert trois pièces, dont le vitrage.
2. Choisir **+ Ouverture** pour découper une baie centrale. Les cotes par défaut de ce module sont 2,40 × 2,70 m. L’allège se mesure depuis le bas du module. La proue commence à environ 0,78 m au-dessus du pont. Le sol, la hauteur restante et les autres obstacles déterminent si le passage est praticable.
3. Choisir **Forme libre et profil**. Décocher **Déplacer le bas et le haut ensemble**, puis sélectionner **Haut → Cintrer**. La courbe comporte maintenant neuf points. Le haut se décale de 1,50 m au centre. Les deux extrémités et le pied restent en place.
4. Glisser un point orange et le relâcher pour appliquer la modification. Le graphique indique le déport en mètres. La bande colorée indique la position de la baie. Glisser horizontalement sur l’aperçu inférieur pour tourner le maillage.
5. **Retour au plan** permet de déplacer ou de fermer la baie. **F8** revient à la visite. **Ctrl+Z** annule, **Ctrl+Maj+Z** rétablit et **Ctrl+S** enregistre dans le projet.

![Tracé du haut de la proue et aperçu de ses trois pièces](Recette/CoqueLibre.png)

## Vérifier le guidage à hauteur humaine

Au départ, conserver l’orientation du regard. Ouvrir **M**, rechercher `cafe` et sélectionner **Café du quai**. Appuyer sur **F8 → Parois → + Cloison**. Une cloison de 12 m munie d’une porte apparaît en travers de la rue. Choisir **Forme libre et profil**. Laisser les tracés liés, déplacer le point central de **Bas**, puis choisir **Vertical → Cintrer**. La porte suit les courbes. Le tracé de marche en orange et la couche de sol praticable du plan permettent de contrôler le passage.

Revenir au plan pour décocher **Ouverte** et observer le détour. La réouverture rétablit le passage si la largeur et la hauteur sont suffisantes. Un meuble, une allège, un garde-corps ou un manque de plancher peuvent toujours bloquer la marche. **Espace** lance la marche guidée. **Début** ramène au départ.

## Modifier les courbes

| Commande | Effet |
| --- | --- |
| **Bas** et **Haut** | Modifient les déports le long de la pièce. Les abscisses sont communes aux deux tracés. Les déports peuvent être indépendants pour vriller la peau. |
| **Vertical** | Ajoute un déport en fonction de la hauteur. Pour conserver le pied, laisser le premier déport à zéro et conserver le tracé du bas. |
| **Pos. %** et **Déport** | Fixent la position relative du point et son déplacement en mètres. Valider chaque valeur avec **Entrée**. |
| **+ Point** ou double clic | Insère un point entre deux voisins. Les points extrêmes restent à 0 et 100 %. De 2 à 24 points sont possibles, espacés d’au moins 0,5 %. |
| **Retirer**, **Inverser**, **Aligner** | Retirent un point intérieur, changent le signe du déport ou ramènent le tracé à zéro. L’option de liaison s’applique aux tracés du bas et du haut. |
| **Rétablir les courbes d’origine** | Efface les déformations en gardant les dimensions, le placement et les ouvertures. **Origine**, sur le plan, rétablit tous les réglages d’une pièce importée. |

Le modèle est une déformation par sections sur l’axe local le plus long du module. Le moteur subdivise les faces aux points de contrôle et interpole les déports entre les points. Les trois courbes permettent des arcs, des pans brisés et des variations selon la hauteur. Les retours de courbe sur la même abscisse et la sculpture libre sommet par sommet sont hors de ce périmètre.

## Liaison aux planchers et aux ouvertures

- **F7** modifie le contour d’un plancher d’origine. Avec **Suivre le plancher**, un module monté à moins de 5 m d’un bord mobile suit son déplacement. Les pièces plus éloignées peuvent se déformer localement au contact du bord. Les extrémités de paroi suivent les bords à 55 cm près. Les percements de plancher coupent les portions de paroi dont le pied perd son appui.
- **F6** crée et déplace les niveaux rectangulaires. Une paroi liée conserve ses coordonnées relatives au niveau lors d’une translation, d’une rotation ou d’un changement d’emprise. La suppression du niveau retire aussi ses ajouts.
- La position des baies est relative à la portée de référence. Les cotes sont exprimées en mètres dans ce repère, avant cintrage. Une baie ouverte traverse les différentes pièces du module. Fermer une baie de coque rétablit la matière d’origine à cet endroit. Les vides déjà présents dans le maillage initial restent ouverts.
- Les changements touchent la visite liée. Les fichiers sources du Plan 3D 08 et les exports des lots précédents restent intacts.

## Automatisation et recette

Le catalogue contient 627 modules groupant 938 pièces et 1 686 parois. Les commandes `walk.envelope` et `walk.wall` du lot 14 prennent en charge les nouvelles courbes. Dans une session SDK ayant ouvert le projet, cet exemple déforme la proue et perce une baie.

```python
state = client.invoke("walk.envelope", id="hull.0428")
client.invoke("walk.wall", expected_revision=state["revision"], changes=[{
    "id": "hull.0428",
    "spine": [[0, 0, 0], [0.5, 2, 2], [1, 0, 0]],
    "profile": [[0, 0], [0.5, 1.2], [1, 0]],
    "openings": [{"at": 0.5, "width": 2.4, "height": 2.7, "sill": 0, "open": True}]
}])
```

Chaque point de `spine` donne la fraction de longueur, le déport du bas et celui du haut. Chaque point de `profile` donne la fraction de hauteur et le déport supplémentaire. Une liste vide ramène la courbe à zéro. Les listes fournies remplacent les listes précédentes. Les propriétés absentes sont conservées.

Avec Python, depuis le dossier extrait, exécuter la recette sur une copie temporaire. L’édition et la visite courantes fonctionnent sans Python.

```powershell
python -B tests/visit_profiles.py MeshShade.exe Projet/Confluence.meshshade Essais/Profils
```

Les 9 scénarios du lot 15 comparent la visite synchronisée à une reconstruction complète en 30 points de contrôle. Ils mesurent les faces à plusieurs hauteurs et vérifient les collisions, les itinéraires, l’annulation et la réouverture. Le test vérifie aussi le rejet de 12 modifications invalides. Le script `examples/build_profiles.py` prépare une nouvelle copie du projet intact du lot 14 avec Python et NumPy.

| Essai | Résultat observé |
| --- | --- |
| Proue percée | Le déplacement du contour de 10 m entraîne la baie et les trois pièces de coque. La fermeture rétablit l’obstacle 10 m plus loin. |
| Cloison cintrée | Le trajet du Café du quai passe de 97,45 m avec la baie à 98,65 m avec le panneau plein. Après réouverture du fichier, la baie est de nouveau présente et le trajet mesure 97,45 m. |
| Façade sur toute la largeur | La fermeture fait passer le guidage par un ascenseur. La réouverture rétablit la marche directe de 94,62 m. |
| Annexe à 10 m | Après déplacement et rotation de 90°, seules les collisions de l’étage changent. L’annulation rétablit le profil et les passages initiaux. |

[Profils](Recette/profils.json) · [Parois](Recette/parois.json) · [Contours](Recette/contours.json) · [Niveaux](Recette/niveaux.json) · [Aménagement](Recette/amenagement.json) · [Synchronisation](Recette/synchronisation.json) · [Visite](Recette/controle.json)
