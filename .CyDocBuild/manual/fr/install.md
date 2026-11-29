---
id: install
title: Installer et mettre à jour
description: Installer MeshShade sous Windows, le mettre à jour et conserver les projets.
section: Manuel MeshShade
parent: overview
order: 2
sourceRevision: 2
---

# Installer et mettre à jour

## Windows x64 {#windows}

Utiliser le setup CyInstaller hors ligne avec un pilote compatible Vulkan 1.1. Le setup propose `%LOCALAPPDATA%\Programs\MeshShade` pour l’utilisateur courant. Pour changer d’emplacement, choisir un autre dossier vide et accessible en écriture.

Pour utiliser le paquet portable, extraire l’archive entière puis ouvrir **MeshShade.exe** à la racine. Garder `bin/resources` et les exemples avec le programme.

Les outils liés à Blender démarrent un processus Blender séparé. Installer Blender à part et renseigner `MESHSHADE_BLENDER` si la détection échoue. Le paquet Windows contient le runtime Python et les bibliothèques d’ingénierie nécessaires à STEP et IFC.

## Mise à jour et récupération {#update}

Dans une installation gérée, choisir **File → Check for updates…**. Si une version est disponible, **Open CyInstaller** affiche ses notes et les choix d’installation. Enregistrer le travail lorsque MeshShade demande de fermer. CyInstaller vérifie le paquet, l’installe et relance l’éditeur. Si une mise à jour échoue plusieurs fois avant la confirmation du démarrage, CyInstaller propose la version précédente lorsqu’elle est disponible.

CyInstaller met à jour une installation gérée dans son dossier enregistré. Pour changer de dossier, enregistrer le travail, sauvegarder les réglages et les projets, puis fermer MeshShade. Désinstaller avec CyInstaller en conservant la configuration et les données, puis relancer le setup hors ligne et sélectionner le nouveau dossier vide. Si une ancienne installation occupe la destination prévue, utiliser son désinstalleur et vérifier que le dossier est vide. Si le dossier contient d’autres fichiers, choisir une destination vide.

Les préférences, les fichiers récents et le profil MCP se trouvent dans `%LOCALAPPDATA%\MeshShade`. Les projets restent aux emplacements choisis lors de l’enregistrement. Relancer le setup pour réparer les fichiers du moteur de mise à jour manquants. Les paquets d’installation Linux et macOS restent à valider pour cette version.
