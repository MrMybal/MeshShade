# MeshShade 0.19.0

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.19.0)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Dessinez les contours des planchers, ajoutez des niveaux et des gaines d’ascenseur. Les percements et les paliers suivent le plan.
- Parcourez le projet à hauteur humaine. Après une modification, vérifiez les collisions et les trajets vers les destinations, y compris entre étages.
- Modifiez les sommets, arêtes et faces de la coque. Dans **F8 → Coque**, repérez les défauts de raccord et protégez les ouvertures à conserver avant de colmater une fente.
- Automatisez les contrôles avec les commandes `plan.*` et `walk.*` du profil MCP `cad`.

**Compatibilité des projets** — MeshShade 0.19.0 lit les formats 1 à 51. La 0.18.0 lit les formats 1 à 12. Gardez une copie avant d’enregistrer un plan dans un format plus récent. Lorsque vous déplacez `Nom.meshshade`, emportez aussi le dossier `Nom.assets` et le fichier de visite `Nom.walk` s’ils existent.

**Vous utilisez la 0.18.0 ?** Enregistrez votre travail puis choisissez **File → Check for updates… → Open CyInstaller**. Pour une installation Debian, installez le nouveau `.deb` par-dessus le paquet existant.

[CLI, SDK et MCP](.CyDocBuild/manual/fr/automation.md) · [Matériaux](.CyDocBuild/manual/fr/materials.md)

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.19.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
