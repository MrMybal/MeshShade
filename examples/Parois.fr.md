# Confluence · Coque, parois et ouvertures

**MeshShade · Lot 14**  |  [Plan F8](Recette/Parois.png)  |  [Vue piétonne](Recette/PorteOuverte.png)  |  [Coque](Recette/Coque.png)  |  [Rapport](Recette/parois.json)

Extraire le dossier complet sur Windows et lancer **Open-Visite.cmd** avec un pilote Vulkan. Le projet est livré sans modification de la géométrie initiale. **Ctrl+Z** annule une opération et **Ctrl+Maj+Z** la rétablit. **Ctrl+S** enregistre les modifications dans le fichier `.meshshade`. Conserver les fichiers `.walk` et le dossier `.assets` à côté du projet.

## Essayer la porte du Café du quai

1. Au départ, conserver l’orientation du regard. Ouvrir **M**, rechercher `cafe`, choisir **Café du quai** et valider avec **Entrée**. Le trajet initial mesure 94,46 m.
2. Appuyer sur **F8** puis **+ Cloison**. Dans cette vue, le panneau de 12 m va de (220, −6) à (220, 6). Sa porte centrale de 2,40 × 2,70 m reste ouverte. Le guidage passe par la baie sur 94,57 m.
3. Décocher **Ouverte**. Le trajet passe à 98,37 m. Réactiver la porte, puis déplacer une poignée orange. Le centre de la baie suit le panneau. La largeur reste de 2,40 m.
4. Appuyer sur **F8** pour revenir à hauteur humaine. **Espace** lance la marche guidée. **Début** ramène au départ. Pour effacer la cloison, la sélectionner dans **F8** et cliquer sur **Supprimer**.

![Paroi sélectionnée et tracé vers le café](Recette/Parois.png)

## Travailler sur le plan

La molette zoome autour du curseur. Le glissement avec le bouton droit déplace le plan. **Niveau** cadre tous les contours du pont, **Sélection** cadre la pièce et **Visiteur** recentre la vue sur la position du visiteur. La couche claire affiche les endroits où le visiteur peut marcher. Les autres obstacles, les meubles, les garde-corps et les paliers restent pris en compte.

| Action | Utilisation |
| --- | --- |
| Modifier une paroi existante | Choisir le niveau et cliquer sur une ligne blanche ou rechercher son nom ou son identifiant dans la liste. Glisser les extrémités par pas de 25 cm ou saisir A et B en mètres. Valider chaque valeur avec **Entrée**. |
| Percer le Marché | Sur le pont à 0 m, chercher `panel.0439`. Cliquer sur **+ Ouverture**, régler **Centre %** sur 80 et valider. Le passage se trouve en (232,5, −11). |
| Composer plusieurs baies | **+ Ouverture** utilise la plus grande portion libre. Choisir la baie à modifier. **Centre %** est mesuré depuis A. Largeur, hauteur et allège sont en mètres. Une allège de 1 m laisse une fenêtre. **Retirer la baie** rétablit le panneau plein. |
| Créer une façade | Sous **F7**, choisir un segment de contour. Passer directement à **F8** et cliquer sur **+ Façade**. La façade remplace localement les surfaces architecturales sur une bande de 3 m centrée sur ce segment, de 5 cm au-dessus du sol jusqu’au haut du panneau. Vérifier les deux côtés en visite. |
| Modifier la coque | Sous **F8 → Coque**, choisir un losange ou chercher un module, par exemple `hull.0428` à la proue. Déplacer son pivot de référence, régler l’altitude, l’angle en degrés et les trois facteurs d’échelle. Les pièces du même montage restent groupées. |
| Masquer et rétablir | **Visible** retire ou remet l’élément dans la visite. **Origine** rétablit les valeurs du catalogue pour un élément importé. Les nouvelles parois peuvent être supprimées. |

Le centre d’une baie doit laisser au moins 5 cm de matière entre son bord et l’extrémité du panneau ou la baie voisine. Une opération incompatible est refusée en entier. La couleur d’une baie décrit son état. La grille de passage à 25 cm tient aussi compte de la largeur praticable et des objets alentour.

## Vérifier le suivi du plancher

Avec **Suivre le plancher**, une extrémité située à 55 cm ou moins d’un bord déplacé suit ce bord. La paroi est découpée aux limites du pont et de ses vides. Les sommets de coque à proximité du contour se déforment sur une bande de 5 m, entre 1 m sous le pont et 7 m au-dessus. Le pivot de référence reste éditable. Désactiver le suivi pour positionner librement une pièce.

Sur `deck.14`, avancer de 540 à 550 m les deux sommets de proue du premier contour. La paroi `panel.1545` passe de 36 à 46 m. Une ouverture à 50 % passe de X = 522 à X = 527 m. **F6** gère les niveaux et les gaines. **F5** déplace le local entier ou son mobilier. **F9** alterne entre la visite et l’éditeur.

## Périmètre et fichiers

- Le projet version 19 ajoute 627 modules de coque issus de 938 pièces et 1 686 parois rectangulaires extraites des locaux. Les formes libres et les détails intégrés restent attachés à leur module ou à leur local. Une modification de panneau reconstruit sa portion en profilés modulaires. Les baies sont paramétrées sur les parois et les façades. Un évidement déjà intégré au maillage reste une forme de la pièce.
- Les modifications concernent la visite liée. Les fichiers source du Plan 3D 08, les ressources et les exports des lots précédents restent intacts. Ouvrir la copie du lot 14 avec la version de MeshShade incluse.
- `examples/build_walls.py` prépare une nouvelle copie depuis le projet de référence du lot 13, avec Python et NumPy. L’option `--labels` lit les noms de coque du GLB d’origine. Ce script n’est pas requis pour visiter ou modifier le projet livré.

## Automatisation

`walk.envelope` accepte les filtres `id`, `level` et `kind`. Utiliser sa révision pour chaque transaction `walk.wall`. Dans le SDK Python, sur une session ayant ouvert le projet, cet exemple crée la baie du Marché.

```python
state = client.invoke("walk.envelope", id="panel.0439")
client.invoke("walk.wall", expected_revision=state["revision"], changes=[{
    "id": "panel.0439",
    "openings": [{"at": 0.8, "width": 2.4, "height": 2.7, "sill": 0, "open": True}]
}])
```

Le champ `openings` remplace la liste entière des baies du panneau. Utiliser `reset=True` pour retrouver une pièce d’origine et `remove=True` pour supprimer un ajout. Les coordonnées du SDK sont données avant le déplacement du local par F5. L’interface de visite affiche les positions des extrémités dans le monde.

## Recette reproductible

La recette du lot 14 comporte 12 scénarios. À chacun des 39 points de contrôle, le test compare la visite en cours à une reconstruction complète. Il mesure aussi les triangles à différentes hauteurs et échantillonne les collisions au sol. Onze demandes invalides ou périmées sont testées.

| Scénario du rapport | Vérification |
| --- | --- |
| [ParoiMarche](Recette/ParoiMarche.png) | La baie à 80 % de la paroi libère les 17 points espacés de 25 cm à travers la paroi. Le linteau reste visible. |
| [DeuxBaies](Recette/DeuxBaies.png) | Déplacer le banc 045 devant la porte, le rétablir, ajouter une allège puis créer deux ouvertures. |
| [Cour](Recette/Cour.png) | Une découpe de plancher rectangulaire de 6 × 4 m interrompt la cloison de 12 m sur 4 m. L’annulation rétablit la cloison entière. |
| [Terrasse](Recette/Terrasse.png) | Ajouter un niveau à 10 m et y placer une cloison. Fermer la porte ne change que les collisions du nouveau niveau. Supprimer le niveau retire aussi la cloison. |
| [Coque](Recette/Coque.png) | Déplacer le bord de proue puis appliquer une translation indépendante de 5 m aux trois pièces du module. Masquer et rétablir le module. |

Depuis le dossier extrait, sous Windows avec Python, lancer la commande suivante. Les modifications et sauvegardes se font dans un dossier temporaire.

```powershell
python -B tests/visit_walls.py MeshShade.exe Projet/Confluence.meshshade Recette
```

[Rapport du lot 14](Recette/parois.json) · [Contours](Recette/contours.json) · [Niveaux](Recette/niveaux.json) · [Aménagement](Recette/amenagement.json) · [Synchronisation](Recette/synchronisation.json) · [Visite](Recette/controle.json)
