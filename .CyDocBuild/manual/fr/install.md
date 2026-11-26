---
id: install
title: Installer et mettre à jour
description: Installer MeshShade sous Windows, le mettre à jour et conserver les projets.
section: Manuel MeshShade
parent: overview
order: 2
sourceRevision: 1
---

# Installer et mettre à jour

## Windows x64 {#windows}

Utiliser le setup CyInstaller hors ligne avec un pilote compatible Vulkan 1.1. Le setup installe MeshShade pour l’utilisateur courant, généralement dans `%LOCALAPPDATA%\Programs\MeshShade`. Choisir une destination vide lors de la première installation. Pour utiliser le paquet portable, extraire l’archive entière puis ouvrir **MeshShade.exe** à la racine. Garder `bin/resources` et les exemples avec le programme.

Les outils liés à Blender démarrent un processus Blender séparé. Installer Blender à part et renseigner `MESHSHADE_BLENDER` si la détection échoue. Le paquet Windows contient le runtime Python et les bibliothèques d’ingénierie nécessaires à STEP et IFC.

## Mise à jour et récupération {#update}

Dans une installation gérée, choisir **File → Check for updates…**. Si une version est disponible, **Open CyInstaller** affiche ses notes et les choix d’installation. Enregistrer le travail lorsque MeshShade demande de fermer. CyInstaller vérifie le paquet, l’installe et relance l’éditeur. Si une mise à jour échoue plusieurs fois avant la confirmation du démarrage, CyInstaller propose la version précédente lorsqu’elle est disponible.

Les préférences, les fichiers récents et le profil MCP se trouvent dans `%LOCALAPPDATA%\MeshShade`. Les projets restent aux emplacements choisis lors de l’enregistrement. Relancer le setup pour réparer les fichiers du moteur de mise à jour manquants. Les paquets d’installation Linux et macOS restent à valider pour cette version.
