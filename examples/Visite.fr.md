# Confluence · Visite à pied

**Lot 9 de MeshShade**  |  [Rue des comptoirs](Recette/Guidage.png)  |  [Ascenseur Accueil](Recette/Accueil.png)  |  [Vigie](Recette/Vigie.png)  |  [Contrôle complet](Recette/controle.json)

Sous Windows, extraire tout le dossier et lancer **Open-Visite.cmd**. La visite fonctionne hors ligne avec le moteur Vulkan fourni. Le lanceur place le profil de l'éditeur dans le dossier local `Profile`. Aucun import à réaliser.

![Guidage depuis la rue des comptoirs](Recette/Guidage.png)

## Premier trajet

Au départ dans **Escale**, appuyer sur **M**, saisir `cafe`, puis **Entrée**. Suivre la ligne dorée jusqu'au Café du quai. Les flèches indiquent la marche à suivre, y compris si la prochaine étape est derrière soi. La carte regarde vers le nord. Le triangle turquoise indique la direction du regard et les carrés orange repèrent les ascenseurs.

Pour rejoindre la tour, ouvrir de nouveau les destinations, rechercher **Vigie**, puis choisir **Guider**. La distance affichée correspond à la marche jusqu'au prochain ascenseur ou jusqu'à l'arrivée sur le dernier pont. **Espace** lance la marche automatique et les correspondances. On peut aussi marcher librement et cliquer sur l'étage suggéré une fois au centre de chaque cabine.

| Étape depuis Escale | Arrêt | Suite du trajet |
| --- | ---: | --- |
| Accueil | −40 m | Traverser la galerie basse vers l'anneau central |
| Pont central | +26 m | Suivre la passerelle vers la tour |
| Tour de contrôle | +85,5 m | Entrer dans la Vigie |

Depuis le hall bas, on peut rejoindre **Chantiers** ou **Résidence**. Le filtre de secteur distingue les lieux portant le même nom. Pour examiner les quais, chercher **Hangar** et choisir le transit à −54 m ou le fret lourd à −57 m. **Sur place** déplace immédiatement le visiteur au repère sélectionné et efface le parcours en cours.

## Commandes

| Commande | Fonction |
| --- | --- |
| ZQSD ou WASD | Marcher et se décaler. Une direction reprend la main pendant le suivi. |
| Maj | Accélérer la marche ou le suivi |
| Glisser le bouton gauche ou droit | Regarder autour de soi |
| Flèches haut et bas, gauche et droite | Avancer, reculer, pivoter |
| M | Rechercher parmi 231 destinations, avec filtres par secteur et usage |
| Espace | Lancer ou suspendre le suivi du trajet |
| H | Masquer ou rétablir les indications |
| Échap | Fermer la liste, arrêter le guidage ou revenir à l'éditeur selon le contexte |
| Départ ou touche Début | Revenir rue des comptoirs |
| F9 | Basculer entre l'éditeur et la visite. La visite repart d'Escale. |

Dans l'éditeur, **File → Visite à pied** apparaît pour les projets accompagnés d'un fichier `.walk` de même nom. Laisser **Confluence.meshshade**, **Confluence.assets** et **Confluence.walk** côte à côte dans `Projet`. À petite taille de fenêtre, la carte locale s'efface pour dégager la vue.

## Périmètre et limites

L'éditeur ouvre une copie du projet validé au lot 8. La visite utilise un instantané des intérieurs du **Plan 3D 08** avec son mobilier et ses données de circulation. Les changements effectués dans la maquette de travail ne se répercutent pas automatiquement dans la visite. La caméra de visite, les repères et le trajet restent extérieurs aux sauvegardes et aux exports du projet.

La hauteur des yeux est de **1,68 m** au-dessus du niveau nominal. Les collisions reposent sur les surfaces praticables du Plan 08, échantillonnées tous les **25 cm** avec une marge autour des obstacles. Les déplacements contrôlent les cases traversées, y compris à vitesse accélérée. La visite reprend les portes ouvertes et les convoyeurs arrêtés pour la maintenance. Les changements de niveau passent par les 16 ascenseurs. Le calcul privilégie les trajets avec peu de correspondances et ne garantit pas la distance minimale.

## Reproduire les contrôles

Le [rapport](Recette/controle.json) détaille les parcours et les essais d'interface. La recette vérifie les 231 destinations depuis le départ, les 330 couples d'arrêts orientés, un essai d'obstacle par destination et la conservation des fichiers du projet. Les captures proviennent de l'exécutable fourni.

Depuis le dossier extrait, pour rejouer uniquement les contrôles du moteur dans PowerShell, exécuter `Start-Process -FilePath .\MeshShade.exe -WindowStyle Hidden -Wait -ArgumentList '--check-visit','Projet\Confluence.walk','controle-local.json'`.

Avec Python 3.10 ou plus récent, la commande suivante rejoue aussi les commandes de l'interface et enregistre ses captures dans un dossier séparé.

```powershell
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Essais
```

Pour reconstruire l'instantané avec NumPy, utiliser `python -B examples/build_visit.py CHEMIN_PLAN_3D_08 Essai.walk`. Le dossier source doit contenir `Confluence_08.glb` et le fichier correspondant `Travail/nav.json` validé. Après une modification du Plan 08, recalculer d'abord ses masques avec son outil `parcours.py`. Le script de conversion lit les sources et n'écrit que le fichier de sortie demandé.
