# Confluence · Visite synchronisée

**Lot 10 de MeshShade**  |  [Porte ouverte](Recette/Ouverture.png)  |  [Porte fermée](Recette/Fermeture.png)  |  [Porte déplacée](Recette/Deplacement.png)  |  [Contrôles de synchronisation](Recette/synchronisation.json)

Extraire le dossier complet sous Windows et lancer **Open-Visite.cmd**. La visite s'ouvre dans MeshShade avec le projet du lot 10. Les modifications portent sur ce projet, y compris quand on les fait depuis la visite. Elles deviennent permanentes à l'enregistrement. Le profil de l'éditeur reste dans le dossier local `Profile`.

## Voir une modification en direct

1. Appuyer sur **M**, saisir `tri transit` et cliquer sur **Sur place** pour la première ligne, dans le bras Escale. La vue donne sur le rideau à −54 m.
2. Appuyer sur **M**, saisir `hangar transit` et valider avec **Entrée**. La ligne dorée traverse la porte.
3. Appuyer sur **F4** et cliquer sur **Fermer le rideau**. La porte se ferme dans le projet. La carte et le passage changent, le trajet disparaît et la destination reste en attente.
4. Cliquer sur **Annuler**. Le passage se libère et le trajet réapparaît. **Espace** permet de le suivre.
5. Avec **F9**, revenir à l'éditeur. Dans Architecture, modifier par exemple la largeur d'une porte, puis revenir à la visite avec **F9**. La position et la destination restent en mémoire, le suivi automatique est en pause.

![Passage déplacé et guidage recalculé dans le bras Escale](Recette/Deplacement.png)

## Commandes

| Commande | Effet |
| --- | --- |
| ZQSD ou WASD, Maj | Marcher, se décaler, accélérer |
| Glisser le bouton gauche ou droit, flèches | Regarder autour de soi, tourner ou avancer |
| M | Choisir un lieu par nom, secteur ou usage. **Guider** part de la position actuelle. **Sur place** saute directement au repère libre. |
| Espace | Démarrer ou suspendre le suivi automatique avec les correspondances |
| F4 | Choisir l'une des six portes, régler sa largeur par pas de 1 m ou commander le rideau |
| Ctrl+Z, Ctrl+Maj+Z | Annuler ou rétablir dans l'historique du projet |
| Ctrl+S | Enregistrer le projet |
| F9 | Passer de l'éditeur à la visite et inversement |
| H, Début | Masquer les indications ou retourner au départ |
| Échap | Fermer le panneau actif, quitter le guidage ou revenir à l'éditeur |

La carte locale est orientée au nord. Le triangle turquoise indique la direction du regard, les carrés orange les ascenseurs. À petite taille, la carte s'efface. Au centre d'une cabine, les boutons proposent les ponts desservis. Le guidage vérifie aussi les tronçons après le prochain changement de niveau.

## Ce qui se synchronise

L'éditeur et la visite partagent le document ouvert dans **la même instance de MeshShade**. Les modifications validées, annulations, rétablissements et opérations du SDK connecté sont prises en compte sur la prochaine image. Un aperçu provisoire avant validation reste dans l'éditeur. Quand la visite est en pause, les contrôles continuent. Si elle n'a pas encore été ouverte, elle démarre depuis la dernière version du document.

- **191 composants liés** couvrent notamment les portes de quai, murs, cadres, rideaux, profilés, dalles, convoyeurs, hangars et portails réglables du noyau. Les variantes locales et le modèle commun passent par les mêmes identifiants que dans l'éditeur.
- Les objets de modélisation ajoutés et visibles sont intégrés avec leurs dimensions, positions, rotations et copies. Déplacement, suppression et masquage libèrent leur ancienne emprise. Deux obstacles qui se recouvrent restent indépendants.
- La visite réutilise le décor et les 231 repères du Plan 3D 08. Les intérieurs détaillés, les panneaux fixes, le mobilier d'origine et les 16 ascenseurs piétons restent dans la couche de référence. Les variations d'horaires, d'altitude des vols et de disponibilité des équipements de fret ne commandent pas les ascenseurs piétons.
- Les yeux sont à 1,68 m. Les collisions utilisent une grille de 25 cm par pont, divisée en carrés de 16 m pour limiter les recalculs. Lorsqu'un obstacle recouvre le visiteur, la visite recherche une position libre voisine. Les changements de pont passent par les ascenseurs. La configuration de maintenance suppose les convoyeurs à l'arrêt.
- Si une étape est obstruée, le guidage recherche un autre passage ou une autre correspondance. Sans solution, il arrête la marche, garde la destination et réessaie quand un passage du secteur se libère. Il ne garantit pas la distance minimale.

## Résultats de la recette

| Essai à Escale | Géométrie mise à jour | Résultat |
| --- | ---: | --- |
| Tri vers hangar de transit, porte initiale | Chargement | 54 m de marche |
| Fermeture du rideau | 1 pièce | 111 cellules changées, passage bloqué |
| Déplacement de 10 m et largeur ramenée à 6 m | 3 pièces | 306 cellules changées, 59,6 m de marche |
| Porte lourde fermée à Chantiers | 1 pièce | Les 54 m à Escale sont conservés |
| Durée de livraison modifiée à Résidence | 0 pièce | Aucune grille recalculée |

Les 12 scénarios du [rapport de synchronisation](Recette/synchronisation.json) comportent 26 points de contrôle. Les 24 comparaisons des grilles mises à jour avec celles d'un chargement complet donnent des résultats identiques. Le [contrôle de circulation](Recette/controle.json) couvre les 231 destinations, les 330 couples d'arrêts orientés, les obstacles et le trajet jusqu'à la Vigie.

## Fichiers et vérification

Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.assets` et `Projet/Confluence.walk`. Le projet conserve les modifications. Le fichier de visite contient le décor de référence et les correspondances avec les composants. Il ne nécessite aucune réécriture après une modification courante. **Enregistrer sous** dans l'éditeur copie le compagnon lié si le fichier de destination n'existe pas. Pour une copie manuelle ou par le SDK, conserver aussi le compagnon de même nom. Les écritures dans un autre processus ne rechargent pas automatiquement le document ouvert.

Pour rejouer les contrôles depuis le dossier extrait, utiliser Python 3.10 ou plus récent et le pilote Vulkan de la machine.

```powershell
python -B tests/visit_sync.py MeshShade.exe Projet/Confluence.meshshade Essais/Modifications
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Essais/Navigation
```

La reconstruction de la couche de référence sert uniquement en cas de changement du Plan 08 ou de sa structure. Elle nécessite NumPy, OpenCV, le GLB et son fichier validé `Travail/nav.json`.

```powershell
python -B examples/build_visit.py CHEMIN_PLAN_3D_08 Essai.walk --project Projet/Confluence.meshshade
```

Les visites autonomes du lot 9 restent lisibles comme instantanés. Pour la synchronisation, utiliser le fichier lié du lot 10 et son exécutable.
