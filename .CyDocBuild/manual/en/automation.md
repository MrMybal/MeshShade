---
id: automation
title: CLI, SDK and MCP
description: Automate mesh creation and connect tooling to a document.
section: MeshShade manual
parent: overview
order: 6
revision: 1
---

# CLI, SDK and MCP

## CLI and SDK {#cli}

```text
meshshade-cli describe
meshshade-cli invoke scene.inspect
meshshade-cli mcp
```

`describe` returns operation schemas. `invoke` runs one operation. `jsonl` keeps a document in memory across calls. In C++, link `MeshShade::SDK` and use `meshshade::Session::tools()`. To add a native operation, call `Session::register_extension(...)`.

The Python client ships in `bin/resources/meshshade_sdk.py`.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as app:
    mesh = app.invoke("mesh.add", type="box", name="Example")
    print(mesh["id"])
```

The live Python SDK uses `Client(port=8765, token=...)`. The `/v1` endpoint requires `MESHSHADE_TOKEN`, a bearer credential with at least 32 characters.

## Local MCP {#mcp}

`meshshade-cli mcp` serves an independent document over stdio. To automate the open editor, run `meshshade --mcp-port 8765` and connect to `http://127.0.0.1:8765/mcp`. `/.well-known/cymcp` advertises the server and whether a token is required.

| Profile | Token on `/mcp` | Allowed tools |
| --- | --- | --- |
| `free` (default) | No | All exposed tools |
| `local_controlled` | No | Read-only tools |
| `token_only` | Yes | All exposed tools |
| `protected` | Yes | Read-only tools |

Set `--mcp-profile PROFILE` or `MESHSHADE_MCP_PROFILE` for the current launch. The editor also reads a saved `access_profile` from `MeshShade/editor.json`. In Free, a local MCP client can create and change mesh geometry with the same exposed tools as the editor.

## Extensions and Ollama {#plugins}

Python extensions live in `resources/plugins` or the directory selected by `MESHSHADE_PLUGINS`. Each declares its commands in `plugin.json` and runs in a separate process. Use **Edit → Run Python extension** to invoke a plugin. The bundled lathe plugin generates a vase.

**Design assistant** can ask a local Ollama model to propose a primitive assembly and validate it before applying it to the document. Use `MESHSHADE_OLLAMA_URL` and `MESHSHADE_OLLAMA_MODEL` to select the instance and model.
