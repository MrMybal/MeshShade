# Contrôle de production dans MeshShade

Ouvrir **File → AI Reconstruction** et choisir un dossier **Workspace**. Les mesures et retouches sur la scène sont natives. Le composant facultatif **geometry** sert à lire et écrire directement les GLB statiques. Seule la revue visuelle demande **qwen**. Aucun de ces parcours ne lance MeshStudio ou Shaderixel.

## 9. Mesurer une coque ou un appui

Dans **Exchange**, renseigner **Input** puis utiliser **Open static GLB**. Sélectionner la pièce et ouvrir **Quality**. Placer le centre de la coupe en mètres locaux, puis régler sa direction, le pas en centimètres et le rayon en nombre de points. **Measure section** affiche une carte et la coupe de sa rangée centrale. Survoler une case pour lire la mesure. La case centrale a un cadre blanc.

Le rouge indique une épaisseur inférieure au minimum, le gris un rayon sans contact, l’ambre un nombre impair de contacts. Le calcul associe les entrées et les sorties successives. Un intervalle vide entre deux plaques ne contribue pas au total. Il faut une surface fermée sans auto-intersection pour interpréter le résultat comme une épaisseur de matière. L'échelle de l'objet dans la scène n'est pas appliquée.

Dans le SDK, `mesh.thickness` accepte deux dimensions impaires de 1 à 129 et un axe transversal facultatif `across`. La liste `cm` suit les rangées de la grille, avec `null` pour un rayon manqué et `-1` pour un rayon incomplet. Pour chaque rayon de la coupe, `hits` donne le nombre de contacts et `points_m` les 64 premiers points.

## 10 et 11. Consolider et vérifier les déformations

Dans **Regions**, régler la boîte de protection et son dégradé, puis utiliser **Protect**. La consolidation respecte aussi le masque de sculpture. Pour une ouverture à réserver, définir la boîte et choisir **Keep box clear**. Régler ensuite la boîte à modifier. Dans **Quality → Consolidate in Regions box**, orienter la direction depuis la paroi à déplacer vers la paroi opposée. Fixer la limite de déplacement. Prévisualiser, examiner la variation des UV et les conflits, puis appliquer et mesurer à nouveau.

La consolidation déplace les sommets de la face d’entrée en sens inverse de la direction. Le déplacement tient compte de l’épaisseur demandée, de la limite, du dégradé et du masque. Les copies d’un sommet sur une couture suivent le même mouvement. Les sommets sans face opposée exploitable sont ignorés et comptés. Le résultat dépend de la géométrie locale. Le minimum demandé reste un objectif.

**Preview only** commande les opérations Move, Relax et Rebuild dans **Regions**. Le rapport sépare les conflits antérieurs, résolus et introduits par l’édition. Il localise jusqu’à 128 nouvelles paires par le centre des boîtes d’intersection. **Focus Regions box on conflict** place la boîte sur la paire choisie. Le contrôle ignore les triangles partageant un sommet soudé. Il vérifie la position finale et ne simule pas le trajet entre les positions.

Une nouvelle intersection ou un triangle qui s’effondre bloque l’édition. **Reduce on collision** essaie successivement la moitié du déplacement de la région jusqu’à 1/32. Le rapport conserve la proposition initiale et la fraction acceptée. Une zone réservée traversée reste bloquante.

Sur un visage, les paupières et les lèvres se touchent déjà et un petit mouvement peut créer des croisements sans conséquence. **Contact tolerance (mm)** accepte ceux qui restent moins profonds que ce seuil et les laisse dans le rapport. La valeur 0,05 convient à un visage. À 0, réglage par défaut, tout nouveau croisement bloque. **Area** remplace la boîte par une zone nommée du maillage. Dans le SDK, ces réglages sont `contact_tolerance_mm` et `zone`. `allow_contact=[["paupiere_haut", "paupiere_bas"]]` accepte tous les contacts entre deux zones. Le rapport contient alors `max_depth_mm`, `blocking` et `contacts`, qui donne pour chaque couple de zones le nombre de paires, la profondeur et la position.

```python
from meshshade_sdk import Client

with Client("meshshade-cli") as app:
    src = app.invoke("asset.open", workspace="work", input="F08.glb")
    obj = src["id"]
    print(app.thickness(obj, columns=33, rows=33, spacing_cm=2, minimum_cm=10))
    app.invoke("mesh.region.protect", id=obj, min=[-2,-2,.875], max=[2,2,2], apply=True)
    spec = dict(lower=[-.03,-.03,-1], upper=[.03,.03,1], target_cm=85.31,
                max_move_cm=84, falloff=.2, reduce_on_collision=True)
    trial = app.consolidate(obj, **spec)
    if trial.get("valid") and trial.get("surface_clear", True):
        # Après examen de trial["review"], sur la même version du document.
        result = app.consolidate(obj, **spec, apply=True,
                                 expected_document_stamp=trial["document_stamp"])
        print(result["applied"], app.thickness(obj)["center_cm"])
```

Ces réglages servent à reproduire le test F08. Une coupe au centre ne valide ni la silhouette ni l’ensemble de l’appui.

## 12 et 13. Reprendre les UV et conserver les cartes

Après une sculpture, `review.uv_change.ranked` classe jusqu’à 32 îlots touchés par variation maximale. Les densités sont ramenées à un atlas de 1 024 pixels. Le seuil de revue est un facteur de 1,25 sur la variation de densité ou la hausse de l’étirement. Les faces dégénérées touchées sont aussi signalées. `review_triangles` donne le total et `review_ids` contient les 4 096 premiers indices.

Dans **Quality → UV0 repairs**, choisir la résolution des cartes et la marge en texels. **Preview UV repair** affiche les coordonnées avant et après sur un damier à la même échelle. **Apply + copy maps** crée des fichiers dans un nouveau dossier. Les triangles UV effondrés reçoivent trois coins indépendants dans une zone libre. Le contrôle de place utilise les boîtes englobantes des triangles présents. Le manque de place ou une texture incompatible interrompt la réparation.

**Also relocate overlapping triangles** déplace également les faces en recouvrement, en privilégiant la plus petite étendue. Un décalage d’un nombre pair de texels préserve la phase d’échantillonnage à pleine et demi-résolution. Le calcul géométrique est rejoué avant toute validation. Le contrôle **Raster test** compte les écritures supplémentaires sur les centres de texels strictement intérieurs. Examiner séparément les triangles trop petits pour contenir un centre de texel.

La reprojection locale réutilise les échantillons des anciens UV. Elle ne recrée pas le détail perdu dans une zone initialement effondrée. Une carte normale tangentielle peut nécessiter une nouvelle cuisson. Les cartes doivent être carrées, de la résolution choisie, liées à UV0 sans transformation sur un matériau indépendant et aplati. Une retopologie ou une sculpture importante justifie une projection depuis la haute définition avec `material.bake_high_to_low`.

Le parcours direct `asset.open` et `asset.export` traite un seul maillage triangulé, statique, sans transformation, avec une primitive et des PNG intégrés. Il reconstruit les normales géométriques et, si nécessaire, les tangentes. Utiliser l’import et l’export de scène pour les assemblages, les animations, les couleurs de sommets ou les attributs supplémentaires. La comparaison de référence vérifie le nombre de triangles, les liaisons contrôlées, les dimensions et le SHA-256 des fichiers d’image intégrés. Un réencodage, même visuellement identique, est donc signalé.

| Profil dans Exchange | Paramètre SDK | Cartes attendues |
| --- | --- | --- |
| Full PBR | `full` | Couleur, métal/rugosité, normale avec tangentes, occlusion |
| QANGA 4K | `qanga` | Couleur et métal/rugosité en PNG 4 096 × 4 096 |
| Metal / roughness | `metal_rough` | Couleur et métal/rugosité |
| Base colour | `color` | Couleur |

Les profils s’appliquent aussi à `shaderixel.exchange`. La recette et les métadonnées sont écrites dans le dossier de travail. Shaderixel reste indépendant.

## 14. Auditer uniquement la sélection

Indiquer dans **Input** un fichier JSON listant les GLB choisis, puis lancer **Exchange → Audit list**. Le traitement ne parcourt aucun répertoire. Exemple sous Linux avec des chemins à adapter.

```json
[
  {"path": "/data/F08.glb", "profile": "qanga", "center": [0,0,0], "direction": [0,0,1], "minimum_cm": 10},
  {"path": "/data/FA16.glb", "profile": "full"}
]
```

Le SDK propose `app.quality_batch(items, workspace, profile="qanga", raster=True, uv_overlaps=True, roundtrip=True)`. La liste contient de 1 à 256 éléments. Les fichiers sont traités successivement et le rapport JSON est actualisé après chacun. `complete` indique que la liste a été parcourue et `valid` indique que les contrôles demandés sont satisfaits. Une erreur sur une pièce est consignée avec son chemin et laisse le lot continuer. Une valeur `null` pour `uv_overlap_pairs` indique une mesure non demandée. Les bords bruts et les bords après soudure exacte sont séparés. En cas de conflit d’orientation, consulter `flip_count` et les 128 premiers `flip_faces` avant d’envisager une réparation.

L’option `roundtrip` crée une scène isolée par fichier, sauvegarde le document et son dossier `.assets`, vide la scène, rouvre le document, vérifie les ressources et compare le GLB réexporté à l’original. Chaque essai conserve son propre dossier. Prévoir de l'espace pour les documents, les surfaces et leurs cartes. Aucun fichier source n’est remplacé.

## 15. Examiner une référence avec Qwen3-VL 8B

Dans **Quality**, renseigner éventuellement **Reference** et lancer **Local Qwen review**. La revue locale conserve la vue courante recadrée, une vue du dessous et la référence éventuelle. Les mesures sont calculées par MeshShade. Le texte du modèle peut être erroné et ne valide aucune édition. `app.quality_review(obj, workspace, reference="cible.png", columns=17, rows=17, spacing_cm=4)` renvoie les vues, le texte, les mesures et un indicateur `stale` si la scène a changé pendant l’analyse.

## Rejouer les tests ciblés

Avec le Python du composant **geometry**, exécuter `python -B tests/production_sample.py CHEMIN_CLI DOSSIER_QANGA DOSSIER_ALIEN_TRELLIS DOSSIER_TRAVAIL`. Le premier dossier contient les copies `F08.glb`, `B19.glb`, `C18.glb` et `A17-final.glb`. Côté Alien, le test ouvre FA13 et FA16. Le test `tests/reconstruction_integration.py` avec `--bake` ajoute AL03. Les empreintes des six GLB sont vérifiées avant et après. Les tests contrôlés des faces inversées de C18 et des 104 triangles UV de A17 sont générés uniquement dans le dossier de travail.
