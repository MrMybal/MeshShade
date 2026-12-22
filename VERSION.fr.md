# MeshShade 0.16.0

[English](VERSION.md) · [README](README.fr.md) · [Fichiers de la version](https://github.com/MrMybal/MeshShade/releases/tag/v0.16.0)

MeshShade est en développement. Cette version comprend l’éditeur, la CLI et le SDK Python pour Windows et Linux x64.

- Contrôlez les jeux et les pénétrations avec `scene.check_contacts`. Cadrez un défaut dans une planche multivue, puis prévisualisez le déplacement des fixations après une retouche.
- Transférez les poids, ajustez une armature ou adaptez un accessoire par interpolation RBF. Vérifiez la topologie avant d’exporter les formes en JSON ou en `.cydnapack`.
- Regroupez plusieurs opérations en une seule annulation avec `scene.batch`. Limitez le catalogue MCP annoncé avec `--tools` ou `--mcp-tools`.
- Mesurez l’étirement des textures par matériau et utilisez jusqu’à quatre canaux UV. Les exports Unreal incluent les cartes de hauteur et les réglages de relief POM.
- Récupérez un projet après un arrêt imprévu et retrouvez des arêtes nettes après lissage ou sculpture.

**Compatibilité des projets** — Conservez une copie avant d’enregistrer si vous devez revenir à la 0.15.0. Les cibles de déformation, les armatures de plus de 128 os et les liaisons à huit influences nécessitent au moins le format 10. Les groupes, les supports, les canaux UV supplémentaires et certaines primitives avec des réglages de résolution ou de couture utilisent le format 11. La 0.15.0 lit les formats jusqu’au 9.

[Assemblages et scripts](.CyDocBuild/manual/fr/automation.md) · [Personnages](.CyDocBuild/manual/fr/modeling.md)

Linux cible les distributions compatibles avec Ubuntu 24.04. Certains outils de maillage, d’armature et de simulation nécessitent une installation Blender séparée.

Pour migrer une installation Windows 0.10.1 signée, la désinstaller en conservant la configuration et les données, puis lancer le setup hors ligne 0.16.0. [Manuel d’installation et de migration](Documentation/Documentation.html#/fr/install)

[Journal des changements](CHANGELOG.md) · [Suivi des problèmes](https://github.com/MrMybal/MeshShade/issues)
