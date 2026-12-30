---
id: install
title: Installer et mettre à jour
description: Installer MeshShade sous Windows ou Linux, le mettre à jour et conserver les projets.
section: Manuel MeshShade
parent: overview
order: 2
sourceRevision: 10
---

# Installer et mettre à jour

## Windows x64 {#windows}

Utiliser le setup CyInstaller hors ligne avec un pilote compatible Vulkan 1.1. Le setup propose `%LOCALAPPDATA%\Programs\MeshShade` pour l’utilisateur courant. Pour changer d’emplacement, choisir un autre dossier vide et accessible en écriture.

Les outils liés à Blender démarrent un processus Blender séparé. Installer Blender à part et renseigner `MESHSHADE_BLENDER` si la détection échoue. Le paquet Windows contient le runtime Python et les bibliothèques d’ingénierie nécessaires à STEP et IFC.

## Linux x64 {#linux}

Utiliser le `.run` pour une installation personnelle ou installer le `.deb` téléchargé avec `sudo apt install ./MeshShade-0.19.0-linux-x64.deb`. Le paquet cible les distributions compatibles avec Ubuntu 24.04, Vulkan 1.1, les bibliothèques d’exécution X11 ou Wayland et Python 3.12 pour les bibliothèques STEP et IFC fournies. Garder le format installé lors des mises à jour.

## Copies portables {#portable}

CyInstaller réserve `*-portable-payload.zip` à la mise à jour des copies existantes. Pour une nouvelle copie, extraire l’intégralité de `*-portable.zip` et lancer **MeshShade.exe** sous Windows ou **MeshShade** sous Linux à sa racine. Déplacer le dossier entier si nécessaire. Chaque copie conserve ses réglages dans `UserData/config` et préserve `UserData/data`, `UserData/cache`, `UserData/logs` et `Projects`. Mettre dans `Projects` les documents qui doivent suivre la copie. Chaque copie utilise son propre moteur et ses propres réglages.

## Mise à jour et récupération {#update}

**Compatibilité des projets** — MeshShade 0.19.0 lit les formats 1 à 51. La 0.18.0 lit les formats 1 à 12. Gardez une copie avant d’enregistrer un plan dans un format plus récent. Lorsque vous déplacez `Nom.meshshade`, emportez aussi le dossier `Nom.assets` et le fichier de visite `Nom.walk` s’ils existent.

Pour démarrer la visite d’un projet équipé d’un fichier `.walk`, lancez `MeshShade --open Nom.meshshade --visit` depuis le dossier de l’application avec le chemin du projet. Les calculs fins portent sur la géométrie numérique du doublage. Ils ne certifient pas la tenue en pression.

Si la 0.17.0 refusait d’ouvrir un projet où une couture UV coupait un quad, ouvrez le fichier d’origine dans la 0.19.0 et enregistrez une copie. Conservez le dossier `.assets` correspondant à côté du projet, en particulier si la géométrie est stockée en binaire.

Dans une installation gérée, choisir **File → Check for updates…**. Si une version est disponible, **Open CyInstaller** affiche ses notes et les choix d’installation. Enregistrer le travail lorsque MeshShade demande de fermer. CyInstaller vérifie le paquet, l’installe et relance l’éditeur. Si une mise à jour échoue plusieurs fois avant la confirmation du démarrage, CyInstaller propose la version précédente lorsqu’elle est disponible.

CyInstaller met à jour une installation gérée dans son dossier enregistré. Pour changer de dossier, enregistrer le travail, sauvegarder les réglages et les projets, puis fermer MeshShade. Désinstaller avec CyInstaller en conservant la configuration et les données, puis relancer le setup hors ligne et sélectionner le nouveau dossier vide. Si une ancienne installation occupe la destination prévue, utiliser son désinstalleur et vérifier que le dossier est vide. Si le dossier contient d’autres fichiers, choisir une destination vide.

Le mode GitHub contacte le dépôt public de MeshShade en HTTPS et vérifie les empreintes SHA-256 des fichiers téléchargés.

Les préférences installées et le profil MCP restent dans `%LOCALAPPDATA%\MeshShade` sous Windows ou `$XDG_CONFIG_HOME/MeshShade` sous Linux, avec `~/.config/MeshShade` par défaut. Les projets restent aux emplacements choisis lors de l’enregistrement.

### Migrer une installation Windows 0.10.1 signée {#migration}

Enregistrer le travail et sauvegarder les projets ainsi que `%LOCALAPPDATA%\MeshShade`. Fermer MeshShade, désinstaller la 0.10.1 avec le choix **Conserver** la configuration et les données, puis lancer le setup hors ligne 0.19.0. Depuis la CLI de l’ancienne installation, la commande est `_cyinstall\cyinstall.exe uninstall --app mrmybal.meshshade`, sans `--clean`. Le reçu signé refuse le mode GitHub lors d’une mise à jour ordinaire. Pour une ancienne version portable autonome, extraire la 0.19.0 dans un nouveau dossier et copier les projets dans `Projects` ainsi que l’ancien fichier `editor.json` dans `UserData/config` pour récupérer ses réglages.
