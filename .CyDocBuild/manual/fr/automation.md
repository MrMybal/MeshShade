---
id: automation
title: CLI, SDK et MCP
description: Automatiser la création de maillages et connecter des outils au document.
section: Manuel MeshShade
parent: overview
order: 6
sourceRevision: 6
---

# CLI, SDK et MCP

## CLI et SDK {#cli}

```text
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

`mesh.bevel` accepte aussi des paires d’indices de sommets du maillage de base, par exemple `c.bevel(obj, .005, edges=[(0, 1)], slot=1)` si le deuxième matériau existe. Ne pas combiner `edges` et `angle`. Le congé natif vise les arêtes convexes des volumes fermés. Il raccorde les coins à trois arêtes et les bords réguliers d’une ouverture. Si la coupe risque de traverser une autre surface, réduire le rayon ou modifier la sélection. Pour un angle rentrant complexe, utiliser `mesh.blender_edit` avec `method="bevel"`.

Dans **Object → Module sockets**, saisir un nom unique par objet, le type, la position locale en mètres, la normale sortante et un axe haut non parallèle. Enregistrer avec **Add socket**. Pour aligner le module actif, choisir une prise enregistrée puis une cible compatible et cliquer sur **Snap module**. Le type doit être identique. Un `plug` et une `socket` se complètent. Une prise `neutral` accepte les deux. Les normales se font face. `turn` tourne le haut autour de la normale cible en degrés et `gap` règle l’écart en mètres.

Les commandes `socket.set`, `socket.list`, `socket.remove` et `socket.snap` utilisent le même repère. Le projet enregistre les prises. L’alignement déplace une seule fois l’objet de base, sans contrainte permanente ni détection de collision.

## MCP local {#mcp}

`meshshade-cli mcp` ouvre un document autonome en stdio. Pour automatiser l’éditeur ouvert, démarrer `meshshade --mcp-port 8765` puis connecter le client à `http://127.0.0.1:8765/mcp`. `/.well-known/cymcp` annonce le serveur et l’éventuelle obligation d’un jeton.

| Profil | Jeton sur `/mcp` | Outils autorisés |
| --- | --- | --- |
| `free` (défaut) | Non | Tous les outils exposés |
| `local_controlled` | Non | Outils en lecture seule |
| `token_only` | Oui | Tous les outils exposés |
| `protected` | Oui | Outils en lecture seule |

Pour le lancement courant, choisir `--mcp-profile PROFILE` ou `MESHSHADE_MCP_PROFILE`. L’éditeur lit aussi le choix `access_profile` dans `MeshShade/editor.json`. En Free, un client MCP local peut créer et modifier la géométrie avec les outils exposés par l’éditeur.

## Extensions et Ollama {#plugins}

Les extensions Python se trouvent dans `resources/plugins` ou le dossier choisi par `MESHSHADE_PLUGINS`. Elles déclarent leurs commandes dans `plugin.json` et tournent chacune dans un processus séparé. **Edit → Run Python extension** lance une extension. L’extension de tournage livrée génère un vase.

**Design assistant** peut demander à un modèle Ollama local une proposition d’assemblage de primitives et la valider avant de l’appliquer. Utiliser `MESHSHADE_OLLAMA_URL` et `MESHSHADE_OLLAMA_MODEL` pour choisir l’instance et le modèle.

## Modèles partagés CyModelHub {#modelhub}

Dans **Design assistant**, choisir **CyModelHub** comme **Model source**, rechercher dans le catalogue puis sélectionner un modèle texte GGUF. Installer [CyModelHub](https://github.com/MrMybal/CyModelHub/releases/latest) et placer l’exécutable llama.cpp `llama-completion` dans le PATH ou indiquer son chemin dans `MESHSHADE_LLAMA_COMPLETION`. Renseigner `CYMODELHUB_SERVICE` si le client a besoin du chemin du service installé.

L’assistant contrôle l’identifiant exact et la compatibilité du modèle avant de le charger. Si CyModelHub signale un modèle absent ou non vérifié, passer par CyModelHub pour l’installer ou le vérifier. Pour un modèle prêt, MeshShade transmet directement le chemin du fichier partagé à llama.cpp, qui le lit.

Depuis la CLI, le SDK ou MCP, utiliser `ai.modelhub.list` avec un champ `query` facultatif, puis `ai.modelhub.resolve` avec l’`id` sélectionné. Passer cet identifiant dans `modelhub_id` et le texte de départ dans `prompt` lors de l’appel à `ai.suggest_design`.
