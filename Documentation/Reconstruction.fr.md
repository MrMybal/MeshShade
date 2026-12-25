# Reconstruction dans MeshShade

Ouvrir **File → AI Reconstruction**. Les traitements écrivent dans un dossier de travail choisi par l’utilisateur. Privilégier un dossier local par pièce. Les contrôles et les outils de scène sont aussi accessibles par la CLI, le SDK Python et MCP.

Pour les phases 9 à 15, consulter le [guide du contrôle de production](Qualite.fr.md). Il décrit le parcours de reprise d’un GLB existant dans les onglets **Exchange**, **Regions** et **Quality**.

Pour les phases 16 à 25, consulter le [guide de sculpture et de production](Production.fr.md). Il couvre les onglets **Organic**, **Production** et **Workflow**, ainsi que le calcul local ou distribué.

## Installer seulement les composants utiles

Dans **Components**, utiliser **Inspect hardware** puis **Installed components**. Sélectionner un composant, vérifier ses conditions et l’espace disponible, cocher la confirmation et cliquer sur **Install / verify**. **Verify files** relit les fichiers et compare leurs empreintes au reçu local. Un échec laisse un journal `install.log` dans le dossier du composant. Relancer l’installation après correction.

| Composant | Usage | Espace libre demandé avant installation |
|---|---|---:|
| geometry | Lecture de surfaces, simplification triangulaire, xatlas et finition GLB | 500 Mio |
| segmentation | Détourage U²-NetP sur CPU et découpe avec canal alpha | 600 Mio |
| qwen | Qwen3-VL-8B-Instruct Q4_K_M et projecteur Q8, llama.cpp Vulkan ou CPU | 6 500 Mio |
| trellis | LocalMesh Engine, TRELLIS.2, DINOv3, PyTorch CUDA et extensions | 30 000 Mio |

Ce sont des seuils de départ. Le cache des téléchargements, les compilations et les projets occupent de la place supplémentaire. L’application distribue les scripts. Les modèles et environnements IA facultatifs restent dans le stockage utilisateur. MeshStudio n’est nécessaire à aucune étape.

- Sous Windows le chemin par défaut est `%LOCALAPPDATA%\MeshShade\ai`. Sous Linux il se trouve dans `$XDG_DATA_HOME/MeshShade/ai` ou `~/.local/share/MeshShade/ai`.
- Définir `MESHSHADE_AI_HOME` avant le démarrage pour choisir un autre disque. Utiliser des dossiers distincts pour Windows et Linux. Ne pas déplacer un environnement Python déjà créé.
- L’hôte des scripts utilise Python 3.11 ou plus récent, fourni par la distribution ou désigné par `MESHSHADE_PYTHON`. Si nécessaire, MeshShade récupère uv sur x64 et prépare Python 3.12 dans les environnements privés.
- TRELLIS requiert Git, NVIDIA et un accès Hugging Face autorisé au [modèle DINOv3](https://huggingface.co/facebook/dinov3-vitl16-pretrain-lvd1689m). Configurer cet accès sur la machine de calcul avant l’installation. Ne jamais mettre de secret dans une recette. Sous Linux, fournir le compilateur CUDA 12.8 (`nvcc`), un compilateur C++ compatible et les outils de compilation. Prévoir du temps pour FlexGEMM, CuMesh et o-voxel. Les distributions des composants ont leurs propres conditions.

## Choisir une stratégie mémoire

**Inspect hardware** interroge la RAM disponible, les limites Linux cgroup v2, le disque et les GPU visibles par `nvidia-smi`. **GPU** est l’index NVIDIA. **Reserve MiB** permet de laisser une marge supplémentaire. La réserve effective est au moins égale au maximum de 1 024 Mio, 10 % de la VRAM et la valeur demandée (2 048 Mio par défaut). Le calcul se base sur la mémoire libre juste avant chaque étape.

Pour un premier essai T4 ou L4, utiliser une grille de 512, une texture de 512 ou 1 024 et un seul traitement à la fois. Les minima après réserve sont de 7 500, 11 500 et 20 500 Mio pour les grilles 512, 1 024 et 1 536. Une texture 4 096 impose au moins 12 000 Mio. Les textures utilisent au plus une grille 1 024. Ces seuils sont des heuristiques. Une forme dense peut dépasser le budget. Les essais de profils T4 et L4 sont simulés.

MeshShade active le mode économe sous 22 000 Mio, limite les allocations PyTorch et traite la convolution explicite par blocs de lignes avec leur voisinage complet. Le verrou par GPU concerne les processus partageant le même stockage. Chaque moteur se termine à la fin de son étape. Les mesures de mémoire libre de la machine, quand elles sont disponibles, incluent les autres processus. Le pic PyTorch ne mesure que les allocations suivies par PyTorch. Pour Qwen, le mode CPU est retenu si le budget GPU est trop faible ou si plusieurs GPU NVIDIA sont visibles.

## De la référence au fichier livré

1. Renseigner **Workspace**, **Input** et **Reference** avec des chemins absolus. Conserver l’original. Dans **References**, demander une analyse ou une comparaison. **Render selection and compare** utilise la caméra active et un rendu Vulkan du maillage sélectionné. Les propositions de découpe sont à vérifier. Les coordonnées gauche, haut, droite, bas vont de 0 à 1. **Crop only** conserve l’alpha. **Isolate subject** produit une image détourée et son masque. Le texte de Qwen n’exécute aucune commande.
2. **Use result as input**, puis **Surface → Decode image** produit `dual.npz` avec les tableaux `v` et `f` et une copie de travail `surface.msf` en mètres, Z vers le haut. L’échelle correspond au grand axe. **Add to scene** ouvre la copie sans cuisson des textures. **Recover dual.npz locally** relit une ancienne surface compatible, y compris les archives du pilote AL03. Le NPZ contient des triangles décodés. Les latents et les matériaux ne sont pas inclus.
3. Vérifier la topologie. Dans **Regions**, définir une boîte locale en mètres. **Protect** fixe la crête via le masque de sculpture. **Keep box clear** mémorise le volume de passage pour l’objet courant. Déplacer ensuite la boîte d’édition sur un appui et essayer **Move**, **Relax** ou **Rebuild region**. Une intersection détectée empêche l’application. Le test détecte les contacts triangle-boîte et ne déduit pas si une boîte entièrement enfermée dans un solide est vide. La reconstruction locale est un lissage itératif à connectivité constante. Utiliser la reconstruction volumique pour changer la topologie. Contrôler à nouveau les ouvertures après chaque opération volumique.
4. Si la simplification reste très au-dessus du budget, examiner les composantes et reconstruire une copie volumique avec des zones protégées si nécessaire. **Selected high to UV mesh + bake** garde la source et crée un maillage triangulé avec UV0 et cartes reprojetées. Le rattachement s’arrête au-delà de 5 % de rayons manqués. Vérifier `miss_mask.png` et les coutures. Pour une correction ponctuelle, `uv.repair` demande l’UV d’origine, la résolution et un déplacement en texels. Refaire la cuisson après modification.
5. Avec une référence détourée et une source haute sélectionnée, **Selected high + reference to finished PBR GLB** enchaîne simplification, UV, reprojection, texturage et finition. La géométrie et les UV du maillage de travail sont conservés. Une texture seule reste une étape intermédiaire. La finition écrit les tangentes, convertit la normale DirectX si nécessaire et groupe occlusion, rugosité et métal. Elle cible un maillage statique à un matériau et un atlas UV0.
6. Dans **Exchange**, valider le GLB puis préparer le lot Paint 3D. Le contrôle porte sur les liaisons par primitive, les attributs, les tampons et les en-têtes des images intégrées. Vérifier séparément le rendu, les coutures, les épaisseurs et le dégagement. La recette `paint3d.json` s’utilise avec le pilote batch de Shaderixel sur la même machine. Le fichier `channels.json` accompagne les masques. Pour le retour dans MeshShade, utiliser `material.shaderixel_textures` avec les cartes exportées. Shaderixel reste une application indépendante.

**Open finished PBR mesh** charge la surface et les trois cartes PNG dans MeshShade sans Blender. Le bouton apparaît à la fin du traitement ou après **Last workspace job** si la finition est la dernière étape du dossier. Pour les autres fichiers GLB, la commande d’import générale conserve ses prérequis habituels.

Si une cuisson refuse des îlots UV superposés, reprendre la simplification avec un autre budget ou corriger les UV avant de relancer la cuisson. Le seuil de rayons manqués ne dispense pas de contrôler les chevauchements.

## Reprise et exécution distante

Dans le dossier de travail, `.meshshade-ai` contient les recettes, les journaux, les statistiques et les résultats. **Last workspace job** ou `ai.job.status` affiche le dernier état. Pour reprendre, relancer les mêmes étapes avec les mêmes entrées. Seuls les résultats de fichiers terminés dont les empreintes correspondent sont réutilisés. Un calcul interrompu en cours de diffusion recommence son étape. Si un `dual.npz` complet existe, il peut être récupéré directement. Les modifications de scène doivent être enregistrées dans le projet pour survivre à la fermeture de l’éditeur.

Pour un serveur Linux, installer MeshShade avec CMake et rendre le répertoire `bin` accessible dans le PATH de la session SSH non interactive. Installer sur le serveur les composants des étapes distantes. Configurer un alias SSH fiable et sa clé d’hôte, puis définir `MESHSHADE_AI_SSH` sur le poste client. Vérifier que la connexion fonctionne en mode non interactif. Cocher **SSH peer** uniquement si le transfert des fichiers d’entrée vers cette machine est voulu.

Le client invoque `meshshade-reconstruction-peer` sur l’alias configuré. Le protocole utilise des flux binaires avec contrôle SHA-256, limités à 1 Gio par fichier. Les résultats restent dans le dossier local et dans `remote` du stockage du serveur. Aucun serveur HTTP n’est ouvert. La reprise locale, les éditions, la cuisson native, la finition et Shaderixel restent sur le poste. Un notebook Colab sans accès SSH peut continuer à échanger des fichiers NPZ manuellement.

## Exemple Python

```python
from meshshade_sdk import Client

with Client("meshshade-cli") as app:
    print(app.invoke("ai.hardware.inspect"))
    print(app.invoke("ai.components.list"))
    # Utiliser les composants installés depuis le panneau.
    result = app.decode("arche.png", "work/arche", seed=42, resolution=512, size_m=6)
    high = result["steps"][-1]["result"]["id"]
    print(app.invoke("mesh.analyze_topology", id=high))
    app.invoke("mesh.surface.save", id=high, path="work/arche/revision-01.msf")
```

`Client.reconstruction` accepte jusqu’à 32 étapes. Une valeur d’argument peut référencer `$previous.id`, `$previous.output`, `$previous.surface` ou un résultat antérieur comme `$steps/3/result/maps/normal`. Chaque édition validée a son propre historique. Un contrôle négatif arrête la suite et conserve les étapes déjà réalisées.

Pour finir un maillage déjà inspecté, utiliser `app.project_low(high, "work/arche", faces=30000, resolution=1024, reference="detourage.png", seed=42)`. Sans le paramètre `reference`, cette fonction s’arrête après la reprojection. Lire le champ `ok` avant d’utiliser `output`. La comparaison accepte un angle de vue en radians, par exemple `app.compare_reference(high, "arche.png", "work/arche", view={"yaw": 0.1, "pitch": 0.12})`. Le cadrage automatique conserve la direction de la caméra en l’absence de ces options.

## Vêtement ou accessoire TRELLIS.2 pour CyCharStudio

1. **Référence et volume.** Détourer une veste, une coiffure ou une paire de lunettes dans **References**. Régler la longueur réelle du grand axe et décoder avec TRELLIS.2. Conserver la surface haute et le fichier `dual.npz`.
2. **Retopologie, UV et cuisson.** Sur la copie de travail, corriger les parties flottantes, garder les ouvertures et placer la pièce sur le corps neutre. Utiliser **Selected high to UV mesh + bake**. Vérifier la couverture, les normales, le dépliage et la carte des rayons manqués. Conserver la pièce basse avec ses cartes.
3. **Corps canonique.** Dans **Quality → Canonical topology**, sélectionner le corps neutre, cliquer sur **Use selected neutral**, sélectionner l’archétype et lancer **Verify selection**. Le contrôle exige les mêmes sommets, les mêmes indices de polygones dans le même ordre et les mêmes UV0 et UV1 par indice. Il signale les coutures séparées, les normales opposées et les faces dégénérées ou retournées. La correspondance miroir provient du neutre autour de X = 0 par défaut. Les faces sont comparées en inversant leur orientation, indépendamment de la diagonale des quads. Une expression peut donc être asymétrique. Les défauts déjà présents dans la référence figurent dans `original` et les autres dans `new`. Seuls les défauts nouveaux refusent le maillage, sauf avec `strict=true`. Régler `plane` et `tolerance` en mètres. Utiliser `mirror_axis="Y"` pour un personnage orienté vers +X. Utiliser `symmetry=False` pour une référence volontairement asymétrique.
4. **RBF et skinning.** Les trois maillages doivent partager le même repère local de repos, en mètres, Z vers le haut. Intégrer le placement dans les sommets avant le calcul. Les transformations d’objet et la pose animée sont ignorées. Partir d’un neutre déjà lié. Recaler son armature sur l’archétype, ajuster la pièce basse puis lui transférer les poids du corps cible. Les opérations remplacent les données de l’objet destinataire et sont annulables.
5. **Échange.** Contrôler une flexion des épaules et des coudes avant de livrer. Exporter le vêtement lié avec `scene.export_file` au format GLB ou glTF 2.0 intégré. L’échange utilise Blender. Les canaux `JOINTS_1` et `WEIGHTS_1` complètent la première série si nécessaire. Pour CyCharStudio, joindre le corps cible avec le même squelette et, au besoin, le fichier de deltas.

Exemple à exécuter dans une session SDK `app` ouverte sur le projet préparé. Les variables `base`, `cible` et `veste` sont les identifiants des trois objets. Les deux premières étapes peuvent utiliser `app.decode(...)` puis `app.project_low(...)`. L’identifiant de la pièce basse figure dans `projection["steps"][2]["result"]["id"]` après vérification de `projection["ok"]`.

```python
controle = app.verify_canonical(base, cible)
if not controle["valid"]:
    raise ValueError(controle)

app.refit_armature(base, cible, controls=128)
app.rbf_fit_asset(base, cible, veste, controls=128, push_outside_margin=0.003)
app.transfer_skin(cible, veste, max_influences=8, smoothing_iterations=2,
                  smoothing_strength=0.35, min_normal_dot=0.1, max_distance=0.08)
app.invoke("scene.export_file", id=veste, path="veste.glb")
app.invoke("scene.save", path="personnage.meshshade")
```

Le champ Wendland C2 accepte de 1 à 512 contrôles, avec 96 par défaut. `radius=0` choisit automatiquement le rayon de support. `regularization` vaut 1e-7 par défaut. La marge facultative repousse les sommets contre les triangles orientés vers l’extérieur. Vérifier aussi les intersections entre faces, notamment sur une pièce basse à grands triangles. Le transfert recherche le triangle admissible le plus proche puis interpole, conserve les quatre ou huit influences dominantes et normalise après chaque passe. Si un sommet n’a aucun triangle admissible, vérifier le repère et les filtres. Pour annuler ensemble déformation et liaison en cas d’échec, passer `transfer_skin=True` et les options de transfert à `rbf_fit_asset` et omettre l’appel séparé à `transfer_skin`.

### Identité, style et correctifs FACS

Dans **Sculpt** ou **Organic → Morph targets**, nommer une cible puis choisir **Create or edit solo**. Chaque coup de brosse extrait le delta de cette forme à poids 1 par rapport au neutre. **Finish sculpt** rétablit le mélange des poids courants. Garder la connectivité fixe. Pour une forme déjà sculptée sur une copie de même topologie, utiliser directement le SDK.

```python
app.morph_extract_delta(base, cible, "Style_A", category="Style")
app.morph_apply(base, "Style_A", weight=0.5)
forme = app.invoke("mesh.read", id=base, evaluated=True)
app.morph_export_cydna(base, "identite.cydnapack", name="Style_A", part="Body", forward="+Y")
app.morph_export_cydna(base, "identite.json", name="Style_A")
```

`mesh.read` sans option retourne le neutre. Le mélange précède les modificateurs et le skinning. Désactiver les modificateurs avant l’export des cibles. Le glTF conserve les noms, les poids courants et les deltas de position et de normale. Les courbes d’animation de poids ne sont pas importées. Les projets qui utilisent des morphs, plus de 128 os ou le mode huit influences sont enregistrés au moins en version 10. Les formats précédents restent lisibles.

Le fichier `.cydnapack` est une banque de morphs binaire CyDNA v1. Le chargeur `cydna::loadArchetypePackFile` lit le neutre triangulé, les UV0 et les tableaux creux de `SparseMorphDelta`. Les identifiants dérivent du nom UTF-8. Choisir la catégorie à la création ou à l’extraction parmi `Style`, `BodyIdentity`, `FaceIdentity`, `AnatomicalSlider` (par défaut), `Asymmetry`, `FacsExpression` et `FacsCorrective`. Conserver l’ordre des cibles PCA. Le pack contient les formes à pleine amplitude. Les poids courants restent dans le projet, le glTF et le JSON.

Une banque décrit une seule partie, `Body` par défaut. Les autres choix sont `Head`, `EyeLeft`, `EyeRight`, `Mouth`, `Eyelashes` et `Eyebrows`. La tuile CyDNA correspondante est affectée à tous les sommets. Livrer l’armature et le skinning via le GLB. Le paramètre `forward` indique l’avant du neutre MeshShade. Avec `+X` par défaut, le point (x, y, z) devient (100x, −100y, 100z) en centimètres. Avec `+Y`, il devient (100y, 100x, 100z). L’export inverse l’ordre des coins pour respecter le changement de repère et garde les normales sans facteur d’échelle.

Le JSON d’échange en coordonnées MeshShade utilise `schema="meshshade.cydna.morphs.v1"`, `vertex_count`, `units="metre"`, `up="Z"` et `targets`. Chaque cible contient `name`, `category`, `weight`, `count` et `deltas`. Une ligne est de la forme `[index, [dx,dy,dz], [dnx,dny,dnz]]`, avec indices à partir de zéro, uniques, croissants et relatifs au neutre. Les indices absents ont un delta nul. Additionner les deltas pondérés au neutre puis normaliser les normales. Omettre `name` à l’export pour inclure toutes les cibles. Vérifier le nombre et l’ordre des sommets avant lecture.

Les appels JSONL du CLI et les appels MCP partagent le registre de la session. Garder le même processus pour conserver les identifiants de scène. `id` désigne l’objet modifié ou inspecté.

| Opération | Autres paramètres principaux |
|---|---|
| `mesh.verify_canonical` | `reference`, `symmetry`, `tolerance`, `mirror_axis`, `plane`, `strict` |
| `rig.refit_armature` | `base_body` |
| `mesh.rbf_fit_asset` | `base_body`, `target_body`, `push_outside_margin`, `transfer_skin` |
| `rig.transfer_skin` | `source`, `max_influences`, `smoothing_iterations`, `smoothing_strength`, `min_normal_dot`, `max_distance` |
| `mesh.morph.extract_delta` | `target`, `name`, `category`, `weight` |
| `mesh.morph.edit` | `name` pour isoler la cible, absent pour terminer |
| `mesh.morph.apply` | `name`, `weight` absolu |
| `mesh.morph.remove` | `name` |
| `mesh.morph.export_cydna` | `path`, `name` facultatif, `part` et `forward` pour le pack |

### Composer un visage par zones

Tous les visages doivent partager les mêmes sommets et les mêmes polygones. Peindre un masque dans **Sculpt**, ouvrir **Zones**, saisir un nom et choisir **Store mask**. **Show** affiche la zone en couleur sans modifier le masque, **Load** la remet dans le masque et **Copy zones from** reprend toutes les zones d’un autre visage. Un bord progressif donne un raccord plus doux.

Ouvrir ensuite **Face**. Chaque zone a une ligne. Choisir le donneur, puis régler **Shape**, **Size** et **Place** de 0 à 1. **Random** tire un donneur et des poids pour chaque zone en une seule étape d’annulation. **Freeze face** fixe le résultat dans le neutre et accorde les expressions aux donneurs. Une zone nommée `head` ou `tete` sert seulement de repère pour la position des autres.

```python
app.zone_store(base, "nez")                      # le masque peint devient une zone
app.zone_copy(base, autre)                       # mêmes zones sur un autre visage
r = app.morph_extract_zone(base, donneur, "nez", "nez_A", split=["shape", "size", "position"])
print(r["size"], r["seam_gap_mm"], r["max_move_mm"], r["flipped_faces"])
app.morph_apply(base, "nez_A", 1)
app.morph_apply(base, "nez_A_size", 0.5)
app.morph_save(base, "visage.msmorph")
app.morph_freeze(base)                           # toutes les cibles FaceIdentity
```

Le donneur est tourné, déplacé et mis à l’échelle pour que sa peau coïncide avec celle du neutre dans un anneau autour de la zone. `ring` fixe les poids de zone qui délimitent cet anneau, `[0.02, 0.4]` par défaut. `size` donne l’échelle trouvée et `seam_gap_mm` l’écart restant au raccord. Une zone en deux parties séparées par le plan de symétrie, comme les yeux, est calée de chaque côté. `mirror=true` rend la forme symétrique autour de `plane`. Avec `rigid_parts`, activé par défaut, une partie fermée comme un œil se déplace sans se déformer.

Le poids 0 redonne le neutre exact et aucun point hors de la zone ne bouge. Contrôler `flipped_faces`. Des paupières de formes très différentes peuvent retourner de petites faces dans le pli.

Les cibles s’enregistrent avec `mesh.morph.save` dans un fichier MSMORPH1 lié aux triangles du neutre. Les positions sont exactes. Les normales tiennent sur 4 octets par défaut, `normals="exact"` les garde entières et `normals="none"` les recalcule à la lecture. Avec `format="ue27"`, `mesh.morph.load` lit un fichier `.morph` ou un dossier, soit un indice int32 et trois float32 en centimètres par ligne.

`scene.save` écrit les grands tableaux dans un fichier binaire sous `Nom.assets` à partir de 16 Mio. Garder ce dossier avec le projet. `binary=true` force ce fichier et `binary=false` garde tout dans le JSON. Les projets avec des zones ou un fichier binaire utilisent la version 12.

| Opération | Autres paramètres principaux |
|---|---|
| `mesh.zone.store`, `mesh.zone.remove` | `name` |
| `mesh.zone.load` | `name`, `combine` : `replace`, `add`, `subtract` ou `intersect` |
| `mesh.zone.list` | aucun |
| `mesh.zone.copy` | `source` |
| `mesh.morph.extract_zone` | `target`, `zone`, `name`, `split`, `ring`, `head`, `mirror`, `mirror_axis`, `plane`, `rigid_parts`, `weight`, `category` |
| `mesh.morph.freeze` | `names` facultatif |
| `mesh.morph.save` | `path`, `names`, `normals`, `replace` |
| `mesh.morph.load` | `path`, `format`, `names`, `weight`, `category` |
| `mesh.surface.save` | `path`, `keep_uv`, `blocks` : `morphs`, `zones`, `skin` |

Les fichiers sont en petit-boutiste. MSMORPH1 commence par les 8 caractères `MSMORPH1`, le nombre de sommets (uint64), l’empreinte des triangles (uint64) et le nombre de cibles (uint32). Chaque cible contient son nom et sa catégorie, précédés de leur longueur (uint32), son poids (float32), le type de normale (uint32, 0 sans, 1 sur 4 octets, 2 exacte), le nombre de lignes (uint64) et les lignes. L’empreinte est la somme modulo 2^64 de `(indice + 1) × ((rang + 1) × 0x9E3779B97F4A7C15 | 1)` sur tous les coins de triangle. MSF1 version 5 ajoute aux positions et aux triangles des blocs `UV0 `, `NORM`, `ZONE`, `MORF` et `SKIN`, chacun précédé de sa taille (uint64). Un lecteur peut sauter les blocs qu’il ne connaît pas.

### Caler le modèle sur des photos

La caméra d’une photo se retrouve à partir de 20 à 40 repères visibles : coins des yeux, bout du nez, coins de la bouche, menton, oreille. Chaque repère relie un pixel de la photo à un point du modèle. Les coordonnées de pixels partent du coin haut gauche.

```python
app.photo_load(tete, "face.png", "face", pose="front")
app.photo_load(tete, "profil.png", "profil", pose="profile")
app.photo_mark(tete, "face", [dict(name="nez", px=[593, 760], vertex=1204)])
r = app.photo_solve(tete)                        # ou identity=["forme_01", "forme_02"]
for vue in r["views"]:
    print(vue["name"], vue["rms_mm"], [e for e in vue["errors"] if e.get("misplaced")])
app.photo_contour(tete, "face", "machoire", ligne, outside="right", thickness_mm=1)
print(app.photo_measure(tete, path="ecarts.png")["views"])
app.photo_show(tete, "face", mode="outline")
```

`pose` fixe le lacet attendu : `front`, `three_quarter` ou `profile`. `yaw`, `yaw_tolerance` et `distance` le règlent à la main. Un modèle tourné vers -Y, comme ceux que MeshShade importe, garde `front="-y"`. Des points Unreal bruts regardent vers +Y : passer `front="+y"`.

Si le visage est loin de la photo, caler la caméra seule donne un résultat faux. `identity` cherche alors la caméra et les poids d’une liste de cibles `FaceIdentity`, rappelés vers zéro par `pull`.

Un repère à plus de 6 mm porte `misplaced` et s’affiche en rouge. Il est presque toujours mal posé.

Dans la fenêtre, la bande en bas de la vue montre les photos de l’objet sélectionné. Un clic regarde par la caméra de la photo, un second revient à la vue libre. **Overlay** superpose la photo avec l’opacité choisie, **Half** la montre sur la moitié gauche, **Blink** alterne et **Outline** ne garde que le contour du modèle. La molette et le bouton du milieu se déplacent sur la photo. Le bouton droit reprend la vue libre depuis la même place.

`mesh.photo.measure` compare une ligne tracée sur la photo au bord visible le plus proche du modèle, le long de la normale de la ligne et jusqu’à 16 mm. Un écart positif signifie que le modèle est trop large. `outside` indique le côté extérieur de la ligne : `left`, `right`, `up`, `down`, un vecteur ou `inside_px`, un pixel à l’intérieur du visage. Tracer la peau, pas les cheveux. `thickness_mm` retire l’épaisseur d’une barbe rase. Un bord a le fond de la photo ou une surface nettement plus lointaine derrière lui : la mâchoire devant le cou en est un. `zone` limite la mesure à une partie du modèle quand une autre touche la ligne.

`mesh.photo.fit_shape` termine le calage. Il cherche la déformation la plus lisse qui rapproche la zone des repères et des contours, sans copier la photo point par point.

```python
essai = app.photo_fit(tete, "visage", lock=["paupieres", "oreilles"])
for vue in essai["views"]:
    print(vue["name"], vue["landmarks_mm"], vue["contours"])
if essai["max_move_mm"] < 12 and essai["flipped_faces"] == 0:
    app.photo_fit(tete, "visage", lock=["paupieres", "oreilles"], apply=True,
                  expected_document_stamp=essai["document_stamp"])
```

Le premier appel ne modifie rien. Il donne pour chaque photo l’écart quadratique moyen des repères et de chaque contour, avant et après. Lire les deux : un contour bien suivi peut éloigner les repères. `apply=true` écrit la cible `photo_fit`, réglable ensuite comme toute cible, ou change la forme neutre avec `output="mesh"`. Relancer l’opération repart de la forme sans cette cible.

Les points hors de la zone, ou dans une zone de `lock`, gardent leur position exacte. Un poids de zone entre 0 et 1 freine le déplacement. Les yeux, les dents et les autres pièces fermées suivent la peau voisine sans se déformer. `stiffness` règle la douceur : 0,02 suit les traits, 0,1 ne change que les grandes formes. `keep_asymmetry` garde 45 % de la différence entre les deux côtés, car une photo de trois quarts ou de profil ne montre qu’un côté.

Un déplacement de plus de 15 mm arrête le calcul et nomme le contour ou le repère le plus proche : il est presque toujours accroché au mauvais endroit. `max_move_mm` change cette limite.

| Opération | Paramètres principaux |
|---|---|
| `view.photo.load` | `path`, `name`, `pose`, `yaw`, `yaw_tolerance`, `distance`, `origin`, `pivot`, `front` |
| `view.photo.mark` | `view`, `marks` : `name`, `px`, et `vertex`, `position` ou `vertices` avec `weights` |
| `view.photo.contour` | `view`, `name`, `px`, `outside` ou `inside_px`, `thickness_mm`, `zone` |
| `view.photo.solve` | `views`, `identity`, `pull` |
| `view.photo.show` | `view`, `mode`, `opacity`, `zoom`, `centre` |
| `view.photo.list`, `view.photo.remove` | `view` pour supprimer |
| `view.photo.save`, `view.photo.open` | `path` |
| `mesh.photo.measure` | `views`, `contours`, `path`, `size` |
| `mesh.photo.fit_shape` | `zone`, `lock`, `views`, `contours`, `landmarks`, `stiffness`, `keep_asymmetry`, `max_move_mm`, `passes`, `mirror_axis`, `plane`, `output`, `name`, `apply` |
| `mesh.preview_image` | `views`, `size`, `side_by_side`, `frame`, `poses`, `path` |

Ces opérations s’appliquent tout de suite et s’annulent, sauf `mesh.photo.fit_shape` qui demande `apply=true`. `mesh.photo.measure` et `mesh.preview_image` ne modifient rien.

`mesh.preview_image` fonctionne sans carte graphique. `views` accepte `front`, `right`, `back`, `left`, `top`, `bottom`, `three_quarter` et le nom d’une photo calée. `side_by_side` ajoute la photo à côté, `frame` cadre sur une zone et `poses` donne une ligne par expression.

Le fichier `meshshade.photo_views.v1` est en centimètres et en radians. Pour un point X, en lignes, avec `R = Rz(yaw)ᵀ · Rx(pitch)ᵀ · Ry(roll)ᵀ` :

```text
q = (X − origin − pivot) · R
k = px_per_cm / (1 − q.y / distance_cm)
u = centre_px[0] + k · q.x
v = centre_px[1] − k · q.z
```

X pointe vers la gauche du sujet, Y vers l’avant et Z vers le haut. Les chemins des images sont relatifs au fichier.

### Contrôler un visage et reposer les paupières

Un visage composé ou recalé peut avoir une paupière dans le globe, un œil qui ne se ferme plus ou des lèvres qui se croisent. `mesh.face.check` mesure ces défauts sans rien modifier. Les zones `paupieres` et `bouche` indiquent où chercher. La zone des paupières entoure les deux yeux, ouverts au repos. La zone de la bouche suit les lèvres de près.

```python
r = app.face_check(tete, depart)                 # depart : la tête d’origine, mêmes sommets
print(r["verdict"])
for ligne in r["checks"] + r["expressions"]:
    if ligne["verdict"] != "bon":
        print(ligne)

essai = app.face_seat_lids(tete)                 # ne modifie rien
print(essai["rest"]["max_move_mm"], essai["rest"]["eyes"])
app.face_seat_lids(tete, apply=True, expected_document_stamp=essai["document_stamp"])
```

| Contrôle | Limite par défaut |
|---|---|
| `lid_gap` | écart entre −0,2 et 1,5 mm. `lowest_mm` est le point le plus enfoncé, `edge_mm` l’écart médian le long du bord |
| `closed_eye` dans une expression `eyeBlink` | ouverture restante de 0,15 mm au plus |
| `lips_closed` | 0,3 mm d’ouverture au repos |
| `lips_crossing` | 2,5 mm, car les lèvres d’une tête saine se recouvrent déjà de 1 à 2 mm |
| `folded_faces` | 10 % de plus que la référence, au repos et dans la même expression |
| `move` d’une expression | 8 cm |
| `base_distance` | 12 cm |

Le globe est reconnu comme la pièce ronde derrière les paupières. `eyes` donne son emplacement de matériau si elle n’est pas séparée. `skipped` nomme les contrôles non faits, par exemple sans référence.

`mesh.face.seat_lids` ne déplace que la zone des paupières. Il écrit une cible `lid_seat` et corrige les expressions sur place. Le relancer repart de la forme sans cette cible. Il ne connaît pas la forme voulue de la paupière : il la ramène au plus près devant le globe, sans rétablir un volume perdu. `lining=false` laisse la doublure en place.

| Opération | Paramètres principaux |
|---|---|
| `mesh.face.check` | `reference`, `expressions`, `lids`, `lips`, `eyes`, `lid_gap_mm`, `lip_crossing_mm`, `max_expression_cm`, `max_base_cm`, `fold_margin` |
| `mesh.face.seat_lids` | `gap_mm`, `expressions`, `lids`, `eyes`, `lining`, `lining_depth_mm`, `output`, `name`, `apply` |

### Fixer un visage composé avec ses expressions

Les expressions d’un visage sont des déplacements calculés pour sa forme. Pendant le réglage, celles de la base suffisent. Au moment de fixer le visage, `mesh.face.bake` les recalcule zone par zone :

```text
expression = (1 − a·w) · expression_base + a·w · s · R · expression_donneur
```

`a` est le poids de la cible, `w` la zone, `s` et `R` la taille et la rotation du donneur dans `mesh.morph.extract_zone`. Les cibles de taille et de position suivent la même loi.

```python
essai = app.face_bake(base)                      # ne modifie rien
print(essai["check"]["verdict"], essai["check"]["review"])
app.face_bake(base, apply=True, name="Nouvelle tête",
              expected_document_stamp=essai["document_stamp"])
app.preview_image(base, path="planche.png", frame="visage", poses=[
    dict(name="repos", weights={}),
    dict(name="clin", weights=dict(eyeBlinkLeft=1, eyeBlinkRight=1)),
    dict(name="bouche", weights=dict(jawOpen=1))])
```

Les donneurs doivent être dans la scène, avec leurs propres expressions de mêmes noms. Sans `parts`, l’outil relie chaque cible nommée `zone_donneur`, comme celles du panneau **Face**, à la zone et à l’objet de ces noms. Sinon, `parts` donne une liste de `zone`, `donor` et `name`. Répéter `ring`, `head` et `rigid_parts` s’ils ont été changés à l’extraction. Pour une zone extraite avec `mirror`, chaque côté prend les expressions de ce côté du donneur.

Toutes les cibles `FaceIdentity` entrent dans le nouveau repos. `without_donor` nomme celles qui ne viennent pas d’un donneur : leur forme est gardée avec les expressions de la base. Une expression absente chez un donneur reste aussi celle de la base et compte dans `missing_expressions`.

`seat` repose ensuite les paupières et ramène les lèvres qui se croisent plus que chez la base et les donneurs, si une zone les touche. `check` lance `mesh.face.check` avec la base et les donneurs comme références. Avec `name`, le résultat est un nouvel objet et l’original reste réglable.

| Opération | Paramètres principaux |
|---|---|
| `mesh.face.bake` | `parts`, `seat`, `check`, `lids`, `lips`, `eyes`, `lip_crossing_mm`, `name`, `apply` |

### Envoyer le visage dans Unreal

`mesh.export_unreal_update` met à jour un `SkeletalMesh` déjà présent dans Unreal, sans le réimporter. Les points gardent leur numéro. Les os, les poids de peau, les matériaux et les cheveux restent ceux d’Unreal.

Un GLB complet ne remplace pas cette mise à jour. Essai fait avec Unreal 5.5 sur une tête de 1 936 599 points : Blender dédouble des points à l’export et le personnage importé en a 1 986 501, avec quatre influences par point au lieu de huit et un seul matériau.

Le plugin `MeshShadeUpdate` est livré dans le dossier `Unreal`, à côté de `MeshShadeLive`. Il contient du C++ et doit être compilé pour chaque version d’Unreal. Avec Unreal fermé, copier `MeshShadeUpdate` dans le dossier `Plugins` du projet. Un projet C++ le compile à l’ouverture. Pour un projet Blueprint, le compiler une fois avec :

```text
Engine\Build\BatchFiles\RunUAT.bat BuildPlugin -Plugin=CHEMIN\MeshShadeUpdate.uplugin -Package=SORTIE -TargetPlatforms=Win64
```

1. Dans Unreal, lire le personnage. Cette étape ne le modifie pas.

   ```python
   import meshshade_update
   meshshade_update.read("/Game/Personnages/SK_Tete", "C:/Travail/Tete")
   ```

   Le dossier reçoit `surface.msf` avec le squelette et les poids, une cible `.morph` par expression dans `Morphs`, et les tableaux bruts.

2. Dans MeshShade, charger, composer, fixer, puis écrire la mise à jour :

   ```python
   tete = app.invoke("mesh.surface.load", path="C:/Travail/Tete/surface.msf")["id"]
   app.morph_load(tete, "C:/Travail/Tete/Morphs", format="ue27", category="FacsExpression", weight=0)
   # … zones, donneurs, app.face_bake(tete, apply=True)
   app.export_unreal_update(tete, "C:/Travail/Tete_maj", source="C:/Travail/Tete")
   ```

3. Dans Unreal, contrôler puis écrire :

   ```python
   meshshade_update.update("/Game/Personnages/SK_Tete", "C:/Travail/Tete_maj")              # contrôle seul
   meshshade_update.update("/Game/Personnages/SK_Tete", "C:/Travail/Tete_maj", apply=True)  # écrit et enregistre
   ```

Les deux appels Unreal fonctionnent aussi sans fenêtre ni carte graphique :

```text
UnrealEditor-Cmd.exe Projet.uproject -run=pythonscript -nullrhi -unattended -script="meshshade_update.py update /Game/Personnages/SK_Tete C:/Travail/Tete_maj"
```

Le plugin lit et contrôle tous les fichiers avant d’écrire. Il refuse un autre nombre de points, un point qui n’est plus à sa position de départ, une expression absente du personnage, un déplacement de plus de 12 cm ou une expression de plus de 8 cm. Après l’écriture, il relit le personnage et donne l’écart en millimètres. Faire une copie du personnage ou utiliser un gestionnaire de versions : l’enregistrement remplace le fichier.

| Fichier | Contenu, en centimètres |
|---|---|
| `head.f32` | par point : position avant, position après, normale, 1 si la normale change |
| `zone.u8` | 1 si une expression, ancienne ou nouvelle, déplace le point |
| `<nom>.morph` | numéro du point sur 32 bits, puis déplacement |
| `bones.f32` | seulement si des os ont bougé : numéro, rotation, position dans le repère du parent |
| `update.json` | format et mesures. Sans lui, le plugin refuse le dossier |

Dans la zone, chaque expression envoyée remplace l’ancienne. Hors de la zone, Unreal garde ses déplacements. Un os déplacé garde sa rotation, et `missing_bones` compte ceux que l’armature n’a plus : ils restent à leur place dans Unreal. Seul le LOD 0 est mis à jour : Unreal recalcule les LOD qu’il a générés, mais pas ceux qui ont été importés. À la place de `source`, `reference` accepte une copie de la tête telle qu’elle a été lue, si aucun os n’a bougé.

| Opération | Paramètres principaux |
|---|---|
| `mesh.export_unreal_update` | `path`, `source` ou `reference`, `names`, `max_move_cm`, `max_morph_cm`, `replace` |

## Vérification

Les tests CTest s’exécutent hors ligne. Le test `meshshade_character` passe par le SDK, le CLI et MCP. Le test `meshshade_face_composer` couvre les zones, le mélange par zone, la tolérance de contact et les fichiers binaires. Le test `meshshade_photo` couvre le calage, la mesure des contours, le recalage de la forme et les images grises. Le test `meshshade_face_check` couvre le contrôle du visage, les paupières et les expressions d’un visage composé. Le test `meshshade_unreal_update` relit les fichiers écrits pour Unreal, sans lancer Unreal. Pour tester les échanges glTF, définir `MESHSHADE_BLENDER` avant la configuration CMake. Pour comparer le pack avec le codec et l’évaluateur CPU de CyDNA, renseigner `MESHSHADE_CYDNA_SOURCE_DIR` et ajouter les installations CySkalyr et CySokl à `CMAKE_PREFIX_PATH`.

Pour exercer le pilote AL03, la transmission entre processus, le lot FA16 et la reprojection sur les données locales, exécuter `python -B tests/reconstruction_integration.py CHEMIN_CLI DOSSIER_ALIEN_TRELLIS DOSSIER_TRAVAIL --bake`. Ajouter `--generate` uniquement sur un hôte équipé de TRELLIS et du détourage. Le test ne lance pas Shaderixel et n’installe aucun modèle.

Avec `--bake --generate --passage`, le test de l’arche FA13 mesure un passage centré de 3,80 m sur 2,25 m dans le repère du décodeur. Si des triangles le traversent, le scénario protège la crête et décale chaque appui de 0,63 m vers l’extérieur. Il vérifie le passage avant la cuisson et après réouverture de la version à 8 000 triangles. Cette modification augmente la largeur totale. Les dimensions et les déplacements appartiennent au scénario de test et ne s’appliquent pas aux autres pièces.

Le dépliage contrôle la somme des angles autour de chaque sommet UV. Si elle dépasse un tour complet ou si un triangle est aplati, MeshShade réessaie avec des îlots plus petits. Le nombre d’essais figure dans `unwrap_attempts`. La cuisson conserve son propre contrôle des recouvrements.
