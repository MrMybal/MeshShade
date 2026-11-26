---
id: engineering
title: CAO, architecture et nœuds
description: Construire des solides exacts, modéliser un bâtiment et générer de la géométrie procédurale.
section: Manuel MeshShade
parent: overview
order: 4
sourceRevision: 1
---

# CAO, architecture et nœuds

## Solides CAO {#cad}

Dans **CAD**, ouvrir **Sketch editor** pour définir le profil, les points de construction et les trous circulaires. Cliquer avec Maj dans l’ordre des points à contraindre, puis utiliser **Solve preview** pour voir la solution et les degrés de liberté. Choisir **Use profile**, puis **Create solid** ou **Update solid**. Le format STEP échange le B-rep exact d’Open CASCADE. **Constrained plate** est un exemple éditable.

La commande SDK `cad.sketch_solve` retourne les coordonnées résolues, le résidu et les degrés de liberté. Utiliser la même esquisse dans une recette `sketch_extrude` avec `cad.set` pour créer le solide. Activer `require_fully_constrained` pour exiger zéro degré de liberté.

## Architecture {#architecture}

Ouvrir **Workshop** pour éditer murs, dalles, poutres ou poteaux sur des étages nommés. **Room shell** crée un sol et quatre murs. Sélectionner un mur orienté X ou Y pour y placer une porte ou fenêtre rectangulaire. Utiliser IFC4 pour échanger le bâtiment et ses ouvertures. **File → Export → Dimensioned plan** écrit un SVG coté. Les paramètres éditables au réimport s’appuient sur les propriétés d’auteur MeshShade.

## Nœuds de géométrie {#nodes}

Combiner primitives, transformations, réseaux, dispersion surfacique, déformations, miroir, soudure et subdivision. Sélectionner un nœud pour modifier ses paramètres dans l’inspecteur. **Fit nodes** cadre le graphe et **Arrange nodes** réorganise sa disposition. Le document garde paramètres, liens et disposition. **Bake to mesh** convertit un solide ou un graphe évalué avant sculpture ou animation. `graph.describe` liste les opérateurs et `graph.evaluate` inspecte la géométrie d’un nœud.
