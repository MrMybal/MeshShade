# Confluence · Aménagement et visite piétonne

**Lot 11 de MeshShade**  |  [Mobilier](Recette/Mobilier.png)  |  [Intérieurs](Recette/Interieur.png)  |  [Ascenseurs](Recette/CorrespondanceForum.png)  |  [Rapport des essais](Recette/amenagement.json)

Extraire le dossier complet et lancer **Open-Visite.cmd**. Le projet est une copie de Confluence enrichie d'un catalogue de 2 999 éléments. Les 191 composants de construction du lot 10 restent liés. Les modèles détaillés partagés restent dans le fichier de visite. Les modifications et les réglages de desserte sont enregistrés avec le projet.

## Modifier un parcours en moins d'une minute

1. Au départ sur la rue des comptoirs, appuyer sur **M**, saisir `eau potable` et valider avec **Entrée**. La première étape mène à l'ascenseur Accueil, à environ 23,5 m.
2. Appuyer sur **F5**, choisir **Ascenseurs** puis **Accueil / Escale**. Les niveaux desservis sont en turquoise. Cliquer sur **−25 m** pour suspendre cet arrêt.
3. Le guidage propose maintenant **Forum**, à environ 119,6 m. Fermer le panneau avec **F5** et appuyer sur **Espace** pour rejoindre la destination en passant par Forum. **Maj** accélère la marche.
4. Appuyer sur **Ctrl+Z** pour rétablir l'arrêt. L'historique concerne les modifications du projet. Les déplacements du visiteur n'y figurent pas.

![L'arrêt Accueil à −25 m est fermé. Le guidage passe par Forum.](Recette/CorrespondanceForum.png)

## Déplacer un meuble et contrôler son passage

Revenir au départ avec **Début**, choisir **Café du quai** dans les destinations, puis ouvrir **F5**. Dans **Mobilier**, choisir **Comptoir 010** et cliquer sur **Poser à 3 m devant moi**. La carte et le tracé doré changent. Le trajet mesuré passe de 94,46 à 100,47 m. L'ancien emplacement du comptoir est libéré.

![Le comptoir déplacé dans la rue oblige à le contourner.](Recette/Mobilier.png)

Dans le panneau, **Tourner de 90°** fait pivoter l'exemplaire autour de son origine. **Masquer** retire son rendu et sa collision. **Afficher** les restaure à la dernière position. **Origine** rétablit tous les réglages initiaux de l'élément sélectionné.

## Panneau Aménagement

**F5** ouvre le panneau depuis la visite ou l'éditeur de ce projet. Le guidage se met en pause. Un clic gauche sur un élément visible le sélectionne. Glisser avec le bouton droit pour tourner le regard. La liste est triée par distance au point de placement. La recherche accepte un nom, un identifiant ou, pour une cabine, son secteur. Les éléments masqués restent dans la liste.

Les champs de position sont en mètres dans le repère du projet, Z vers le haut. L'angle est en degrés autour de Z. Une échelle de 1 conserve la dimension initiale. Saisir une valeur et valider avec **Entrée**. Pour déplacer plusieurs éléments ensemble, utiliser une modification groupée via le SDK.

| Catégorie | Nombre | Modifications |
| --- | ---: | --- |
| Intérieurs | 161 | Position, rotation, échelle sur trois axes et visibilité de chaque ensemble du modèle source |
| Mobilier | 2 519 | Position, rotation, échelle, visibilité et placement devant le visiteur. Les 22 modèles gardent leurs matériaux. |
| Ascenseurs | 16 | Position horizontale, angle, largeur et profondeur relatives, vitesse, disponibilité générale et individuelle des 75 arrêts |
| Panneaux | 303 | Position, rotation, échelle et visibilité des panneaux de signalétique |

La plage d'échelle est de 0,25 à 4 pour les pièces, de 0,65 à 1,25 pour les deux axes de cabine. Le facteur de vitesse de 0,25 à 4 s'applique à la prochaine course. Le bouton **Rouvrir les arrêts** réactive la cabine et tous ses paliers.

## Commandes de visite

| Commande | Fonction |
| --- | --- |
| ZQSD ou WASD, Maj | Marcher et accélérer |
| Glisser le regard avec la souris | Regarder autour de soi |
| M | Rechercher une destination. **Guider** trace le chemin et **Sur place** rejoint directement un repère libre. |
| Espace | Suivre le trajet ou suspendre la marche |
| F4 | Modifier les six portes de fret, leur largeur et leurs rideaux |
| F5 | Ouvrir ou fermer Aménagement |
| F9 | Passer de la visite à l'éditeur en conservant la position et la destination dans la session |
| Ctrl+Z, Ctrl+Maj+Z | Annuler, rétablir |
| Ctrl+S | Enregistrer le projet |
| Échap, Début, H | Fermer le panneau actif ou arrêter le guidage, revenir au départ, masquer les indications |

## Ce qui se recalcule

La visite suit le document ouvert dans la même instance, y compris les opérations du SDK connecté. Après validation, la géométrie change et la visite recalcule les anciennes et nouvelles emprises sur les ponts concernés. Les obstacles superposés conservent leurs contributions respectives. Les collisions utilisent les triangles des intérieurs, les volumes orientés du mobilier et les plateformes et montants de cabine. La grille de 25 cm est découpée en carrés de 16 m. Une modification de vitesse seule ne change aucune cellule.

Le guidage vérifie la marche et les correspondances jusqu'à la destination. Si un arrêt ferme, une autre desserte est recherchée. En l'absence de passage libre, le visiteur s'arrête et la destination reste sélectionnée. Une fermeture de l'arrêt d'arrivée en pleine course renvoie au palier de départ. Le guidage reprend dès qu'une liaison redevient possible. Un obstacle placé sur le visiteur déclenche la recherche d'une position libre.

**218 repères** suivent le sol de leur ensemble, dont les commerces, les quartiers et les locaux techniques. Les 13 repères des hangars, des accès au pont et des inspections de quille restent fixes. Masquer un ensemble suspend ses destinations. Si le nouveau sol est hors des ponts connus, le guidage signale une destination indisponible.

Les ensembles correspondent aux groupes du Plan 3D 08. Une cloison intégrée à un ensemble reste solidaire de celui-ci. Le mobilier, les panneaux et les parois fixes des gaines sont indépendants des salles et des cabines. Déplacer une cabine déplace ses paliers sur le plan horizontal, sans percer la coque ni déplacer automatiquement les gaines. Les arrêts se configurent sur les niveaux existants. Un déplacement important peut couper une desserte. Le calcul du trajet vérifie alors les passages restants.

## Projet et vérifications

Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.assets` et `Projet/Confluence.walk`. Le lot 11 utilise le format de projet 16 et une bibliothèque MSWALK03. Les modifications courantes n'exigent aucune reconstruction. Les anciens fichiers de visite des lots 9 et 10 restent lisibles avec leur projet associé. L'ouverture depuis un autre processus ne synchronise pas deux sessions. Pour une copie manuelle, conserver le nom relatif des ressources et le même nom de base pour le projet et la visite.

Les rapports couvrent [les aménagements](Recette/amenagement.json), [la synchronisation des quais](Recette/synchronisation.json) et [la circulation sur les 21 niveaux](Recette/controle.json). Les essais de sauvegarde écrivent dans des copies temporaires.

Depuis le dossier extrait, avec Python 3.10 ou plus récent et un pilote Vulkan, rejouer les contrôles avec les commandes suivantes.

```powershell
python -B tests/visit_layout.py MeshShade.exe Projet/Confluence.meshshade Essais/Interieurs
python -B tests/visit_sync.py MeshShade.exe Projet/Confluence.meshshade Essais/Quais
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Essais/Navigation
```

Le SDK propose `walk.inspect` avec un identifiant ou une catégorie (`interior`, `furniture`, `lift`, `sign`). La pagination utilise `offset` par groupes de 100. `walk.apply` attend la révision lue et jusqu'à 128 modifications par transaction. Le code suivant utilise un client connecté à l'instance active. Le tableau `closed` remplace la liste des hauteurs d'arrêt suspendues.

```python
state = client.invoke("walk.inspect", id="lift.02")
client.invoke("walk.apply", expected_revision=state["revision"], changes=[
    {"id": "lift.02", "closed": [-25]},
    {"id": "room.271", "x": 198.25},
    {"id": "kit.comptoir.010", "x": 215, "y": 1},
])
```

Pour reconstruire la bibliothèque depuis le GLB original et son `Travail/nav.json`, utiliser NumPy et OpenCV. La commande suivante écrit le catalogue dans **une copie** du projet du lot 10 et génère le fichier lié à côté. Elle est réservée à la préparation des données.

```powershell
python -B examples/build_visit.py CHEMIN_PLAN_3D_08 Copie/Confluence.walk --project Copie/Confluence.meshshade --interiors
```
