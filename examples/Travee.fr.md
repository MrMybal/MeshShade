# Varenne · Escale · Travée 17

## Ouvrir la travée

Extraire l’archive complète. Sous Windows, lancer **Open-Travee.cmd** pour éditer les modules, ou **Open-Cycle.cmd** puis revenir à la première image et cliquer sur **Play**. Le lecteur s’ouvre à l’image 222, au franchissement de la porte. La séquence dure 12 s à 30 images/s. Le ralenti sert à examiner l’entrée, la réception et les deux butées du rideau.

![Palette au seuil](Captures/Palette.png)

Les projets MeshShade sont dans le dossier `Travee`. Garder chaque fichier `.meshshade` avec son répertoire `.assets`. Le modèle est en mètres, Z vers le haut. Le centre du seuil vaut (0, 0, 0) dans la travée et (265, −18,68, −54) dans le plan V7 de la station. Le fret arrive de Y négatif. Le pupitre est à droite en regardant le quai depuis le tri.

| Document | Usage |
|---|---|
| [Travee-17](Travee/Travee-17.meshshade) | Source de fabrication ouverte, sans charge ni gabarit d’essai |
| [Cycle](Travee/Cycle.meshshade) | Rideau, palette et conteneur sur trois pistes |
| [Palette](Travee/Palette.meshshade) | Inspection à hauteur d’œil |
| [Fermee](Travee/Fermee.meshshade) | Position basse de référence |
| [Conception](Travee/Conception.meshshade) | Volumes réservés autour du passage |
| [Collisions](Travee/Collisions.meshshade) | 27 volumes simples, mobile en turquoise en [vue arrière](Captures/Arriere.png) |
| [Reimport-FBX](Travee/Reimport-FBX.meshshade) | Modules relus depuis les FBX et replacés d’après l’assemblage |

La travée centrale de 16 m et ses voisines couvrent 48 m de façade. La hauteur du mur vient du lot 4, soit 12 m. Les 6 m du témoin w17 définissaient seulement sa partie basse. La bande de plafond et les retours latéraux représentent les raccords du prototype. Le projet de station complet reste indépendant.

Le [panorama](Captures/Panorama.png), les [conduites et leurs appuis](Captures/Air.png), le [pupitre](Captures/Pupitre.png) et la [vue du rideau fermé](Captures/Fermee.png) permettent de relire la silhouette, les raccords et les zones manipulées. Les matériaux emploient des teintes, des fractions métalliques et des rugosités par face.

## Résultats à l’échelle réelle

| Mesure | Conception | Visuel et réimport FBX / GLB | Unreal 5.8.4 |
|---|---:|---:|---:|
| Entre jambages | 10,00 m | 10,00 m | 1 000 cm |
| Sol sous linteau | 5,40 m | 5,40 m | 540 cm |
| Trajet contrôlé | 23,82 m | 23,82 m | 2 382 cm |
| Course du rideau | 5,41 m | 5,41 m | 541 cm |

La surface de transport est à 0,10 m du sol, ce qui laisse 5,30 m jusqu’au linteau. La palette de 6,56 × 2,92 m porte un conteneur de 6,06 × 2,44 × 2,56 m. L’enveloppe réservée de 6,74 × 3,20 m s’étend entre Z 0,181 et 3,42 m. Centrée, elle conserve **1,63 m par côté** et **1,98 m au-dessus**. Le contrôle de palette utilise 1 mm de levée pour distinguer l’appui prévu d’un obstacle.

- Le contrôle balaie tout le segment entre la table et la réception, de Y −17,82 à +6 m. Chaque remplacement est testé dans l’ensemble de la travée. Les mesures au seuil et le balayage du rectangle utile incluent les retours du cadre.
- Un déport de ±1,64 m provoque un contact du côté attendu. Le rideau en position basse arrête le fret et la capsule. À mi-course il bloque le fret. La réouverture rétablit le passage.
- Le pivot du rideau est au bord inférieur, à Y +0,40 m. Ses deux positions Z sont 0,12 et 5,53 m, avec une garde nominale de 2 cm sur la table en position basse. La glissière arrière permet la remontée. Les 32 galets partagent une géométrie, un axe X et une collision de support continue portée par la table.
- MeshShade utilise une boîte piéton de 0,84 × 0,84 × 1,92 m. Unreal balaie une capsule de rayon 42 cm et de demi-hauteur 96 cm à X +450 cm. Le cube étalon de 1 m et la prise décentrée (35, 45, 50) cm contrôlent les axes. L’étalon est retiré du niveau.

## Échanges et reprise

Le [manifeste](Travee/manifest.json) conserve les deux étapes du trajet du lot 4, les mesures, les 15 substitutions et les identifiants de réimport. La [liste des modules](Travee/modules.json) associe chaque nom stable à ses IDs de conception, de production et de collision, son pivot, ses prises et ses matériaux. Le galet délègue sa collision à la table. Le second export a conservé les noms, IDs, placements, prises et associations UCX.

Le [GLB](Travee/Travee-17.glb) utilise (X, Z, −Y) en mètres, avec 15 géométries, 46 placements et 17 880 triangles placés. Les [FBX et leur assemblage](Travee/FBX/assembly.json) utilisent des origines locales. Les boîtes UCX sont incluses dans les FBX. L’export exclut la charge de démonstration et les aides de contrôle.

**Unreal** ouvre [VarenneQA](VarenneQA/VarenneQA.uproject) avec Unreal Engine 5.8. Le niveau `/Game/Varenne/Transit17` contient des acteurs individuels afin que le rideau et les galets restent mobiles. Le profil FBX classique applique une seule conversion vers (100X, −100Y, 100Z) en centimètres. La génération automatique de collision est désactivée. Le [relevé Unreal](VarenneQA/Unreal.json) contient les 17 sondages, les 22 prises et les 27 volumes sur le niveau sauvegardé puis rouvert.

Pour refaire les contrôles natifs dans PowerShell depuis le dossier extrait, utiliser Python 3. Le second appel relit un projet sans le modifier sur disque.

```powershell
python -B tests/bay.py bin/meshshade-cli.exe
python -B tests/bay.py bin/meshshade-cli.exe Travee/Reimport-FBX.meshshade
```

Pour reconstruire les fichiers avec Blender installé et détectable par MeshShade, choisir un dossier de sortie neuf.

```powershell
python -B examples/build_travee.py bin/meshshade-cli.exe NouvelleTravee
```

Pour refaire l’import Unreal, copier uniquement le fichier `.uproject` et le répertoire `Config` sous un nouveau dossier `VarenneQA`, choisir `/Engine/Maps/Entry` comme carte de démarrage et ouvrir ce projet vide. Y exécuter `NouvelleTravee/verify_travee_ue.py` via Python dans l’éditeur. Le script refuse un dossier de contenu Varenne déjà présent. Il crée les actifs, sauvegarde puis rouvre le niveau et écrit `Unreal.json` à la racine du projet de test.

**Limites** — Les tests sont géométriques et cinématiques. Aucun calcul de résistance, de puissance moteur, d’asservissement ou de sécurité d’exploitation n’est inclus. La rotation motorisée des galets reste à définir. Les petites pièces de finition partagent des volumes simplifiés. Le modèle d’essai ne remplace pas automatiquement les six accès de la station.
