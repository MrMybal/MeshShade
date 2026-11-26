---
id: materials
title: Peindre, simuler et rendre
description: Utiliser les couches PBR, les caches physiques et les modes de rendu Vulkan.
section: Manuel MeshShade
parent: overview
order: 5
sourceRevision: 1
---

# Peindre, simuler et rendre

## Peinture PBR {#paint}

Choisir **Paint → 3D**, **Split** ou **UV**. Peindre couleur, rugosité, métal, normales et autres canaux pris en charge sur la même surface. Les couches ont des masques, une opacité et des modes de fusion. Utiliser **Simulate spread** pour la diffusion et le ruissellement sur les îlots UV, **Contact deposition** pour projeter le trajet d’une brosse, et **Baked emitter contact** pour exploiter le cache d’un corps rigide. La peinture utilise des textures de 512 × 512 par matériau. Essayer **Aster** pour les calques ou **Enamel** pour les normales.

L’onglet **Material** importe les presets et cartes Shaderixel par préfixe commun. **Bake mesh maps** utilise le baker Shaderixel pour l’occlusion, la convexité, la concavité et l’épaisseur. Garder les UV dans la tuile 0–1. Utiliser l’option DirectX pour la carte ORM et l’orientation des normales correspondante.

## Physique {#physics}

Configurer les collisions, corps rigides ou mous, tissus ou particules dans **Physics**, puis choisir **Bake simulation**. Pour un liquide ou un gaz, ajouter un **Fluid domain** et une source du même type. Utiliser la timeline pour inspecter le cache. **Rest pose** montre la géométrie source et **Apply current pose** applique l’image sélectionnée en une opération annulable. Les fluides vont jusqu’à 60 images à une résolution de 16 à 48. Les autres simulations vont jusqu’à 240 images.

## Rendu Vulkan {#render}

Utiliser **Path** pour la prévisualisation progressive. MeshShade utilise les ray queries sur les appareils Vulkan compatibles et propose un moteur BVH Vulkan sur les autres appareils pris en charge. Régler les lumières dans **Edit → Scene lighting**. **Render** exporte un PNG depuis la caméra courante. Les réglages vont jusqu’à 4096 × 4096 pixels et 64 échantillons, avec débruitage GPU pour le path tracing.
