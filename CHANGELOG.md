# Changelog

## [0.12.1] - 2026-12-13
<!-- cyinstaller: severity=recommended -->

- Le rendu par lancer de rayons accepte des scènes de plusieurs millions de triangles, jusqu’à un million par objet, selon la mémoire et les limites Vulkan.
- Les objets peuvent recevoir plusieurs matériaux par sélection de faces. Les textures importées conservent leur résolution dans un atlas dynamique.
- Le rendu PBR utilise une réflexion GGX. MeshShade calcule les masques de courbure et suit les modifications des fichiers Patina de Shaderixel. Le plugin MeshShade Live synchronise les instances de matériaux dans Unreal.
- L’extrusion de profils, le balayage, les tubes, le loft et la sélection de faces par critères sont disponibles dans le SDK Python.
- Les décalques projetés et les mesh decals s’exportent vers GLB et Unreal. Dans Unreal, exécuter le script fourni pour les importer.

## [0.11.0] - 2026-11-28
<!-- cyinstaller: severity=recommended -->

- Installateurs Windows x64 et Linux x64 (.run et .deb), plus archives portables autonomes avec leur propre moteur CyInstaller.
- Mise à jour en mode GitHub avec HTTPS et vérification SHA-256. Les installations Windows 0.10.1 signées nécessitent une réinstallation hors ligne en conservant leurs données.
- CyUI 1.3.0 et catalogue CyModelHub dans l’assistant de conception. Les modèles texte GGUF compatibles sont lus depuis leur chemin partagé par llama.cpp.
- Préférences et projets portables préservés par copie. L’éditeur rouvre le projet enregistré après une relance de mise à jour.

## [0.10.1] - 2026-11-26
<!-- cyinstaller: severity=recommended -->

- Premier setup Windows x64 géré par CyInstaller. Le menu **File → Check for updates…** ouvre la recherche de mises à jour.
- Découverte MCP avec CyMCPSDK 0.7.5. Le profil Free permet de piloter l’éditeur localement sans jeton.
- Manuel CyDoc hors ligne en anglais et en français, accessible via **File → Documentation** ou **F1**.

## [0.10.0]

- Paquet portable avec les outils de modélisation, de retopologie, de CAO et de rendu Vulkan.
