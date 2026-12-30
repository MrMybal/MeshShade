# Confluence · Niveaux et gaines d’ascenseur

**MeshShade · Lot 12**  |  [Panneau F6](Recette/Niveaux.png)  |  [Palier traversé](Recette/TremieProtegee.png)  |  [Arrivée au belvédère](Recette/Belvedere.png)  |  [Rapport des essais](Recette/niveaux.json)

Extraire le dossier complet dans un répertoire accessible en écriture et lancer **Open-Visite.cmd**. Le projet s’ouvre rue des comptoirs avec les 21 niveaux, les 16 gaines et les 75 arrêts d’origine. La configuration d’essai se crée sur demande. Le lancement de la visite nécessite Windows et un pilote Vulkan.

## Créer et rejoindre deux nouveaux niveaux

1. Au départ, garder le regard dans l’axe de la rue et appuyer sur **F6**. Cliquer sur **+ 2 niveaux et ascenseur**. Une seule opération crée **Terrasse 1** à +10 m, **Belvédère 1** à +15 m et **Panorama 1**, qui dessert ces deux niveaux et la rue. Les deux dalles mesurent 26 × 16 m et la gaine mesure 4 × 4 m.
2. Sur la ligne **+10 m**, choisir **Retirer**. La trémie reste ouverte dans le plancher. La paroi de la gaine empêche le visiteur d’y entrer. Le belvédère reste desservi.
3. Fermer avec **F6**. Appuyer sur **M**, saisir `terrasse 1` et valider avec **Entrée**. Le guidage signale l’absence de passage. Rouvrir **F6**, choisir **Panorama 1** dans **Gaines**, puis **Traversé / Desservir** à +10 m. Le trajet redevient disponible.
4. Fermer **F6** et appuyer sur **Espace** pour suivre le tracé. Pour rejoindre le niveau supérieur, chercher `belvedere 1` avec **M**, valider et appuyer sur **Espace**. On peut aussi marcher avec **ZQSD** ou **WASD** et choisir l’étage près de la cabine.
5. Pour essayer un déplacement, saisir **225** dans **X** de Panorama 1 puis valider avec **Entrée**. L’ancien percement est rebouché et le nouvel accès est 5 m plus loin. Dans **Niveaux**, choisir Belvédère 1 et porter son altitude à **16**. Le palier et la destination changent de hauteur ensemble.

![La gaine de Panorama 1 depuis la rue et les quatre cotes traversées. Trois arrêts sont ouverts.](Recette/Niveaux.png)

## Commander les travaux

**F6** ouvre le panneau depuis la visite ou l’éditeur du projet lié. La visite est suspendue pendant l’édition. Chaque saisie se valide avec **Entrée**. Les coordonnées sont en mètres, Z vers le haut, et les angles en degrés autour de Z. Les créations se placent environ 10 m devant le visiteur, sur un pas de 5 m. Le panneau affiche l’identifiant permanent de la sélection.

| Opération | Réglages et effet |
| --- | --- |
| **+ Nouveau niveau** | Crée une dalle avec garde-corps et une destination dans la zone Extensions. Modifier nom, altitude, centre X/Y, angle, dimensions et épaisseur. Ajouter une desserte pour pouvoir s’y rendre à pied. |
| **Niveau d’origine** | Modifier son nom de projet et son altitude. Les ensembles de la maquette restent solidaires de leur pont. Leur emprise horizontale est conservée. |
| **+ Nouvelle gaine** | Part du niveau actuel et propose un autre niveau. Régler centre, angle, largeur, profondeur, vitesse et service. Pour remplacer un des deux arrêts initiaux, ajouter d’abord le nouvel arrêt. |
| **Ajouter un arrêt** | Étend la gaine jusqu’au palier si nécessaire. Une dalle intermédiaire rencontrée est percée et protégée tant qu’elle reste sans desserte. |
| **Ouvert / Fermé** | Suspend ou réactive un arrêt en conservant son lien au niveau. Le bouton **En service / Hors service** agit sur tout l’ascenseur. |
| **Retirer** | Supprime le lien au palier. Le retrait d’une extrémité raccourcit la gaine. Deux arrêts au moins doivent rester inscrits. |
| **Origine / Supprimer** | Rétablit les paramètres du plan ou retire un ajout. Détacher les arrêts concernés avant de supprimer un niveau. |

Le signalement **Palier isolé** indique l’absence de sol praticable au voisinage d’un nouvel accès. Rapprocher la gaine du plancher. Si la destination est inaccessible, le guidage la conserve et recherche une nouvelle liaison après modification. Une destination supprimée est retirée du guidage.

**Ctrl+Z** annule une opération et **Ctrl+Maj+Z** la rétablit. **Ctrl+S** enregistre les modifications dans le projet. **Début** ramène au départ. **F9** bascule entre visite et éditeur. **F4** conserve les commandes de fret et **F5** celles des intérieurs, du mobilier, de la signalétique et des ascenseurs du plan. Les modifications d’ascenseur faites par F5 et F6 utilisent les mêmes références.

## Géométrie, collisions et limites

L’ouverture est calculée dans les triangles de la visite avec l’angle et les dimensions de la gaine. Le calcul repart de la géométrie source afin de restaurer un ancien passage après déplacement, suppression ou annulation. La grille de circulation a un pas de 25 cm. Les paliers, la cabine mobile, les obstacles et les correspondances sont actualisés dans la session ouverte. Les contrôles sondent séparément les faces de dalle, la plateforme mobile et la grille.

Le modèle accepte jusqu’à 64 niveaux et 64 gaines. Une nouvelle altitude doit être séparée des autres de 3,20 m au minimum. Les ponts d’origine conservent leur ordre et leurs intervalles plus courts préexistants. Un étage occupe une cote unique. Les dalles ajoutées sont rectangulaires, de 6 à 300 m de côté et de 0,10 à 1 m d’épaisseur. Les gaines mesurent de 2,60 à 18 m de côté. Sur chaque dalle ajoutée desservie, laisser au moins 50 cm autour de la gaine. Les emprises doivent tenir dans le domaine de circulation et les gaines ne peuvent pas se chevaucher.

Les modifications concernent la maquette de visite associée au document. Le GLB de référence et les exports de fabrication restent inchangés. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et `Projet/Confluence.assets`. La bibliothèque MSWALK03 du lot 11 reste identique. Le projet au format 17 enregistre la structure et les modifications dans `walk_layout.building`. Deux instances séparées du logiciel ont chacune leur propre document en mémoire.

## Automatiser une modification

Avec un client du SDK connecté au projet ouvert, `walk.structure` renvoie les éléments courants, les références d’origine, les limites du plan et la révision. `walk.build` applique jusqu’à 128 modifications ensemble. Les tableaux `levels` et `closed` contiennent les identifiants des niveaux. Une référence absente, une cote incohérente ou une révision périmée entraîne le rejet de toute l’opération.

Cet exemple part du projet livré. L’ascenseur traverse d’abord la passerelle sans arrêt. La deuxième opération ouvre son palier et relève le belvédère.

```python
state = client.invoke("walk.structure")
client.invoke("walk.build", expected_revision=state["revision"], changes=[
    dict(id="passerelle", type="level", name="Passerelle des ateliers",
         x=220, y=0, z=10, width=26, depth=16),
    dict(id="observatoire", type="level", name="Belvédère des ateliers",
         x=220, y=0, z=15, width=26, depth=16),
    dict(id="monte", type="shaft", name="Express", x=220, y=0,
         width=4, depth=4, levels=["deck.14", "observatoire"]),
])
state = client.invoke("walk.structure")
client.invoke("walk.build", expected_revision=state["revision"], changes=[
    dict(id="monte", levels=["deck.14", "passerelle", "observatoire"]),
    dict(id="observatoire", z=16),
])
```

## Rejouer les contrôles

| Configuration vérifiée | Niveaux | Gaines | Destinations testées | Trajets orientés entre arrêts |
| --- | ---: | ---: | ---: | ---: |
| Projet livré | 21 | 16 | 231 | 330 |
| Terrasse et belvédère avec Panorama | 23 | 17 | 233 | 336 |
| Même extension et Vigie à +87,33 m | 23 | 17 | 233 | 336 |
| Accueil déplacé et tourné de 5° | 21 | 16 | 231 | 330 |
| Accueil prolongé jusqu’à un nouveau niveau | 22 | 16 | 232 | 340 |

Un aller et un retour comptent pour deux trajets. Chaque destination fait aussi l’objet d’un parcours guidé et d’un essai de collision. Les essais de sauvegarde écrivent dans des copies temporaires.

Depuis le dossier extrait, avec Python 3.10 ou plus récent et le projet initial intact, lancer au choix les suites suivantes.

```powershell
python -B tests/visit_levels.py MeshShade.exe Projet/Confluence.meshshade Essais/Niveaux
python -B tests/visit_layout.py MeshShade.exe Projet/Confluence.meshshade Essais/Amenagement
python -B tests/visit_sync.py MeshShade.exe Projet/Confluence.meshshade Essais/Quais
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Essais/Navigation
```

Les résultats fournis couvrent [les niveaux et les gaines](Recette/niveaux.json), [l’aménagement](Recette/amenagement.json), [la synchronisation](Recette/synchronisation.json) et [la visite de référence](Recette/controle.json). Pour préparer un projet à partir de la référence intacte du lot 11, `examples/build_levels.py` accepte en arguments le chemin du fichier source au format 16 et un chemin de destination du même nom dans un dossier neuf.
