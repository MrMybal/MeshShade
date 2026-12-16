# MeshShade 0.15.0

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.15.0)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Installer séparément les outils de géométrie, de segmentation, Qwen3-VL 8B et LocalMesh avec TRELLIS.2. Les téléchargements se font à la demande dans **File → AI Reconstruction**. MeshStudio n’est pas requis.
- Protéger les ouvertures, mesurer l’épaisseur, sculpter une copie et produire des variantes. Comparer les silhouettes sur sept vues avant de reprojeter les textures et d’examiner les texels à reprendre.
- Construire un graphe de production, reprendre les calculs vérifiés et planifier les étapes compatibles sur une machine locale ou un hôte SSH configuré.
- Préparer les LOD, les UV d’éclairage et les volumes de collision à vérifier dans Unreal. Transmettre le GLB et son masque à Shaderixel séparément.

L’ajustement guidé par une image est expérimental et conserve la connectivité du maillage. Qwen fournit un avis visuel. Les modèles et leurs environnements IA ne sont pas inclus dans les installateurs.

[Reconstruction](Documentation/Reconstruction.fr.md) · [Contrôle qualité](Documentation/Qualite.fr.md) · [Production](Documentation/Production.fr.md)

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.15.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
