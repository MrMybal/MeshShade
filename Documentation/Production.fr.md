# Sculpture et production dans MeshShade

Ouvrir **File → AI Reconstruction**. Choisir un dossier de travail absolu dans **Workspace**. Utiliser un dossier par pièce et conserver les entrées d’origine. Les onglets **Organic**, **Production** et **Workflow** partagent les mêmes opérations que la CLI, MCP et le [SDK Python](../scripts/meshshade_sdk.py).

La sculpture, les contraintes géométriques et la comparaison multivue s’exécutent en C++. Installer **geometry** pour les GLB, les fichiers de surface TRELLIS et la retopologie avec dépliage. Les composants **segmentation**, **trellis** et **qwen** sont facultatifs. [Installation et configuration distante](Reconstruction.fr.md) · [Mesures, UV et profils PBR](Qualite.fr.md)

## Reprendre un GLB sans perdre la source

1. Dans **Exchange**, renseigner **Input** puis **Open static GLB**. Choisir une pièce statique indépendante avec ses modificateurs appliqués.
2. Dans **Regions**, protéger les sommets à conserver. Pour une arche, placer la boîte à l’intérieur de l’ouverture puis cliquer sur **Keep box clear**. Le contrôle considère le contact comme une intersection. Il s’applique à l’objet mémorisé. Pour traiter une autre copie, rétablir sa boîte sur cette copie.
3. Dans **Organic**, déplacer la boîte de travail sur le défaut. Les limites, le fondu, la longueur d’onde et la position du plan sont en mètres locaux. La force et le déplacement maximal sont en centimètres. Le fondu s’étend vers l’extérieur de la boîte.
4. Essayer **Preview edit**. Vérifier les contacts, le déplacement et les variations de densité UV. **Apply to copy** masque la source et sélectionne la copie. Si la scène a changé, refaire l’aperçu.
5. Dans **Production**, vérifier les identifiants source et cible. Au besoin, choisir la source avec **Use selection as source**, puis sélectionner la copie dans la scène.
6. Lancer **Compare 7 views** puis **Adaptive projection**. Examiner la planche et le masque. Pour appliquer la cuisson au matériau, utiliser **Attach if coverage passes**. Contrôler le GLB final dans **Exchange** et **Quality**.

## Sculpture, reconstruction et variantes · phases 16, 19 et 21

`mesh.organic` travaille sur une base lissée et conserve une fraction réglable du relief fin avec `detail` entre 0 et 1. Les sommets de couture coïncidents partagent leur déplacement et le masque le plus protecteur. Le déplacement maximal limite chaque sommet. Les valeurs d’épaisseur sont des objectifs locaux à recontrôler avec `mesh.thickness`.

| Modes | Usage |
|---|---|
| `inflate`, `carve`, `relax` | Déplacer selon la normale ou lisser dans le plan tangent. Une empreinte creusée conserve la connectivité. |
| `solidify`, `flatten`, `squash` | Rechercher la face opposée par rayon, rapprocher la base d’un plan ou comprimer selon un axe. |
| `patch` | Lisser le relief dans la région ou adapter la surface à un guide MSF. Régler `search_m` et le fondu pour contrôler le raccord. |
| `organic`, `asymmetric`, `erode`, `fracture` | Varier le relief avec une graine et une longueur d’onde reproductibles. Pour `erode`, `chips` règle la profondeur des éclats, 0 donne une usure régulière. La fracture simule un sillon. |

`mesh.organic.bridge` relie deux boucles ouvertes disjointes du même maillage. Donner deux tableaux `first` et `second` d’indices de sommets en ordre cyclique, de taille égale, avec le même départ géométrique. Examiner l’aperçu avant `apply=true`. Refaire l’atlas et la projection après ce changement de topologie.

**Create 4 variants** propose quatre déformations. Le SDK accepte de un à huit modes par appel de `mesh.organic.variants`. Les variantes trop proches sont filtrées par écart quadratique moyen avec `min_difference_cm`. La première copie acceptée apparaît dans la scène. Les autres sont masquées.

## Reprojection et comparaison · phases 17 et 18

- `mesh.compare_views` cadre les deux surfaces dans le même repère local. Les colonnes montrent face, droite, dos, gauche, dessus, dessous et trois quarts. Les lignes montrent source, copie et différence. Sur la dernière, le rouge indique une perte de silhouette, le cyan un gain et le gris une zone commune.
- L’IoU est l’aire commune divisée par l’aire de l’union des silhouettes. Le seuil `minimum_iou` porte sur la moins bonne vue mesurable. Une silhouette identique peut masquer une déformation intérieure. Lire aussi la variation de profondeur et les distances dans les deux sens, échantillonnées sur au plus 8 192 sommets par direction.
- **Local Qwen review** ajoute l’avis de Qwen3-VL 8B à la planche et aux comptes de pixels. **Reference** peut contenir une image supplémentaire. L’avis n’intervient dans aucune décision de validation.
- `material.adaptive_project` estime les distances sur au plus 4 096 sommets de la cible. La cage utilise le 95e centile et la récupération au point le plus proche le 99e, sous le plafond `limit_cm`. Vérifier l’alignement et l’atlas UV0 avant la cuisson. Le seuil de défauts par défaut vaut 1 %.
- Dans `review.png`, le rouge indique un texel sans correspondance et le vert un recours au point le plus proche. Le bleu signale une forte variation de densité lorsque les triangles sont comparables. Sur des parois fines, vérifier que les texels verts proviennent du bon côté. Cette carte reste séparée du matériau. `shaderixel.exchange` peut la joindre au GLB et à la recette Paint 3D pour Shaderixel.

## Retopologie et import Unreal · phase 20

Sur l’onglet **Surface**, **Prioritize detail inside Regions box** pondère la réduction dans la boîte sélectionnée. Le SDK accepte `focus` avec `min`, `max` et `weight` de 1 à 8. La retopologie produit des triangles et un UV0. Sur une surface brute morcelée, essayer `mesh.reconstruct_volume` sur copie avant la simplification. Vérifier ensuite les ouvertures, les détails et les îlots UV.

**Production → Unreal package → Prepare LOD package** attend un maillage statique avec UV0 et une échelle positive. Les emplacements de matériaux, les couleurs de sommet et un UV1 existant sont conservés. Sans UV1, un second canal est créé pour la lightmap. Aucun composant IA ni Blender n’est nécessaire. Le nom commence par `SM_`. Par défaut, le pivot est à la base. Le SDK accepte aussi `centre` et `origin`. Une hauteur facultative redimensionne uniformément la pièce.

Chaque niveau refusé donne sa raison dans `message`. `accept` admet les défauts voulus, par exemple `uv_overlap_pairs` pour des UV répétés ou en miroir et `self_intersections` pour des pièces qui se traversent. `profile` impose les mêmes textures à tous les emplacements. Sans ce réglage, seuls les canaux communs sont contrôlés.

Le dossier contient un GLB par niveau, un second canal UV pour l’éclairage, `collision.obj` en centimètres avec Z vertical et un manifeste `game.json`. Vérifier `valid` et les niveaux produits. Une boîte de passage `clearance` est transformée avec la pièce et contrôlée sur chaque niveau. Les volumes convexes sont découpés autour du passage, ce qui peut augmenter le nombre final de boîtes. Ils restent approximatifs. Dans Unreal, associer les LOD et collisions, vérifier le pivot, l’échelle et les passages, puis choisir le réglage Nanite. Le manifeste enregistre cette préférence. L’opération laisse le projet Unreal intact.

## Construire et reprendre un graphe · phase 22

Dans **Workflow**, créer un exemple à partir du GLB indiqué dans **Input**, ou placer le chemin d’un graphe dans **Input** et cliquer sur **Load JSON from Input**. Déplacer les nœuds, sélectionner la destination, désigner la source, le champ de sortie et le paramètre d’entrée puis choisir **Connect**. Valider chaque modification JSON avec **Update arguments**. Utiliser **Check links**, **Save graph**, puis **Run / resume**.

Un graphe contient de 1 à 64 nœuds. Les clés sont uniques. Les références `$node/clé/champ` désignent une valeur scalaire transmise par un lien turquoise. Pour attendre un contrôle sans transmettre de valeur, choisir le nœud de contrôle comme source et cocher **Wait for source**. Cette dépendance apparaît en orange et dans le tableau `after`. Le contrôle des liens repère les cycles et sources manquantes avant le calcul. Les arguments et champs de sortie sont vérifiés lors de l’exécution.

```python
from pathlib import Path
from meshshade_sdk import Client

work = Path("travail").resolve()
nodes = [
    dict(key="source", op="asset.open", args=dict(input=str(Path("piece.glb").resolve()))),
    dict(key="edit", op="mesh.organic", args=dict(
        id="$node/source/id", mode="organic", min=[-1, -1, 0], max=[1, 1, 1],
        seed=56, amount_cm=1, max_move_cm=2, detail=0.9, apply=True)),
    dict(key="views", op="mesh.compare_views", args=dict(
        source="$node/source/id", target="$node/edit/id", minimum_iou=0.97)),
]
with Client("meshshade-cli") as app:
    result = app.run_graph(nodes, work, schedule=dict(policy="local"))
    print(result["report"], result.get("document"), result.get("blocked"))
```

Ajouter `scripts` au chemin Python et adapter les chemins, la région et les seuils. Chaque exécution travaille dans une scène isolée. `run-…/graph.json` conserve le graphe et `progress.json` les résultats. Un contrôle bloquant interrompt les étapes suivantes. En cas de succès avec une scène non vide, ouvrir `result.meshshade` en gardant son dossier de ressources. Les traitements de fichiers peuvent aussi produire des sorties indépendantes comme une surface retopologisée.

Pour reprendre, rouvrir le graphe dans le même espace de travail. Les opérations de scène sont rejouées. Les traitements compatibles réutilisent les sorties dont les empreintes, paramètres et reçus concordent dans `.meshshade-ai`. Une modification d’entrée invalide le calcul correspondant. Les réglages de routage globaux sont choisis au lancement.

## Mémoire et calcul distant · phase 23

Dans **Workflow → Hardware and routing**, choisir **Local only**, **Best eligible worker** ou **SSH only**. Utiliser **Plan TRELLIS** avant un calcul coûteux. Les alias SSH de confiance proviennent de `MESHSHADE_AI_SSH` ou de `MESHSHADE_AI_PEERS` séparés par des virgules. Le réglage distant peut envoyer les fichiers d’entrée aux machines choisies. Installer au préalable les composants utiles sur chaque machine.

```python
schedule = dict(policy="auto", peers=["calcul"], reserve_ram_mb=4096,
                allow_reduce=True, cache_mb=32768)
plan = app.invoke("ai.scheduler.inspect", component="trellis",
                  resolution=1024, reserve_mb=3072, schedule=schedule)
```

Les étapes compatibles de génération, texture, retopologie et traitement d’image peuvent changer de machine. Chaque étape est exécutée sur une seule machine à la fois. Les opérations de scène et de cuisson restent locales. La planification tient compte de la RAM disponible, de la réserve GPU, des composants et de l’espace libre. Les réserves sont des estimations contrôlées avant exécution. La consommation des autres programmes peut changer pendant l’inférence. Un échec de ressources autorise une nouvelle tentative sur une autre machine, ou à résolution inférieure pour TRELLIS uniquement si `allow_reduce` est activé. La limite de cache bloque le démarrage d’un nouveau calcul si le dossier dépasse déjà le seuil. Aucun fichier existant n’est supprimé.

Le mode GPU de Qwen exige un seul GPU NVIDIA détecté et au moins 12 288 Mio après réserve. Dans les autres cas, le moteur utilise le processeur. Pendant les traitements, MeshShade échantillonne les compteurs mémoire. Si la VRAM observée franchit la réserve, MeshShade interrompt le processus GPU. Qwen peut reprendre sur CPU après vérification de la RAM. Les relevés périodiques ne garantissent pas une limite physique entre deux mesures.

## Ajustement guidé par une image · phase 24 expérimentale

Dans **Organic → Image-guided patch**, choisir une image avec transparence, définir le recadrage normalisé gauche, haut, droite, bas et la zone 3D visée. Utiliser **Preview donor** puis **Fit to copy**. Pour répéter l’essai sur une autre machine, récupérer le `dual.npz` du calcul et activer **Resume donor**. Le composant geometry suffit pour reprendre cette surface.

TRELLIS.2 génère une surface de référence à partir du recadrage. MeshShade l’ajuste à la boîte puis déplace les sommets existants dans la zone et son fondu. Le masque et le plafond de déplacement restent actifs. Cette méthode conserve la connectivité. Elle ne crée pas de nouveaux membres et ne réalise pas d’inpainting volumique natif. Vérifier visuellement les raccords et la projection avant de retenir la copie.

## Vérification · phase 25

`ctest --test-dir <build> --output-on-failure` inclut les contrôles synthétiques du [graphe, de la sculpture et du routage](../tests/production_tools_test.py). Le [test de production](../tests/production_pipeline.py) est volontairement séparé. Il attend les quatre fichiers QANGA nommés dans le script, le dossier Trellis Alien, le GLB FA13 préparé et un espace de travail. Il n’énumère aucun catalogue. Lancer avec le Python de geometry disposant de NumPy et Pillow.

```text
python tests/production_pipeline.py <cli> <qanga> <alien> <FA13.glb> <travail> --donor <dual.npz>
```

L’option `--generate` utilise le recadrage de FA13 et les composants installés à la place du donneur fourni. Elle peut réutiliser un calcul identique vérifié. Chaque essai écrit son propre `verified-…/evidence.json` avec empreintes des sept entrées et chemins des résultats. Le contrôle relit les UV1 et les collisions exportées. Une réussite ne vaut pas validation dans le moteur ni approbation artistique.
