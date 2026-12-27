---
id: automation
title: CLI, SDK et MCP
description: Automatiser la création de maillages et connecter des outils au document.
section: Manuel MeshShade
parent: overview
order: 6
sourceRevision: 16
---

# CLI, SDK et MCP

## CLI et SDK {#cli}

```text
meshshade-cli --version
meshshade-cli describe
meshshade-cli invoke scene.inspect
meshshade-cli mcp
```

`describe` retourne les schémas des opérations. `invoke` exécute une opération. `jsonl` garde le document en mémoire entre les appels. En C++, lier `MeshShade::SDK` et utiliser `meshshade::Session::tools()`. Pour ajouter une opération native, appeler `Session::register_extension(...)`.

Le client Python est livré dans `bin/resources/meshshade_sdk.py`.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as app:
    mesh = app.invoke("mesh.add", type="box", name="Exemple")
    print(mesh["id"])
```

Pour le SDK Python connecté à l’éditeur, utiliser `Client(port=8765, token=...)`. Le point d’entrée `/v1` exige `MESHSHADE_TOKEN`, un jeton Bearer d’au moins 32 caractères.

Pour `mesh.create` et `mesh.create_file`, utiliser soit `normals` par sommet, soit `corner_normals` par coin dans l’ordre des polygones (3 vecteurs par triangle, 4 par quad). Les vecteurs doivent être non nuls. Les coins aux normales différentes séparent les sommets sans déplacer la surface. `mesh.read` renvoie les normales par sommet, après modificateurs avec `evaluated=True`. Sur les profils, `smooth_angle` fixe en degrés la rupture entre les flancs. Les bouchons restent plats.

`material.bake_high_to_low` est aussi accessible via le client Python. Fournir deux identifiants, une destination vide et des distances en mètres. L’affectation des cartes est facultative et désactivée par défaut dans le SDK.

```python
result = c.bake_high_to_low(high, low, "bakes/door", slot=0, resolution=2048,
                            front=0.03, back=0.02, rays=24, padding=16,
                            directx_normal=True, attach=True)
print(result["misses"], result["texels"], result["maps"])
```

Passer `materials` et `face_materials` à `mesh.create` pour associer un emplacement numéroté à partir de zéro à chaque polygone. Le SDK transmet les gros maillages dans un fichier local temporaire avec `mesh.create_file`. Le client et MeshShade doivent pouvoir lire le même chemin. Les scripts existants utilisent l’emplacement 0. Cet exemple affecte un second matériau aux huit premiers polygones d’un cadre.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as app:
    frame = app.invoke("mesh.frame", dimensions=[2, .2, 1], thickness=.1, chamfer=.1)
    obj = frame["id"]
    trim = app.invoke("material.add", id=obj, name="Copper", color=[.72, .24, .08], metallic=.9)
    app.invoke("material.assign", id=obj, slot=trim["slot"], faces=list(range(8)))
    app.invoke("paint.resolution", id=obj, slot=trim["slot"], resolution=2048)
    app.invoke("scene.save", path="Frame.meshshade")
```

## Créer des maillages avec une IA {#ai-clients}

Un client MCP peut demander un catalogue réduit. Chaque profil garde les outils de base et ajoute `tools.find`, qui cherche dans le catalogue complet, et `tools.invoke`, qui appelle n’importe quel outil trouvé.

```text
meshshade-cli mcp --tools modeling
meshshade-cli describe --tools essential
MeshShade.exe --mcp-port 8765 --mcp-tools modeling
```

Les profils sont `full` (défaut), `essential`, `modeling`, `materials`, `sculpt`, `animation`, `production` et `cad`. `MESHSHADE_MCP_TOOLS` fait le même choix pour l’éditeur. Le profil d’accès `--mcp-profile` reste indépendant et continue de s’appliquer.

Les profils `materials` et `production` proposent tous les deux `material.audit`. En Python, lancez `report = app.audit_materials()` sur la scène ouverte. Consultez les totaux dans `report["issue_counts"]` et le détail par matériau dans `report["slots"]`. Vérifiez les corrections proposées dans `fix` avant de les appliquer. Le contrôle laisse la scène intacte.

Pour les visages et les photos de référence, utilisez `--tools sculpt` ou `--tools animation`. Les deux profils proposent `mesh.zone.*`, `view.photo.*`, `mesh.photo.*`, `mesh.face.*` et `mesh.preview_image`. Choisissez `animation` pour `mesh.morph.extract_zone`, `mesh.morph.freeze`, `mesh.morph.save` et `mesh.morph.load`. Le profil `production` inclut `mesh.export_unreal_update` et `mesh.preview_image`.

Dans le SDK Python, `c.zone_remove(obj, name)` conserve le masque courant. `c.photo_remove(obj, view)` retire la vue, les repères et les contours du projet et conserve le fichier image sur le disque.

- **Voir le résultat**. `render.sheet` cadre la scène, un groupe ou une liste d’objets et réunit plusieurs vues dans une image. Sans `path`, `render.sheet` et `render.image` renvoient l’image directement au client MCP. `fit` cadre les objets visibles dans `render.image`.
- **Mesurer**. Les outils de création et d’édition renvoient `measure` avec les dimensions, les limites, l’aire, le volume et les bords ouverts, en mètres dans la scène. Au-delà de 200 000 triangles, l’aire, le volume et les bords ouverts se demandent avec `mesh.measure`, qui donne aussi l’écart entre deux objets.
- **Assembler sans erreur partielle**. `scene.batch` exécute une liste d’outils en une seule étape d’annulation. Si une étape échoue, la scène ne change pas. `"as": "base"` nomme un résultat et `"$base.id"` le réutilise. `dry_run` vérifie la liste sans l’appliquer.
- **Couper et réunir**. `mesh.boolean` calcule une union, une différence ou une intersection exacte de maillages fermés, sans Blender ni grille de voxels. Les faces affleurantes ou presque confondues sont acceptées, et un opérande peut se recouper lui-même. `tolerance` fixe la distance en mètres sous laquelle deux surfaces se touchent. Un refus nomme les deux objets et donne la position des bords ouverts.
- **Comprendre un refus**. `describe` décrit chaque paramètre avec son unité et sa valeur par défaut. Une valeur hors limites renvoie la valeur reçue et l’intervalle accepté. Un paramètre inconnu propose le nom le plus proche.
- **Créer des formes**. `mesh.revolve` tourne un profil `[rayon, hauteur]` autour de Z. `segments` et `rings` règlent la finesse des primitives. `mesh.select_vertices` et le filtre `where` de `mesh.transform_vertices` désignent une zone par boîte, sphère ou direction.
- **Organiser**. `group.set` range les objets dans des groupes comme `Voiture/Roues`. `group.transform`, `group.duplicate`, `group.visibility` et `group.remove` agissent sur tout le groupe.
- **Livrer**. `mesh.unwrap` crée des UV sans recouvrement et réunit les îlots voisins quand leur bord commun a la même forme (`join`). `seam_angle` au-delà de 90 déplie aussi les boîtes par-dessus leurs arêtes vives : beaucoup moins d’îlots, mais une normale cuite marque ces arêtes. `mesh.export` écrit GLB, OBJ, STL ou PLY. Ces deux outils fonctionnent sans Blender. L’export est statique. Pour les armatures, l’animation, FBX et BLEND, utiliser `scene.export_file`.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    result = c.batch([
        ["mesh.add", {"type": "box", "dimensions": [2, 1, .5]}, "base"],
        ["mesh.add", {"type": "cylinder", "dimensions": [.4, .4, 2], "segments": 48}, "hole"],
        ["mesh.boolean", {"id": "$base.id", "operands": ["$hole.id"], "mode": "difference",
                          "operand_action": "remove"}, "part"],
        ["mesh.unwrap", {"id": "$part.id"}],
        ["group.set", {"ids": ["$part.id"], "group": "Support"}],
    ])
    part = c.invoke("scene.inspect")["objects"][0]["id"]
    print(c.measure(part)["volume"])
    c.sheet("Support.png", ["front", "right", "top", "iso"], group="Support")
    c.export("Support.glb", [part])
```

## Contrôler un assemblage {#contacts}

`scene.check_contacts` examine les pièces posées, visibles ou désignées par `ids` ou `group`. Il mesure les surfaces, pas les boîtes englobantes, en mètres dans la scène. Pour un seul objet, il compare ses morceaux séparés. `parts=true` le fait aussi pour plusieurs objets.

| Alerte | Sens | Réglage |
|---|---|---|
| `support`, `attachment` | Une fixation ou une extrémité déclarée ne touche plus sa cible. | `support.set`, `attachments` |
| `floating` | Pièce sans contact avec le reste. La plus proche est indiquée avec sa distance. | `ground` accepte les pièces posées au sol. |
| `gap` | Deux pièces proches ne se touchent pas. `connected` indique qu’elles sont reliées par d’autres pièces. | `search`, 0,01 m par défaut |
| `opening` | Le joint touche d’un côté et s’ouvre de l’autre. | `max_opening` |
| `overlap` | Pénétration plus profonde que prévu. | `max_overlap`, `allow` |
| `doubled_surface` | Deux faces superposées de même orientation, qui scintillent au rendu. | `allow` |

Sans `max_overlap` ni `max_opening`, les pénétrations et les ouvertures sont mesurées dans `contacts` sans devenir des alertes. `allow` déclare les paires dont l’emboîtement est voulu. Les profondeurs et ouvertures sont échantillonnées sur la zone de contact, les écarts sont exacts. L’intérieur d’une pièce ouverte n’est pas défini, `open_pieces` compte ces pièces. `issue_counts` donne les totaux, `limit` borne la liste.

`moving` désigne les pièces qui doivent garder du jeu, comme une roue, une trappe ou une tuyère. Leur jeu n’est plus signalé comme un écart. `clearance` indique un jeu inférieur à `min_clearance`, `blocked` un contact et `floating` une pièce plus loin que `max_clearance`. Déclarer la charnière dans `allow`.

```python
report = c.check_contacts(moving=[dict(id=hatch, min_clearance=.003, max_clearance=.006)], allow=[[hatch, hinge]])
```

`support.set` pose une pièce sur une surface et enregistre le lien dans le projet. `support.preview` annonce les déplacements et `support.follow` les applique après un changement de forme, de position ou d’orientation du support. Une pièce dont le support a disparu reste en place et figure dans `lost`.

```python
with Client("meshshade-cli.exe") as c:
    wing = c.invoke("mesh.add", type="sphere", dimensions=[4, 2, .4], position=[0, 0, 0])["id"]
    screw = c.invoke("mesh.add", type="cylinder", dimensions=[.04, .04, .02])["id"]
    c.attach(screw, wing, position=[.5, 0, .2], seat=[0, 0, -.01], offset=-.002)
    c.invoke("mesh.transform_vertices", id=wing, operation="scale", value=[1, 1, 1.5])
    print(c.preview_follow([screw])["moved"])
    print(c.follow([screw])["moved"])
    report = c.check_contacts(max_overlap=.005, max_opening=.001)
    for i, issue in enumerate(report["issues"][:5]):
        print(issue["kind"], issue["position"])
        c.show(f"Defaut{i}.png", issue["position"], radius=.1)
```

Avec le SDK, `c.clear_support([screw])` supprime le lien sans déplacer la pièce. `c.clean_borders(obj)` examine les frontières de matériaux avant toute correction. Pour les redresser, utilisez `c.clean_borders(obj, apply=True)`.

`focus` dans `render.sheet` et `render.image` cadre un défaut. Donner `position` et `radius`, ou `id` et `faces` pour peindre ces faces en rouge. La géométrie plus éloignée est retirée de l’image, le projet ne change pas.

## Exporter une expression pour CyDNA {#cydna}

Dans une session Python `c`, `neutral` et `target` sont les identifiants du visage au repos et du visage modifié. Ils doivent avoir la même topologie et le même ordre de sommets. Le poids de 0,5 permet de contrôler le mélange à mi-course. Utilisez l’extension `.json` pour examiner les écarts sous forme de texte.

```python
report = c.verify_canonical(neutral, target)
if report["valid"]:
    c.morph_extract_delta(neutral, target, "JawOpen", category="FacsExpression")
    c.morph_apply(neutral, "JawOpen", 0.5)
    c.morph_export_cydna(neutral, "Jaw.cydnapack", name="JawOpen", part="Head")
else:
    print(report)
```

## Mélanger des visages par zone {#face-zones}

`neutral` et `donor` doivent avoir les mêmes sommets et les mêmes polygones. Une zone nommée garde un masque peint avec l’objet. `mesh.morph.extract_zone` prend cette zone sur le donneur et la cale sur la peau voisine. Avec `split`, la forme, la taille et la position ont des poids séparés. Le poids 0 redonne le neutre et rien ne bouge hors de la zone.

```python
c.zone_store(neutral, "nose")  # le masque peint
r = c.morph_extract_zone(neutral, donor, "nose", "nose_A", split=["shape", "size", "position"])
print(r["size"], r["seam_gap_mm"], r["flipped_faces"])
c.morph_apply(neutral, "nose_A", 1)
c.morph_apply(neutral, "nose_A_size", .5)
c.invoke("mesh.region.deform", id=neutral, zone="nose", offset=[0, .001, 0],
         contact_tolerance_mm=.05, apply=True)
c.morph_save(neutral, "Face.msmorph")
c.morph_freeze(neutral)
```

`contact_tolerance_mm` accepte les nouveaux croisements moins profonds que ce seuil et les signale. Sans ce paramètre, tout nouveau croisement refuse l’édition. `mesh.morph.freeze` fixe les cibles `FaceIdentity` dans le neutre et garde les expressions. `mesh.morph.load` relit le fichier sur un maillage aux mêmes triangles, ou des fichiers `.morph` bruts avec `format="ue27"`.

À partir de 16 Mio de données, `scene.save` place les grands tableaux dans un fichier binaire du dossier `.assets`. Gardez ce dossier avec le projet. `binary=False` garde tout dans le fichier JSON.

## Fixer, contrôler et reposer un visage qui parle {#face-bake}

Les expressions d’un visage sont des déplacements calculés pour sa forme. `mesh.face.bake` fixe un visage composé et mélange dans chaque zone les expressions de son donneur, avec le poids, la taille et la position de ses cibles. Les donneurs doivent être encore dans la scène, avec des expressions de mêmes noms. Sans `apply=True`, rien ne change.

```python
trial = c.face_bake(neutral)
print(trial["check"]["verdict"], trial["check"]["review"])
c.face_bake(neutral, apply=True, name="Nouvelle tête",
            expected_document_stamp=trial["document_stamp"])
c.preview_image(neutral, path="Planche.png", frame="visage", poses=[
    {"name": "repos", "weights": {}},
    {"name": "clin", "weights": {"eyeBlinkLeft": 1, "eyeBlinkRight": 1}}])
```

`c.face_check(obj, reference)` mesure l’écart entre les paupières et le globe, l’ouverture laissée par un clignement, les lèvres au repos, les faces repliées et la taille de chaque expression. Chaque ligne répond `bon` ou `à revoir`. `c.face_seat_lids(obj)` ramène les paupières enfoncées devant le globe, au repos et dans chaque expression. Une paupière est signalée si elle se trouve à plus de 0,2 mm derrière le globe : un défaut plus petit sur une tête dont l’écart sain est large peut donc passer. Regardez aussi la planche.

`mesh.preview_image` dessine des images grises sur le processeur, sans carte graphique.

## Caler sur des photos {#photos}

Reliez 20 à 40 pixels d’une photo à des points du modèle, puis calculez sa caméra. L’erreur de chaque repère est en millimètres. Au-delà de 6 mm, il est presque toujours mal posé. Des points Unreal bruts regardent vers +Y : ajoutez `front="+y"` au chargement de la photo.

```python
c.photo_load(head, "Face.png", "face", pose="front")
c.photo_mark(head, "face", [{"name": "nez", "px": [593, 760], "vertex": 1204}])  # et les autres
for view in c.photo_solve(head)["views"]:
    print(view["name"], view["rms_mm"])
c.photo_contour(head, "face", "machoire", line, outside="right")
print(c.photo_measure(head, path="Ecarts.png")["views"])
trial = c.photo_fit(head, "visage", lock=["paupieres"])
c.photo_fit(head, "visage", lock=["paupieres"], apply=True, expected_document_stamp=trial["document_stamp"])
```

`mesh.photo.fit_shape` cherche la déformation la plus lisse qui amène une zone sur les repères et les contours. Il écrit la cible `photo_fit`. Les zones verrouillées et le reste du modèle gardent leur position exacte. Un déplacement de plus de 15 mm arrête le calcul et nomme le contour ou le repère le plus proche.

## Mettre à jour un personnage dans Unreal {#unreal-update}

`mesh.export_unreal_update` change la forme et les expressions d’un `SkeletalMesh` déjà présent dans Unreal, sans nouvel import. Les points gardent leur numéro. Les os, les poids de peau, les matériaux et les cheveux restent ceux d’Unreal.

Le plugin **MeshShade Update** se trouve dans le dossier installé `Unreal/MeshShadeUpdate`. Il contient du C++ et doit être compilé pour chaque version d’Unreal. Avec Unreal fermé, copiez-le dans le dossier `Plugins` du projet. Un projet C++ le compile à l’ouverture. Pour un projet Blueprint, compilez-le une fois et copiez le résultat :

```text
Engine\Build\BatchFiles\RunUAT.bat BuildPlugin -Plugin=CHEMIN\MeshShadeUpdate.uplugin -Package=SORTIE -TargetPlatforms=Win64
```

Lisez le personnage dans la console Python d’Unreal :

```python
import meshshade_update
meshshade_update.read("/Game/People/SK_Head", "C:/Work/Head")
```

Modifiez-le avec le SDK :

```python
head = c.invoke("mesh.surface.load", path="C:/Work/Head/surface.msf")["id"]
c.morph_load(head, "C:/Work/Head/Morphs", format="ue27", category="FacsExpression", weight=0)
c.export_unreal_update(head, "C:/Work/Head_new", source="C:/Work/Head")
```

Contrôlez puis écrivez dans Unreal. Le second appel enregistre par-dessus l’ancien personnage : gardez une copie.

```python
meshshade_update.update("/Game/People/SK_Head", "C:/Work/Head_new")
meshshade_update.update("/Game/People/SK_Head", "C:/Work/Head_new", apply=True)
```

Tous les fichiers sont contrôlés avant toute écriture. La mise à jour est refusée si le personnage dans Unreal a un autre nombre de points ou n’est plus à sa position de départ. Seul le LOD 0 est écrit. Unreal recalcule les LOD qu’il a générés, pas ceux qui ont été importés. Les deux appels fonctionnent aussi sans fenêtre, avec `UnrealEditor-Cmd.exe Projet.uproject -run=pythonscript -nullrhi -script="meshshade_update.py update /Game/People/SK_Head C:/Work/Head_new"`.

## Profils et décalques {#decals}

Les fonctions de création du SDK renvoient un identifiant. Les mesures sont en mètres. Utiliser `extrude` pour extruder un contour XY simple, `sweep` pour suivre une trajectoire 3D et `loft` pour relier des sections de même nombre de coins, dans le même ordre. Ne pas répéter le premier sommet. `tube`, `beam` et `panel` créent respectivement un tube, une poutre et un panneau chanfreiné. La géométrie est native et éditable. Les courbes trop serrées peuvent s’auto-intersecter. `faces` filtre les polygones en coordonnées locales par normale, angle en degrés, surface en m² ou emplacement. `assign_where` réalise la sélection et l’affectation en une opération.

```python
from meshshade_sdk import Client, rectangle

with Client("meshshade-cli.exe") as c:
    panel = c.panel(2, 1, .2, bevel=.025, chamfer=.1)
    slot = c.invoke("material.add", id=panel, name="Face")["slot"]
    c.assign_where(panel, slot, normal=[0, 0, 1], angle=2)
    tube = c.tube([[0, 0, 0], [1, 0, 0], [2, 1, 0]], .05, end_radius=.03)
    beam = c.sweep(rectangle(.1, .2), [[0, 0, 0], [0, 0, 1]])
    mark = c.project_decal(panel, "Badge.png", [0, 0, .2], [.7, .4, .05])
    c.invoke("scene.save", path="Panel.meshshade")
    c.export_decals("Exchange", glb=True, unreal=True)
```

Dans **+ → Decals**, régler les dimensions complètes du volume, choisir **Project onto surface** ou **Place mesh decal**, sélectionner un PNG RGBA ou un préréglage JSON **MeshShade.Decal.1** puis cliquer sur la surface. Échap annule le placement. Pour réutiliser un objet UV, choisir **Material → Use UV mesh as decal**. Le décalque utilise un seul matériau. Régler la pose dans **Object**, l’opacité, l’ordre et la projection dans **Material**. Le projecteur reste fixe dans le monde et découpe uniquement le support choisi. **Freeze to mesh decal** conserve la découpe lors d’un déplacement ou de la suppression du support.

**Export decals for Unreal + GLB** attend un dossier vide et Blender. Le GLB embarque les marquages comme maillages UV transparents. Pour Unreal, ouvrir le niveau avec le support seul puis exécuter le fichier livré `unreal_decals.py` dans Unreal Editor avec Python et Editor Scripting Utilities. L’import crée les deux types de décalques. Vérifier la réception des projections puis enregistrer le niveau. Ce transfert est manuel et indépendant de MeshShade Live.

## Congés et prises modulaires {#modules}

Dans **Model → Tools → Mesh tools → Bevel**, sélectionner des arêtes ou régler l’angle minimal entre les normales des faces. Le rayon se mesure en mètres après mise à l’échelle. Choisir 1 segment pour un chanfrein ou jusqu’à 32 pour un arrondi. **Clamp radius** réduit le rayon en fonction des largeurs disponibles. **Smooth bevel** lisse les raccords du congé. Les grands plats conservent leurs UV.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    a, b = [c.invoke("mesh.frame", dimensions=[1.5, .15, 2],
                     thickness=.13, chamfer=.1)["id"] for _ in range(2)]
    for obj in (a, b):
        result = c.bevel(obj, .018, segments=6, angle=30)
        print(result["beveled_edges"], result["radius"], result["clamped"])
        c.socket(obj, "R", "PERSONNEL", [.75, 0, 0], [1, 0, 0], polarity="plug")
        c.socket(obj, "L", "PERSONNEL", [-.75, 0, 0], [-1, 0, 0], polarity="socket")
    c.snap(b, "L", a, "R", turn=0, gap=0)
    print(c.sockets(b))
    c.invoke("view.set", cyveyl_preview=True)
    c.invoke("scene.save", path="Modules.meshshade")
```

`mesh.bevel` accepte aussi des paires d’indices de sommets du maillage de base, par exemple `c.bevel(obj, .005, edges=[(0, 1)], slot=1)` si le deuxième matériau existe. Ne pas combiner `edges` et `angle`. Là où la forme ne laisse pas la place, le rayon est réduit et `reduced` indique où. `clamp=False` refuse à la place. `protect`, `protect_boxes` et `protect_zone` gardent des arêtes vives. Le congé natif vise les arêtes convexes des volumes fermés. Il raccorde les coins à trois arêtes et les bords réguliers d’une ouverture. Si la coupe risque de traverser une autre surface, réduire le rayon ou modifier la sélection. Pour un angle rentrant complexe, utiliser `mesh.blender_edit` avec `method="bevel"`.

Dans **Object → Module sockets**, saisir un nom unique par objet, le type, la position locale en mètres, la normale sortante et un axe haut non parallèle. Enregistrer avec **Add socket**. Pour aligner le module actif, choisir une prise enregistrée puis une cible compatible et cliquer sur **Snap module**. Le type doit être identique. Un `plug` et une `socket` se complètent. Une prise `neutral` accepte les deux. Les normales se font face. `turn` tourne le haut autour de la normale cible en degrés et `gap` règle l’écart en mètres.

Les commandes `socket.set`, `socket.list`, `socket.remove` et `socket.snap` utilisent le même repère. Le projet enregistre les prises. L’alignement déplace une seule fois l’objet de base, sans contrainte permanente ni détection de collision.

## Instances, LOD et volumes {#production}

Dans **Instances, LODs and volume**, créez une copie liée ou détachez-la pour modifier sa géométrie. La source pilote le maillage évalué et les prises. Chaque placement garde sa transformation et ses matériaux. Détachez les instances avant de supprimer la source. Une scène avec des liens utilise le format 9. Conservez une copie pour les versions antérieures.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    source = c.invoke("mesh.add", type="sphere", dimensions=[2, 2, 2])["id"]
    other = c.instance(source, offset=[3, 0, 0])
    batch = c.generate_lods([source, other], [.80, .55, .30], sharp_angle=55)
    for level in batch["levels"]:
        print(level["source"], level["level"], level["triangles"])
    print(batch["skipped"])
    c.detach(other)
    params = dict(mode="base", resolution=96, strength=.8, smooth=5,
                  protect=[dict(min=[-.2, -1, -1], max=[.2, 1, 0])])
    preview = c.reconstruct_volume(other, **params)
    print(preview["silhouette_change"], preview["topology"])
```

Pour un assemblage, utilisez `c.assemble(plan, {"A": "A.meshshade"})` avec un objet statique par fichier. Le plan en mètres contient une liste `instances` de placements avec `id`, `module`, `origin_m` et éventuellement `yaw_deg`. Chaque entrée de `links` relie deux extrémités, par exemple `[["p1","droite"],["p2","gauche"]]`. Le premier placement de chaque module devient sa source. Utilisez `scene.check_connections` pour contrôler positions, occupations, types et orientations après déplacement. Les raccords ne déplacent pas les pièces. Vérifiez `c.refresh_source(source, chemin)` avant de répéter avec `apply=True`. Gardez les mêmes noms, ordre et nombre de matériaux.

**LOD** — Les ratios décroissants sont relatifs à la source. Le calcul protège bords ouverts, coupures UV, limites de matériaux, plis et sommets masqués à plus de 50 %. Un niveau peut rester au-dessus de la cible (`constrained`). Les doublons sont signalés dans `skipped`. Les niveaux produits sont des objets statiques masqués et indépendants. Régénérez-les après une modification de la source. Exportez chaque niveau par son ID avec `scene.export_file`. Pour Unreal, fournissez les UCX au FBX de base puis importez les fichiers suivants comme LOD. Le suffixe `_LOD1`, `_LOD2`… est retiré du préfixe des prises lors de l’export FBX individuel. Pour peindre dans Shaderixel, exportez un GLB séparé sans collisions.

**Volume** — Sur une surface fermée, `solid` conserve les intervalles intérieurs, `base` étend les colonnes vers le sol local selon `strength`, et `envelope` remplit entre le premier et le dernier impact selon Z. `dimensions` fixe les trois dimensions locales en mètres. `protect` restaure l’occupation originale dans des boîtes locales avant lissage. Les changements de silhouette comparent les voxels avant lissage. Les détails plus fins que la grille peuvent disparaître. Contrôlez `warnings`, `lost_surface`, `odd_columns`, les composantes, les intersections et les ouvertures. Après validation, `c.reconstruct_volume(other, apply=True, **params)` masque la source et crée une copie neutre, annulable. Dépliez cette copie avec `c.unwrap_uv(id, angle=38)` (Blender), vérifiez `c.analyze_topology(id, uv_overlaps=True)`, puis reprojetez textures et masques.

## Transfert et livraison {#delivery}

`mesh.transfer_attributes` mesure les écarts entre deux objets distincts, dans la scène et en mètres. Contrôlez les sommets manquants, les normales opposées et la distribution des faces. Avec `apply=True`, le transfert reprend les couleurs RGBA linéaires, le masque de sculpture et les UV1 disponibles. Les UV0 de la cible restent en place. `materials="copy"` suppose des UV compatibles. Avec `materials="atlas"`, chaque emplacement reçoit son nom d’origine et partage l’atlas de la cible. La face source la plus proche du centre détermine l’emplacement. Une distance maximale dépassée bloque l’application. Activez `fit_bounds=True` pour faire coïncider les boîtes locales après un redimensionnement volontaire.

```python
from meshshade_sdk import Client, ShaderixelLive

with Client("meshshade-cli.exe") as c:
    source = c.invoke("mesh.add", type="box", dimensions=[2, 1, 1])["id"]
    result = c.finish_asset(source, "Delivery", volume=dict(resolution=48, smooth=2),
                            front=.12, back=.12, nearest_distance=.4, resolution=512,
                            view=dict(target=[0, 0, .5], distance=5, pitch=.3, yaw=-1.3))
    print(result["ready"], result["warnings"])
    if result["ready"]:
        mesh = result["target"]
        c.generate_lods([mesh], [.65, .35], distances=[12, 30])
        print(c.invoke("scene.budget"))
        c.export_unreal_assembly("Kit", objects=[mesh], hierarchical=True)
```

`finish_asset` utilise un nouveau dossier. Il crée une copie reconstruite, ou utilise une cible de travail indépendante avec un seul matériau. Fournissez `quad_faces` pour créer une nouvelle topologie avec QuadriFlow. Les étapes sont annulables séparément. Après correction des orientations, il essaie plusieurs projections UV dans Blender. Utilisez `uv_angles=()` pour conserver des UV existants. Les textures doivent utiliser UV0 sans transformation, en répétition. Aplatissez les revêtements complexes avant le bake.

Le fichier `report.json` distingue le masque des rayons manqués, les texels récupérés par proximité et les correspondances dont les normales sont opposées. Par défaut, la récupération par proximité est désactivée. Si des texels restent sans source, les cartes restent sur disque sans être appliquées. Le rapport signale plus de 25 % de récupération par proximité par défaut. Relisez les avertissements avant livraison, même si le GLB a été produit. Le comparatif utilise une caméra commune. Avec Pillow, l’écart moyen par canal inclut les changements de silhouette et d’éclairage.

**Géométrie et affichage** — Pour une coupe exacte, utiliser `c.combine(a, b, "difference")`. `c.boolean(a, b, "difference", resolution=128)` prévisualise une opération volumétrique native. Les autres modes sont `union` et `intersection`. Utilisez des volumes fermés. Les détails plus fins que la grille peuvent disparaître. Avec `apply=True`, le résultat neutre est indépendant et les deux sources sont masquées. `c.bevel(obj, .02, adaptive=True)` réduit le rayon en cas d’intersection, de face dégénérée ou d’arête non-manifold détectée. `c.audit_asset(obj, triangles=500000)` associe la topologie de la pièce et le budget de la scène visible. Les octets indiqués couvrent les charges utiles des maillages et images en mémoire.

Dans le viewport raster Vulkan, les objets compatibles partagent leurs sommets et sont regroupés par matériau. Les distances croissantes des LOD sont mesurées entre la caméra et le pivot. Le viewport utilise un niveau par placement ou par réseau. Une modification géométrique de la source désactive ses anciens niveaux. Les rendus par rayons conservent le maillage complet.

**Unreal** — Fournissez `ucx={source: boites}` pour les collisions locales. Le script `unreal_assembly.py` du dossier exporté crée un Blueprint ISM ou HISM sous un nouveau dossier de contenu. Il requiert Python et Editor Scripting Utilities. Il importe les LOD par ordre et laisse Unreal régler les transitions à l’écran. Les variantes partagent les textures et les parents PBR. Les fichiers portent le nom de l’objet, ou celui donné par `names={source: "SM_MN_004"}`. La carte de hauteur et les réglages POM de chaque emplacement sont transmis. Dans Unreal, la profondeur et le nombre de pas sont des paramètres d’instance, une profondeur nulle désactive le relief. Les revêtements et les calques peints nécessitent une préparation spécifique. Consultez les avertissements de `assembly.json`.

**Vers Shaderixel** — `shaderixel.exchange` contrôle les matériaux, les plages UV et la version installée avant d’écrire une recette. Il choisit l’import direct ou la reprojection sur de nouveaux UV. Si aucun ne convient, il s’arrête, nomme les matériaux et les triangles en cause et indique comment préparer une copie compatible. Le détail figure dans `preflight` de `channels.json`.

**Shaderixel Live** — Dans une session Paint 3D dédiée, créez `bridge = ShaderixelLive(c, mesh, chemin_cli_shaderixel, pid)`. Le pont ajoute un calque de remplissage et synchronise la couleur de base, la rugosité et le métal. Appelez `bridge.tick()` ou `bridge.watch(stop_event)` depuis le script qui possède le client. Le changement d’onglet ou un conflit sur le même canal interrompt les écritures. Enregistrez le document dans Shaderixel. La liaison SXL existante reste le moyen de suivre les revêtements.

## Échange et contrôle des maillages {#exchange}

Dans le dépôt de développement, `scene.exchange_info` vérifie le chemin de Blender. Pour préciser le chemin, définir `MESHSHADE_BLENDER` sur l’exécutable avant de démarrer le client. Les commandes suivantes fonctionnent dans le SDK et utilisent le même catalogue que le CLI et MCP.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    assert c.invoke("scene.exchange_info")["available"]
    obj = c.invoke("scene.import_file", path="part.glb")["selected"]
    report = c.analyze_topology(obj, intersections=True, uv_overlaps=True, resolution=4096)
    print(report["raw"]["boundary_edges"], report["welded"]["samples"])
    print(c.repair_orientation(obj))  # aperçu sans modification
    c.invoke("scene.save", path="part.meshshade")

with Client("meshshade-cli.exe") as c:
    c.invoke("scene.open", path="part.meshshade")
    print(c.invoke("scene.export_file", path="verified.glb")["exchange"])
```

- **Blender**. Une instance reste prête après la première opération et se ferme après 60 secondes d’inactivité. `MESHSHADE_WARM_BLENDER=0` rétablit un processus par opération. L’import lit une seule animation. `clip` la choisit par son nom et `warnings` liste les autres, ainsi que les éléments non pris en charge.
- **GLB et glTF**. Les images PNG et JPEG intégrées, encodées en base64 ou situées sous le dossier source sont mutualisées par empreinte. Déplacer le projet avec son dossier `.assets`. Les documents utilisant les nouveaux canaux ou les métadonnées glTF nécessitent le format de projet 8. L’export GLB recalcule les tangentes avec Blender et convertit les normales DirectX en OpenGL. Les coordonnées UV1 à UV3, les transformations et les échantillonneurs se conservent à l’échange. Le rendu local utilise UV0 et ne reproduit pas toutes les extensions PBR. Consulter `exchange.warnings`.
- **FBX**. Si Blender a écrit les couleurs de sommet en sRGB, passez `vertex_colors="srgb"` à `scene.import_file` pour les convertir en valeurs linéaires. Le FBX ne précise pas cet encodage. Vérifiez le réglage choisi à l’export. Les prises deviennent des nœuds `SOCKET_` accompagnés d’un manifeste `.meshshade.json` lié au fichier par SHA-256. Le rôle symétrique `peer` correspond à la polarité `neutral`. Pour un module, passer à `scene.export_file` une liste `ucx` de boîtes. Chaque boîte contient `centre` et `size` en mètres et éventuellement les trois axes unitaires orthogonaux dans `axes`. Ces données sont exprimées dans le repère du maillage exporté, rotation et échelle appliquées. Les volumes fournis restent dans le manifeste et dans le rapport de réimportation.
- **Topologie**. Dans l’éditeur, ouvrir **Model → Modifiers → Topology and UVs** pour contrôler le maillage de base et prévisualiser les corrections d’orientation. `mesh.analyze_topology` compare les indices bruts et une soudure virtuelle, exacte par défaut. `tolerance` est en mètres locaux. `limit` borne les listes, les totaux restent complets. Les indices commencent à zéro. `checks` range chaque contrôle dans `passed`, `failed`, `not_run` ou `no_data`. Les auto-intersections et les recouvrements UV ne sont calculés que sur demande. Chaque exemple donne sa position dans la scène et son matériau. Les contacts et auto-intersections comparent les triangles sans sommet commun. Les recouvrements UV mesurent les paires d’intérieurs qui se chevauchent sur UV0. La densité suppose une carte carrée. Décider manuellement quels contacts, trous ou superpositions sont voulus.
- **Orientation et congés**. `mesh.repair_orientation` propose le nombre minimal d’inversions locales par composante. `apply=True` les applique avec annulation possible. La commande conserve les normales personnalisées et le sens global. `modifier.add` accepte le type `bevel` avec `radius`, `segments`, `angle`, `smooth` et `clamp` dans le repère local. Les couleurs et les UV1 à UV3 des nouvelles surfaces sont interpolées depuis le triangle le plus proche. Contrôler les coutures après modification.
- **Étirement et frontières**. `uv.stretch` donne par matériau la part de surface dont la texture est étirée au-delà de 4:1, réglable avec `threshold`. L’échelle de l’objet et celle de la texture sont prises en compte. `material.clean_borders` repère les frontières de matériaux en dents de scie le long des diagonales, `apply=true` les redresse.
- **Attributs**. `mesh.create` accepte `uv1`, `uv2` et `uv3` en plus de `uv`, dans cet ordre et sans limite à la tuile 0–1. MeshShade conserve les noms des couches UV et couleur importées à l’enregistrement du projet et à l’export BLEND ou FBX. `mesh.create` accepte aussi `colors` par sommet ou `corner_colors` par coin de polygone. `mesh.read` renvoie les valeurs RGBA linéaires dans [0, 1] sur les sommets dédoublés. `Client.ice_mesh` encode le profil opaque `qanga.ice.v1` depuis la courbure normalisée et l’épaisseur mesurée en centimètres. Les métadonnées des matériaux GLB décrivent les canaux de `COLOR_0`. L’alpha au carré multiplié par `spanCm` redonne l’épaisseur bornée. Un consommateur générique peut multiplier la couleur par le masque. Configurer le matériau cible pour lire des données.
- **Projection**. `material.bake_high_to_low` renvoie `miss_mask`, blanc pour les rayons manqués. Avec `transfer_material=True`, le calcul réutilise les impacts pour la couleur, l’ORM et les éventuels `source_mesh_maps` et `vertex_colors`. La projection utilise UV0 avec répétition, sans transformation. Aplatir au préalable les revêtements complexes. Les masques de la source restent séparés de la nouvelle carte `mesh_maps`.

## MCP local {#mcp}

`meshshade-cli mcp` ouvre un document autonome en stdio. Pour automatiser l’éditeur ouvert, démarrer `meshshade --mcp-port 8765` puis connecter le client à `http://127.0.0.1:8765/mcp`. `/.well-known/cymcp` annonce le serveur et l’éventuelle obligation d’un jeton.

| Profil | Jeton sur `/mcp` | Outils autorisés |
| --- | --- | --- |
| `free` (défaut) | Non | Tous les outils exposés |
| `local_controlled` | Non | Outils en lecture seule |
| `token_only` | Oui | Tous les outils exposés |
| `protected` | Oui | Outils en lecture seule |

Pour le lancement courant, choisir `--mcp-profile PROFILE` ou `MESHSHADE_MCP_PROFILE`. L’éditeur lit aussi le choix `access_profile` dans `MeshShade/editor.json`. En Free, un client MCP local peut créer et modifier la géométrie avec les outils exposés par l’éditeur.

**Travail non enregistré** — Dans l’éditeur, `scene.open` et `scene.new` renvoient l’erreur `UnsavedChanges` si le projet affiché contient des modifications. Appeler `scene.save` d’abord, ou passer `discard_changes=true` pour les abandonner. La CLI n’est pas concernée. L’éditeur conserve aussi des copies de récupération et les propose au démarrage suivant un arrêt imprévu. `MESHSHADE_RECOVERY_DIR` choisit leur dossier et `MESHSHADE_RECOVERY_SECONDS` leur intervalle.

## Extensions et Ollama {#plugins}

Les extensions Python se trouvent dans `resources/plugins` ou le dossier choisi par `MESHSHADE_PLUGINS`. Elles déclarent leurs commandes dans `plugin.json` et tournent chacune dans un processus séparé. **Edit → Run Python extension** lance une extension. L’extension de tournage livrée génère un vase.

**Design assistant** peut demander à un modèle Ollama local une proposition d’assemblage de primitives et la valider avant de l’appliquer. Utiliser `MESHSHADE_OLLAMA_URL` et `MESHSHADE_OLLAMA_MODEL` pour choisir l’instance et le modèle.

## Modèles partagés CyModelHub {#modelhub}

Dans **Design assistant**, choisir **CyModelHub** comme **Model source**, rechercher dans le catalogue puis sélectionner un modèle texte GGUF. Installer [CyModelHub](https://github.com/MrMybal/CyModelHub/releases/latest) et placer l’exécutable llama.cpp `llama-completion` dans le PATH ou indiquer son chemin dans `MESHSHADE_LLAMA_COMPLETION`. Renseigner `CYMODELHUB_SERVICE` si le client a besoin du chemin du service installé.

L’assistant contrôle l’identifiant exact et la compatibilité du modèle avant de le charger. Si CyModelHub signale un modèle absent ou non vérifié, passer par CyModelHub pour l’installer ou le vérifier. Pour un modèle prêt, MeshShade transmet directement le chemin du fichier partagé à llama.cpp, qui le lit.

Depuis la CLI, le SDK ou MCP, utiliser `ai.modelhub.list` avec un champ `query` facultatif, puis `ai.modelhub.resolve` avec l’`id` sélectionné. Passer cet identifiant dans `modelhub_id` et le texte de départ dans `prompt` lors de l’appel à `ai.suggest_design`.
