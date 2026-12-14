# MeshShade 0.13.0

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.13.0)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Cyveyl 2.4 rejoint le viewport avec un aperçu ReSTIR progressif, les décalques projetés, les mesh decals et les matériaux Shaderixel. Le rendu hors ligne est aussi disponible. Cyveyl requiert un GPU compatible avec les requêtes de rayons Vulkan.
- La limite d’un million de triangles par objet est levée. La capacité dépend de la mémoire, des tampons Vulkan et des indices sur 32 bits.
- Le transfert high poly vers low poly produit six cartes, dont la normale tangente, la courbure, l’occlusion ambiante et la hauteur. Le relief POM se règle par emplacement de matériau.
- Le bevel natif arrondit les arêtes convexes d’un volume fermé par sélection ou seuil d’angle. Il prend en charge les raccords sphériques et les cadres creux. Les profils et les maillages importés peuvent conserver leurs normales personnalisées.
- Les prises modulaires typées alignent les pièces selon leur polarité, leur orientation et le jeu demandé. Les commandes de modélisation, de transfert et d’assemblage sont accessibles dans le SDK Python et par MCP.
- CyUI 1.3.0 et catalogue local CyModelHub dans l’assistant de conception. llama.cpp utilise les modèles GGUF compatibles depuis leur chemin partagé.
- Setup CyInstaller 0.1.0 hors ligne (.exe), paquets Linux (.run et .deb) et archives portables complètes gérées par CyInstaller.
- Les réglages et les projets portables restent propres à chaque copie. CyInstaller relance MeshShade et l’éditeur rouvre le projet enregistré.

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.13.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
