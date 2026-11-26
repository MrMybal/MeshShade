---
id: automation
title: CLI, SDK et MCP
description: Automatiser la création de maillages et connecter des outils au document.
section: Manuel MeshShade
parent: overview
order: 6
sourceRevision: 1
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
