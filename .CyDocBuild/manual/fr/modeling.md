---
id: modeling
title: Modéliser, sculpter et animer
description: Éditer les composants, reconstruire la topologie et animer objets ou armatures.
section: Manuel MeshShade
parent: overview
order: 3
sourceRevision: 4
---

# Modéliser, sculpter et animer

## Édition du maillage {#mesh}

Dans **Model**, **Tab** alterne entre mode objet et composants. **1**, **2** et **3** sélectionnent sommets, arêtes et faces. **Maj** étend la sélection et **B** trace un rectangle. **G**, **R** et **S** choisissent les poignées de transformation. Pendant le geste, **Maj** active les incréments et **Échap** annule. **Maj+D** duplique l’objet.

Choisir **Edge → Select loop**, **Select ring** ou **Loop cut** sur les bandes connectées de quads. Utiliser **Bridge loops** ou **Fill holes** sur les contours ouverts. Empiler le miroir, la subdivision, la coque et le réseau dans **Tools → Modifiers**. **Up** et **Down** modifient l’ordre, **Apply settings** enregistre les paramètres, et **Bake stack** remplace la base par le résultat évalué. L’exemple **Vent grille** illustre ce parcours.

## Retopologie et sculpture {#surface}

Ouvrir **Surface cage** dans **Retopo**. Avec **Quad draw**, poser quatre coins sur la référence dans l’ordre du contour et réutiliser les points proches. **Grid patch** subdivise les coins en quads projetés. **Move** déplace les points, **Weld on snap** les soude, et **Surface and relaxation** décale, détend ou reprojette la cage. **Finish cage** crée le maillage éditable. QuadriFlow génère une retopologie automatique sur une surface compatible.

Dans **Sculpt**, faire glisser une brosse sur le maillage. Maintenir **Maj** pour lisser ou **Alt** pour inverser le geste. **Topology** règle les niveaux et le remeshing voxel. **Mask** protège des zones et **Mask controls** filtre le masque ou l’extrait en maillage indépendant avec une épaisseur réglable. Les événements compatibles Windows Ink apportent la pression du stylet.

## Animation et échange {#animation}

Ouvrir **Rotor test** ou **Flex arm**. Choisir une image dans la timeline puis presser **I** pour insérer une clé. **Espace** lit la plage. Glisser une clé pour changer son temps ou modifier les canaux et les poignées Bézier dans **Curves**. Dans **Armature**, créer des os avec parents, lier le maillage, puis peindre les poids d’un os. Poser les os seuls ou orienter une chaîne avec la cinématique inverse.

**File → Import** accepte BLEND, GLB, glTF, OBJ, STL, PLY et FBX. Les exports comprennent BLEND, GLB, OBJ, STL et PLY. BLEND préserve les quads éditables et les données de l’armature. GLB exporte la géométrie triangulée, les articulations et poids compatibles, ainsi que l’animation échantillonnée. La reconstruction des contrôleurs et contraintes Blender reste à intégrer.

## Adapter un personnage et ses accessoires {#characters}

Travaillez dans le même repère local, en pose de repos. Gardez une copie du corps neutre. Pour changer ses proportions, déplacez les sommets sans les réordonner ni modifier les faces. Avec `mesh.verify_canonical`, examinez les sommets, les coutures UV, les faces inversées et la symétrie avant de continuer.

Utilisez `rig.refit_armature` pour adapter le squelette au nouveau corps. `mesh.rbf_fit_asset` déforme un vêtement ou un accessoire en interpolant le déplacement du corps. Le paramètre `transfer_skin=True` transfère aussi les poids. Pour un accessoire déjà ajusté, utilisez directement `rig.transfer_skin`. Vérifiez ensuite les articulations en mouvement. Une armature accepte jusqu’à 512 os et la liaison utilise quatre influences par défaut, huit avec `max_influences=8`.

Pour une expression, extrayez les écarts entre la forme neutre et la forme cible avec `mesh.morph.extract_delta`. `mesh.morph.edit` isole une cible pour la sculpture. Rappelez cet outil sans nom pour revenir au mélange. [Exemple Python pour CyDNA](doc:automation#cydna)

Pour mélanger des visages de même topologie, peignez un masque dans **Sculpt** et gardez-le dans **Zones** avec **Store mask**. **Show** affiche une zone en couleur et **Copy zones from** reprend les zones d’un autre visage. Dans **Face**, choisissez un donneur par zone puis réglez **Shape**, **Size** et **Place**. **Random** tire un visage entier en une seule étape d’annulation. **Freeze face** fixe le résultat dans le neutre. Si les donneurs sont encore dans la scène, leurs expressions sont aussi mélangées dans chaque zone. Sinon, celles du neutre sont gardées. [Exemple Python pour les zones du visage](doc:automation#face-zones), [contrôles et paupières](doc:automation#face-bake)

Les photos du personnage reliées au modèle apparaissent dans une bande en bas de la vue. Cliquez sur l’une d’elles pour regarder par sa caméra, puis comparez avec **Overlay**, **Half**, **Blink** ou **Outline**. Tourner la vue ramène à la vue libre. [Exemple Python pour les photos](doc:automation#photos)

Un personnage déjà présent dans Unreal peut recevoir sa nouvelle forme et ses expressions sans nouvel import. [Mettre à jour un personnage dans Unreal](doc:automation#unreal-update)
