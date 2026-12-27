---
id: materials
title: Peindre, simuler et rendre
description: Utiliser les couches PBR, les caches physiques et les modes de rendu Vulkan.
section: Manuel MeshShade
parent: overview
order: 5
sourceRevision: 8
---

# Peindre, simuler et rendre

## Peinture PBR {#paint}

Choisir **Paint → 3D**, **Split** ou **UV**. Peindre couleur, rugosité, métal, normales et autres canaux pris en charge sur la même surface. Les couches ont des masques, une opacité et des modes de fusion. Utiliser **Simulate spread** pour la diffusion et le ruissellement sur les îlots UV, **Contact deposition** pour projeter le trajet d’une brosse, et **Baked emitter contact** pour exploiter le cache d’un corps rigide. Régler **Material → Paint canvas** avant de peindre et valider avec Entrée. Chaque emplacement commence à 512 px et accepte une toile carrée jusqu’à 8 192 px. Effacer les pixels peints avant de changer de taille. Essayer **Aster** pour les calques ou **Enamel** pour les normales.

L’onglet **Material** importe les presets et cartes Shaderixel par préfixe commun. **Bake mesh maps** utilise le baker Shaderixel pour l’occlusion, la convexité, la concavité et l’épaisseur. Garder les UV dans la tuile 0–1. Utiliser l’option DirectX pour la carte ORM et l’orientation des normales correspondante.

## Plusieurs matériaux sur un objet {#slots}

1. Dans **Model → Mesh tools → Face**, sélectionner les faces. Maintenir Maj pour étendre la sélection.
2. Ouvrir **Material**, choisir un emplacement ou cliquer sur **+ Add material**, puis **Assign to selected faces**. Un quad utilise un seul emplacement. **Assign to all faces** remplace toutes les affectations.
3. Régler la couleur, la rugosité et le métal ou charger les cartes PBR pour cet emplacement. Chaque carte conserve ses dimensions, y compris les PNG rectangulaires. Les images réutilisées partagent leur stockage. Le nombre de cartes dépend du matériel et de la mémoire disponible.
4. Enregistrer le projet ou exporter un GLB. Garder les PNG référencés avec le projet. Si un emplacement est supprimé, ses faces reviennent au matériau 0. Les projets multi-matériaux nécessitent un lecteur compatible avec la version 6 du format.

Le menu **+** crée aussi un cadre creux avec chanfreins réglables (**Hollow frame**) et un câble à flèche réglable (**Cable or rod**). Mettre la flèche à zéro pour créer une tige droite.

## Revêtements Shaderixel et Unreal {#coatings}

1. Sélectionner un objet puis son emplacement dans **Material**. **Load preset or SXL** accepte les calques JSON et les revêtements SXL1 v2 de type Patina. Le fichier `Nom_Patina.sxl` utilise `T_Nom_Patina.png`, `T_Nom_Deposit.png` et `T_Nom_Detail_N.png` dans le même dossier ou dans un dossier `Textures` voisin. Les deux masques sont linéaires. La normale est au format DirectX.
2. Régler **Wear**, **Dust**, **Scuffs**, **Runoff** et la palette. **Tiling, detail and finish** donne accès aux échelles, à la normale, à la finition et à l’émission. Les couleurs de l’interface sont en sRGB. Les valeurs du SDK et des instances sont linéaires. Le glissement utilise un aperçu raster et se valide en une seule opération.
3. **Manage slots and faces → Copy slot from scene** crée une variante modifiable qui réutilise les images. Lui affecter les faces souhaitées. **Save coating preset** enregistre un JSON réutilisable. Garder les PNG avec le projet. Un nouvel import du SXL recharge les paramètres et les PNG externes. Le graphe exécuté est celui du revêtement Patina. Les changements de câblage et les pixels internes du SXL restent dans Shaderixel.
4. **Export Unreal instances** écrit un manifeste JSON pour les objets visibles. Il associe chaque emplacement concerné à une instance, un parent et trois références de textures. Le script `bin/resources/unreal_instances.py` s’exécute dans Unreal Editor avec Python et Editor Scripting Utilities activés. Définir `MESHSHADE_INSTANCES` avec le chemin du manifeste avant d’ouvrir Unreal. Le parent opaque **Default Lit** doit déjà exister au chemin **Unreal parent**. Importer les trois PNG dans le dossier `Textures` voisin de `Materials` ou définir `MESHSHADE_TEXTURES` avec leur dossier Unreal. Désactiver sRGB et utiliser la compression Normalmap pour la normale.
5. Le script crée ou actualise les instances sous `/Game/MeshShade/<nom du manifeste>`. Utiliser un nom distinct par scène. Le journal indique à quels emplacements les affecter. Les maillages restent intacts. Pour intégrer le rendu dans un GLB ou un BLEND, utiliser l’export classique. Celui-ci convertit le revêtement en une tuile PBR. Hors de la tuile 0–1, les échelles non entières peuvent produire des répétitions différentes du parent. L’export des instances ne transfère pas les calques de peinture du maillage.

## Usure des arêtes et synchronisation {#live}

**Auto edge wear** repère les arêtes convexes, y compris aux coutures UV et entre deux matériaux. Augmenter **Wear** pour exposer le métal puis **VertexWear** pour concentrer l’usure sur les arêtes. À 1, les zones planes restent peintes. À 0, seule la texture Patina pilote l’usure. Le maillage éditable et le masque de sculpture restent intacts. L’aperçu ajoute une bande intérieure aux faces concernées lorsque le budget géométrique le permet. Sur les modèles avec squelette ou très denses, le calcul réutilise les sommets existants. La transition peut alors être plus large.

Pour Unreal, exporter un **FBX** statique via Blender avec l’usure des arêtes active. Choisir **Replace** dans **Vertex Color Import Option**. Le parent doit lire le canal rouge des sommets via **VertexWear**. Un ancien parent reste utilisable avec la valeur 0. Les exports GLB et BLEND intègrent la tuile de textures partagée sans cet effet par sommet.

1. Sélectionner un emplacement dans **Material**, puis son fichier Patina avec **Link SXL on save...**. MeshShade charge aussitôt ses paramètres et les relit après chaque enregistrement dans Shaderixel. La modification d’un PNG externe actualise l’emplacement lié dans MeshShade. Un enregistrement incomplet conserve le dernier résultat valide. **Unlink Shaderixel** garde les réglages actuels.
2. Fermer Unreal. Copier le dossier installé `Unreal/MeshShadeLive` dans le dossier `Plugins` du projet Unreal. Activer MeshShade Live, Python Editor Script Plugin et Editor Scripting Utilities. Préparer le parent et les textures comme indiqué plus haut. Le plugin démarre automatiquement dans l’éditeur.
3. Dans MeshShade, utiliser **Link Unreal...** et choisir `Saved/MeshShade/Live.json` dans ce projet Unreal. Affecter une fois les instances créées sous `/Game/MeshShade/Live/MI_MeshShade_<identifiant objet>_<emplacement>`. Le plugin enregistre les changements dans ces instances dédiées après chaque modification validée. Utiliser une scène liée par projet Unreal pour éviter de réutiliser les mêmes identifiants. **Disconnect Unreal** arrête l’envoi.

Les liens durent le temps de la session. Les modifications circulent dans le sens Shaderixel → MeshShade → Unreal. L’éditeur utilise les textures déjà importées. Réimporter dans Unreal les images ou la géométrie modifiées à l’extérieur, ou [mettre à jour un personnage sur place](doc:automation#unreal-update). Pour automatiser, utiliser `live=true` avec `material.shaderixel_import` ou `scene.export_unreal_materials`. Sans interface, appeler `scene.sync_links` pour actualiser les liens. Utiliser `mesh.edge_mask` pour inspecter le masque.

## Physique {#physics}

Configurer les collisions, corps rigides ou mous, tissus ou particules dans **Physics**, puis choisir **Bake simulation**. Pour un liquide ou un gaz, ajouter un **Fluid domain** et une source du même type. Utiliser la timeline pour inspecter le cache. **Rest pose** montre la géométrie source et **Apply current pose** applique l’image sélectionnée en une opération annulable. Les fluides vont jusqu’à 60 images à une résolution de 16 à 48. Les autres simulations vont jusqu’à 240 images.

## Rendu Vulkan {#render}

Utiliser **Path** pour la prévisualisation progressive. MeshShade utilise les ray queries sur les appareils Vulkan compatibles et propose un moteur BVH Vulkan sur les autres appareils pris en charge. Régler les lumières dans **Edit → Scene lighting**. **Render** exporte un PNG depuis la caméra courante. Les réglages vont jusqu’à 4096 × 4096 pixels et 64 échantillons, avec débruitage GPU pour le path tracing.

Les maillages peuvent dépasser un million de triangles par objet. Le rendu cumule les objets visibles et leurs répétitions. La capacité dépend des tampons Vulkan, de la mémoire disponible et des indices sur 32 bits. Le JSON d’un projet ou d’une requête de traitement peut atteindre 1 Gio. Les opérations procédurales vérifient aussi leur consommation mémoire avant de multiplier la géométrie. Pour le moteur natif, consulter `triangles` et `path_capacity` dans le résultat de `render.image`.

## Relief par parallaxe {#parallax}

Dans **Material → Height / POM**, charger un PNG de hauteur linéaire. Le rouge code la hauteur, du noir au fond jusqu’au blanc en surface. L’import d’un jeu Shaderixel reconnaît `_Height.png`. On peut aussi passer `maps.height` à `material.shaderixel_textures`. Chaque emplacement garde sa propre carte et ses réglages.

Activer **Enable parallax**, puis régler **UV depth** et les nombres minimal et maximal de pas. Commencer à 0,02 avec 8 à 32 pas et vérifier le résultat de biais. L’angle de vue fait varier le nombre de pas entre ces bornes. Le POM décale les UV des cartes de surface sans modifier le contour du maillage, les ombres géométriques ou les collisions. Il faut des UV et un détail de surface visible, par exemple une normale ou un motif.

Avec le SDK, utiliser `c.parallax(obj, .02, slot=1, height="Grille_Height.png", min_steps=8, max_steps=32)`. La commande `material.parallax` accepte une profondeur de 0 à 0,25 en unités UV et de 1 à 128 pas. Une profondeur nulle désactive le relief en gardant la carte. `paint.export` inclut la hauteur si elle est liée.

`material.shaderixel_import` lit un profil Shaderixel `.sxmat.json` ou `.sxdecal.json` avec ses images, sa hauteur et son parallaxe. `decal.project` accepte aussi `.sxdecal.json`. L’échelle POM de Shaderixel et `depth` ont la même valeur. Le zéro diffère : gris moyen dans Shaderixel, blanc en surface dans MeshShade.

`material.audit`, ou `c.audit_materials()`, contrôle tous les emplacements sans modifier la scène : images absentes ou illisibles, relief présent dans le profil mais pas dans l’emplacement, textures sans UV. Chaque alerte donne, si possible, l’appel qui la corrige dans `fix`. `profiles` cherche les profils dans un dossier par le contenu des images.

Le glTF n’a pas de parallaxe. MeshShade garde la hauteur et ses réglages dans `extras.MeshShade.relief` du GLB et les relit à l’import. FBX, OBJ, STL et PLY ne les transportent pas et l’export le signale.

## Cyveyl {#cyveyl}

Sur une version compilée avec Cyveyl et un GPU compatible avec les requêtes de rayons Vulkan, choisir **Cyveyl** à côté de **Material** et **Path** dans la vue 3D. Le rendu ReSTIR s’affiche directement dans le viewport. Pendant les déplacements, le rendu raster maintient l’interaction. À cadrage stable, l’aperçu passe d’une à huit images accumulées, avec débruitage et deux rebonds. Le grand côté est limité à 1 536 pixels dans cette vue. La barre d’état indique la progression. Le choix reste enregistré dans le projet avec `view.set` et `cyveyl_preview=true`.

Les deux modes Cyveyl évaluent le POM et les masques de calques Shaderixel. Les revêtements SXL Patina sont convertis en tuiles PBR au chargement. La répartition exacte de l’usure par sommet peut différer. Les décalques projetés et les mesh decals utilisent leur masque alpha. Une opacité intermédiaire produit une trame de couverture stable dans la texture.

Pour exporter un PNG, choisir **Render → Renderer → Cyveyl ReSTIR**. Commencer par 8 à 16 images, 2 rebonds et le débruitage SVGF. **Cyveyl offline** accumule des échantillons sans débruitage. Commencer par 32 échantillons et 4 rebonds.

`tone="agx"` relève les tons sombres et retient les blancs. La courbe par défaut, `aces`, est celle des modes `path` et `raster`.

Dans `render.image`, indiquer `mode="cyveyl_rt"` ou `mode="cyveyl_pt"`, `samples` de 1 à 64 et `bounces` de 1 à 8. Le premier appel charge les ressources. Garder la même session pour réutiliser la scène GPU entre deux cadrages. Après 30 secondes sans rendu, le processus se ferme. Vérifier `scene_reused`, `backend`, `decals`, `host_materials` et `timing_ms`.

## Transfert du high poly vers le low poly {#bake-detail}

1. Aligner les deux objets en mètres. Préparer des UV sans chevauchement dans la tuile 0–1 du matériau cible. La source détaillée peut être masquée et sans UV. Désactiver les répétitions. Les modificateurs et les transformations sont pris en compte.
2. Sélectionner le low poly et son emplacement de matériau. Dans **Material → Bake high to low**, choisir le high poly et un dossier vide. Régler **Front** et **Back** en mètres depuis la surface cible. Le rayon part devant la surface et traverse celle-ci vers l’arrière, le long de la normale.
3. Choisir DirectX pour Unreal ou décocher cette option pour OpenGL. **Apply normal, height and masks to low poly** affecte la normale, la hauteur et les masques à l’emplacement sélectionné. Conserver les PNG avec le projet. Masquer le high poly pour inspecter le résultat.
4. Contrôler `misses` par rapport à `texels`. Les rayons manqués gardent les informations du low poly. Ajuster les distances et vérifier les normales. Si tous les rayons manquent, aucun fichier n’est publié.

Les six cartes PNG 8 bits comprennent la normale tangente, la courbure (0,5 sur un plan), l’occlusion ambiante, la hauteur relative (0,5 sur la surface), l’épaisseur et `mesh_maps` (R occlusion, G convexité, B concavité, A épaisseur). Activer le POM sur le low poly pour utiliser la hauteur dans le viewport. Le transfert conserve la silhouette et la topologie du low poly.

La première ligne des images est le haut, où `v` vaut 1. `channel="uv1"` cuit dans le second jeu d’UV quand le premier se répète. Ces images ne sont pas liées au matériau. `edge_radius` règle en mètres l’étendue de la convexité autour d’une arête : le réduire autour des vis et des petits congés. `ao_distance` limite la portée de l’occlusion. Le résultat donne les distances utilisées. Ces réglages existent aussi dans `material.shaderixel_bake`.
