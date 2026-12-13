# MeshShade 0.12.1

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.12.1)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Le rendu par lancer de rayons accepte des scènes de plusieurs millions de triangles, jusqu’à un million par objet, selon la mémoire et les limites Vulkan.
- Les objets peuvent recevoir plusieurs matériaux par sélection de faces. Les textures importées conservent leur résolution dans un atlas dynamique.
- Le rendu PBR utilise une réflexion GGX. MeshShade calcule les masques de courbure et suit les modifications des fichiers Patina de Shaderixel. Le plugin MeshShade Live synchronise les instances de matériaux dans Unreal.
- L’extrusion de profils, le balayage, les tubes, le loft et la sélection de faces par critères sont disponibles dans le SDK Python.
- Les décalques projetés et les mesh decals s’exportent vers GLB et Unreal. Dans Unreal, exécuter le script fourni pour les importer.
- CyUI 1.3.0 et catalogue local CyModelHub dans l’assistant de conception. llama.cpp utilise les modèles GGUF compatibles depuis leur chemin partagé.
- Setup CyInstaller 0.1.0 hors ligne (.exe), paquets Linux (.run et .deb) et archives portables complètes gérées par CyInstaller.
- Les réglages et les projets portables restent propres à chaque copie. CyInstaller relance MeshShade et l’éditeur rouvre le projet enregistré.

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.12.1. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
