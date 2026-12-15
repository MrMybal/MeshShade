# MeshShade 0.14.0

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.14.0)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Les instances liées partagent la géométrie et les prises de leur source. Chaque placement conserve ses transformations et ses matériaux. Le SDK permet de vérifier les connexions et de prévisualiser une mise à jour de la source.
- MeshShade génère des LOD en protégeant les bords ouverts, les coutures UV et les limites de matériaux. Le viewport Vulkan en mode raster sélectionne le niveau par distance et regroupe les instances compatibles. Le lancer de rayons conserve le détail maximal.
- La reconstruction volumétrique crée un nouveau maillage à partir de voxels. La précision des unions, différences et intersections dépend de la résolution choisie.
- Les outils de topologie repèrent les défauts de géométrie et les chevauchements UV. La correction de l’orientation et le transfert des attributs proposent un aperçu avant application. Le bake high poly vers low poly peut aussi transférer les matériaux et signaler les zones manquées.
- Les échanges glTF et GLB préservent les textures PBR, les UV secondaires et les couleurs de sommets. L’export Unreal regroupe les instances dans un Blueprint ISM ou HISM avec LOD, matériaux et collisions UCX. Le SDK synchronise la couleur, la rugosité et le métal avec un calque de remplissage Shaderixel Paint 3D.

Conserver une copie du projet avant de l’enregistrer avec des instances liées au format 9. Pour Unreal, exécuter le script fourni dans l’éditeur avec Python et Editor Scripting Utilities activés. Les couches de peinture, les revêtements et le POM demandent une préparation séparée.

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.14.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
