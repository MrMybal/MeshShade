# MeshShade 0.17.0

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.17.0)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Dans **Sculpt**, enregistrez un masque comme zone nommée. Réglez séparément la forme, la taille et la position d’un trait emprunté à un autre visage. Adaptez les expressions au résultat avec `mesh.face.bake`.
- Calibrez les photos à partir de repères, mesurez les écarts de contour en millimètres et prévisualisez une retouche locale avec `mesh.photo.fit_shape`. Les zones verrouillées restent en place.
- Contrôlez les clignements, les paupières et les lèvres avec `mesh.face.check`. Générez un aperçu sur le processeur avec `mesh.preview_image`.
- Mettez à jour un maillage squelettique existant dans Unreal avec `mesh.export_unreal_update`. Le plugin **MeshShade Update** est fourni en C++ et doit être compilé pour votre version d’Unreal. Les poids de peau, les matériaux et les cheveux restent dans Unreal.
- Le catalogue MCP complet passe de 245 à 270 outils. Le SDK Python couvre les 25 ajouts.

**Compatibilité des projets** — MeshShade 0.17.0 lit les formats 1 à 12. Les projets qui contiennent des zones nommées, des photos ou des données binaires utilisent le format 12, illisible par la 0.16.0. Gardez une copie avant d’enregistrer. À partir de 16 Mio de géométrie, de cibles et de poids, `scene.save` écrit par défaut un fichier binaire. Déplacez le dossier `Nom.assets` avec `Nom.meshshade`.

[CLI, SDK et MCP](.CyDocBuild/manual/fr/automation.md) · [Personnages](.CyDocBuild/manual/fr/modeling.md)

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.17.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
