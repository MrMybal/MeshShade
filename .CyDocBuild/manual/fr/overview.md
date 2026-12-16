---
id: overview
title: Premiers pas
description: Ouvrir MeshShade, naviguer dans une scène et découvrir les espaces de travail.
section: Manuel MeshShade
order: 1
sourceRevision: 2
---

# Premiers pas

MeshShade est un éditeur 3D Vulkan pour la modélisation, la sculpture, l’animation, la géométrie procédurale, la CAO et l’architecture. L’interface, le SDK, la CLI et le MCP partagent les mêmes opérations et le même format de projet.

## Ouvrir un projet {#open-project}

Lancer **MeshShade.exe** à la racine du paquet Windows. Depuis l’accueil, choisir **New project**, **Open project**, un fichier récent ou un exemple. Déposer un fichier 3D pris en charge dans la fenêtre pour l’importer. Enregistrer au format `.meshshade` pour garder les maillages source, les modificateurs, les niveaux de sculpture, les clés, les calques et les données d’ingénierie éditables.

```image
{"id":"workspace","src":"assets/workspace.png","alt":"Espace de retopologie de MeshShade avec cage projetée, scène et panneaux d’outils","controls":"minimal"}
```

## Navigation {#navigation}

Faire glisser avec le clic droit pour orbiter, avec le clic du milieu pour déplacer la vue, et utiliser la molette pour zoomer. **F** cadre la sélection. Les onglets changent d’espace, le panneau Scène sélectionne les objets et l’inspecteur règle leurs propriétés. **Ctrl+Maj+F** ouvre la recherche de commandes.

- [Installation et mises à jour](doc:install)
- [Modélisation et animation](doc:modeling)
- [CAO, architecture et nœuds](doc:engineering)
- [Peinture, simulation et rendu](doc:materials)
- [CLI, SDK et MCP](doc:automation)

## Reconstruction et sculpture {#reconstruction}

Ouvrir **File → AI Reconstruction**. Dans **Components**, vérifier la mémoire disponible et télécharger uniquement les composants souhaités. Les modèles et environnements IA facultatifs restent dans le stockage utilisateur. Dans **Exchange**, charger un GLB statique. Utiliser **Regions** pour protéger une ouverture, **Organic** pour sculpter une copie et **Production** pour comparer les silhouettes et reprojeter les textures. Les avis de Qwen restent indicatifs.

Dans **Workflow**, charger un graphe JSON et vérifier ses liens avant le calcul. La reprise rejoue les modifications de scène et réutilise les résultats de fichiers vérifiés. Le calcul à distance nécessite une machine SSH de confiance configurée au préalable. Les guides détaillés se trouvent dans le dossier Documentation de l’installation.
