<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/fr/overview">Manuel</a><br>
      <a href="https://github.com/MrMybal/MeshShade">Dépôt</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <img src=".CyDocBuild/assets/meshshade.png" alt="MeshShade" width="128">
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>Licence de l’application</sub><br><a href="LICENSE"><strong>GPL-3.0-or-later</strong></a></p>
      <p><sub>Version</sub><br><a href="CHANGELOG.md"><strong>0.18.0</strong></a><br><strong>En développement</strong></p>
      <p><a href="https://github.com/MrMybal/MeshShade/releases/tag/v0.18.0"><strong>Fichiers de la version</strong></a><br><sub>Windows x64 · Linux x64</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">MeshShade</h1>

[Reconstruction IA facultative, du détourage au GLB et à Shaderixel](Documentation/Reconstruction.fr.md)

[Contrôle de production, coupes, consolidation, UV et vérification des cartes PBR](Documentation/Qualite.fr.md)

[Sculpture organique, comparaison multivue, graphes de production et préparation Unreal](Documentation/Production.fr.md)

MeshShade est un éditeur 3D natif en C++20 et Vulkan pour les artistes, concepteurs et développeurs qui souhaitent travailler sur le même modèle depuis le viewport, des scripts ou un client MCP.

MeshShade 0.18.0 rouvre les projets bloqués par une couture UV, gère les découpes booléennes en série et conserve le relief Shaderixel dans les GLB. Avant l’export, lancez `material.audit` pour repérer les images manquantes ou les textures sans UV. [Notes de version](VERSION.fr.md)

![Espace de retopologie MeshShade avec la cage projetée et les outils d’édition](.CyDocBuild/assets/workspace.png)

## Espaces de travail

- **Model, Sculpt et Retopo** éditent les composants, empilent des modificateurs, sculptent avec des masques et dessinent des cages de quads projetées.
- **Animation** édite les clés objet et armature, les courbes Bézier, les poids et la cinématique inverse. L’échange BLEND et GLB inclut les armatures prises en charge et les animations échantillonnées.
- **CAD, Architecture et Geometry nodes** proposent esquisses contraintes et solides STEP exacts, modèles IFC4 et plans SVG cotés, ainsi que graphes procéduraux éditables.
- **Paint, Physics et Render** réunissent la peinture PBR par calques, l’importation et la cuisson de cartes Shaderixel, les caches de simulation et le rendu Vulkan progressif.
- **Automatisation** partage les opérations entre SDK C++, Python, CLI et MCP. Les extensions peuvent générer des maillages ou des assemblages. L’assistant de conception utilise Ollama ou les modèles locaux compatibles de CyModelHub. [Manuel d’automatisation](Documentation/Documentation.html#/fr/automation)

---

## Installation

Télécharger le setup Windows x64 hors ligne, le .run ou le .deb Linux x64, ou l’archive complète `*-portable.zip`. Les paquets Linux ciblent les distributions compatibles avec Ubuntu 24.04. Un pilote Vulkan 1.1 est nécessaire sur les deux plateformes. [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.18.0)

Sous Windows, le setup propose `%LOCALAPPDATA%\Programs\MeshShade` pour l’utilisateur courant. On peut choisir un autre dossier vide et accessible en écriture. Pour une copie portable, extraire toute l’archive et lancer **MeshShade.exe** sous Windows ou **MeshShade** sous Linux. Installer Blender séparément pour les outils qui en dépendent.

**Vous utilisez la 0.17.0 ?** Enregistrez votre travail puis choisissez **File → Check for updates… → Open CyInstaller**. Pour une installation Debian, installez le nouveau `.deb` par-dessus le paquet existant.

CyInstaller vérifie l’empreinte SHA-256 de chaque fichier téléchargé en HTTPS. Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.18.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

## Compiler depuis les sources

<details>
<summary>CMake et dépendances</summary>

Utiliser CMake 3.24+, un compilateur C++20, Ninja, un pilote Vulkan et `slangc`. L’automatisation HTTP et Ollama utilisent libcurl. Sous Windows, partir de l’invite x64 de Visual Studio. Sous Linux, installer les dépendances du système de fenêtrage GLFW. Sous macOS, le chemin Vulkan utilise MoltenVK.

```sh
python -m pip install --target build/engineering-packages -r requirements-engineering.txt
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMESHSHADE_PYTHON_PACKAGES=build/engineering-packages
cmake --build build
cmake --install build --prefix build/stage
```

Pour activer Cyveyl dans le viewport et pour le rendu PNG, configurer la version de bureau avec `-DMESHSHADE_CYVEYL_SOURCE_DIR=<sources-Cyveyl-2.4>` et indiquer les préfixes des paquets CMake de Cyprisme, CySkalyr et CySokl dans `CMAKE_PREFIX_PATH`. La compilation prépare les shaders et l’installation inclut l’exécutable séparé `meshshade-cyveyl`. Voir le [guide du rendu et du transfert high poly vers low poly](.CyDocBuild/manual/fr/materials.md) et [l’exemple de grille](examples/build_high_to_low.py).

Indiquer `CURL_ROOT` si CMake ne trouve pas libcurl. `MESHSHADE_PYTHON_RUNTIME` désigne un Python embarquable de la même ABI que les wheels installées. Sinon, utiliser `MESHSHADE_PYTHON` ou le Python du PATH. Renseigner `MESHSHADE_BLENDER` si Blender se trouve hors des emplacements standard. Utiliser `MESHSHADE_APP_LOCAL_CRT=ON` pour livrer le runtime MSVC dans le paquet portable.

CMake utilise des révisions épinglées et accepte les sources locales explicites via `FETCHCONTENT_SOURCE_DIR_*`. CyMCPSDK 0.7.5 utilise le commit `35d2d4fd85982d3d0ba278594e85fa37f325b4f2`.

Utiliser CyInstaller 0.1.1 et vérifier les empreintes des téléchargements avant d’exécuter les outils natifs de paquetage.

```powershell
./scripts/package-cyinstaller.ps1 -AppDir ./build/stage -OutDir ./out/win-x64 -CyInstall ./tools/cyinstall.exe
```

```sh
python3 scripts/package-cyinstaller.py build --app-dir build/stage --out out/linux-x64 --engine ./tools/cyinstall
python3 scripts/package-cyinstaller.py merge out/win-x64 out/linux-x64 --out out/v0.18.0 --engine ./tools/cyinstall
```

</details>

---

## Licence

MeshShade est sous [GPL-3.0-or-later](LICENSE). Le paquet Windows fournit les notices des bibliothèques dans `share/MeshShade/licenses` et les métadonnées d’origine des paquets Python.

| Composant | Licence | Utilisation |
| --- | --- | --- |
| Cyveyl, Cyprisme, CySkalyr, CySokl | MIT | Rendu Vulkan et préparation des maillages |
| [CyUI](https://github.com/MrMybal/CyUI) et [CyMCPSDK](https://github.com/MrMybal/CyMCPSDK) | Voir les licences des dépôts et les notices du paquet | Interface, automatisation locale et Ollama |
| [Shaderixel](third_party/shaderixel/NOTICE.md) | GPL-3.0-or-later | Presets PBR et baker réutilisé |
| Dear ImGui, GLM et nlohmann/json | MIT | Interface, mathématiques et JSON |
| GLFW et Vulkan Volk | zlib et MIT, respectivement | Fenêtrage et chargement Vulkan |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Notices par fichier dans le paquet | Déclarations de l’API Vulkan |
| stb, cpp-httplib, PicoSHA2 et libcurl | Voir les notices du paquet | Images, transport et empreintes |
| [xatlas](https://github.com/jpcy/xatlas) | MIT | Dépliage UV |
| Open CASCADE, IfcOpenShell et dépendances Python | Voir les licences du paquet et métadonnées des wheels | CAO, échange BIM et résolution d’esquisses |
| Blender | GPL, voir la licence de Blender | Processus externe facultatif |
| [CyInstaller](https://github.com/MrMybal/CyInstaller) et [CyDoc](https://github.com/MrMybal/CyDoc) | MIT | Setup Windows et manuel hors ligne |

## Références

- [Manuel utilisateur](Documentation/Documentation.html#/fr/overview)
- [Notes de version](VERSION.fr.md) · [Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
- [Paquetage local d’une release](scripts/package-cyinstaller.ps1)
