# MeshShade 0.18.0

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.18.0)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Rouvrez les projets dont une couture UV coupait un quad. Les sommets sculptés, l’ombrage et les textures intégrées sont conservés quand vous enregistrez dans un autre dossier.
- Enchaînez les découpes avec `mesh.boolean`, même si les faces sont presque confondues. Avec `mesh.bevel`, utilisez `clamp=false` pour refuser un rayon qui devrait être réduit.
- Vérifiez les images, les UV et le relief avec `material.audit` ou `c.audit_materials()`. Le GLB conserve la hauteur et les réglages de parallaxe dans `extras.MeshShade.relief` pour les retrouver au retour dans MeshShade.
- Conservez les noms des couches UV et couleur lors des échanges BLEND et FBX. Si les couleurs de sommet du FBX sont encodées en sRGB, passez `vertex_colors="srgb"` à `scene.import_file`.
- Vérifiez la version installée avec `meshshade-cli --version`. Consultez les unités et les valeurs par défaut des paramètres avec `describe`.

**Compatibilité des projets** — MeshShade 0.18.0 lit les formats 1 à 12. Les projets qui contiennent des zones nommées, des photos ou des données binaires utilisent le format 12, illisible par la 0.16.0. Gardez une copie avant d’enregistrer. À partir de 16 Mio de géométrie, de cibles et de poids, `scene.save` écrit par défaut un fichier binaire. Déplacez le dossier `Nom.assets` avec `Nom.meshshade`.

**Vous utilisez la 0.17.0 ?** Enregistrez votre travail puis choisissez **File → Check for updates… → Open CyInstaller**. Pour une installation Debian, installez le nouveau `.deb` par-dessus le paquet existant.

[CLI, SDK et MCP](.CyDocBuild/manual/fr/automation.md) · [Matériaux](.CyDocBuild/manual/fr/materials.md)

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.18.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
