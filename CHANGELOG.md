# Changelog

## [0.19.0] - 2026-12-30

### Plans et visites

- Création de plans paramétriques et validation des trajets de livraison. Les modifications locales limitent le recalcul aux éléments et aux parcours concernés.
- Visite à hauteur humaine avec collisions et guidage entre niveaux. Les changements apportés aux planchers, aux ascenseurs et au mobilier actualisent la visite.
- Édition de la coque par profils, sommets, arêtes et faces. Le contrôle des raccords et des fentes distingue les ouvertures protégées des défauts à corriger.
- Commandes `plan.*` et `walk.*` dans le profil MCP `cad`. Exemples de plans pour une station, un atelier et une soute.

### Compatibilité

- Lecture des formats 1 à 51. La 0.18.0 lit les formats 1 à 12. Sauvegarder les projets avec leurs ressources `.assets` et leur éventuel fichier `.walk` avant migration.

## [0.18.0] - 2026-12-27

### Projets

- Plusieurs éditions valides donnaient un projet que MeshShade refusait ensuite d’ouvrir : quads coupés par une couture UV, dimensions sous un millimètre, noms accentués longs, emplacements de matériaux d’une cage de retopologie, UV1 sans UV0, niveaux de détail modifiés. Ces projets s’ouvrent, y compris ceux déjà enregistrés avec des quads coupés. Une position ou une échelle hors limites est refusée au moment de l’édition, avec un message clair.
- Deux projets de même nom avec des extensions différentes ne s’effacent plus leur fichier binaire sous `Nom.assets`.
- Un projet enregistré en JSON garde l’ombrage de ses coutures et de ses formes figées. Les images rendues correspondent à la vue.
- Une primitive sculptée garde ses sommets après la réouverture. Descendre puis remonter d’un niveau de sculpture ne floute plus les poids, les zones et les repères.
- Les images JPEG d’un projet suivent un « enregistrer sous » dans un autre dossier.

### Modélisation

- `mesh.boolean` accepte les faces presque confondues, les opérandes qui se recoupent et les longs enchaînements. Un calcul exact prend le relais quand la voie rapide échoue. Une coque de vaisseau en 31 opérations, refusée auparavant, passe sans décaler les pièces. `tolerance` règle la distance de contact.
- Les découpes en chaîne ne laissent plus de triangles en aiguille que l’arrondi retournait. 41 enchaînements aléatoires sur 60 finissaient avec des croisements. Il en reste 3 sur 180, microscopiques.
- Un refus de `mesh.boolean` nomme les deux objets et donne la position des bords ouverts.
- `mesh.bevel` réduit le rayon là où la place manque et l’indique dans `reduced`, ou refuse avec `clamp=false`. `protect_boxes` et `protect_zone` gardent des arêtes vives.
- `erode` ne crée plus d’éclats qui se croisent. `chips` règle leur profondeur.
- `mesh.unwrap` réunit les îlots voisins sans étirement. `seam_angle` règle la découpe.
- `mesh.analyze_topology` compte à part les triangles en double, retournés et repliés.
- `scene.check_contacts` accepte `moving` pour les pièces qui doivent garder du jeu : roues, trappes, tuyères.
- `mesh.blender_edit` : l’extrusion ne laisse plus les faces d’origine à l’intérieur du solide. Une nappe ouverte garde son orientation. Les triangles réduits à un point ne bloquent plus Blender.
- Les décalcomanies projetées prennent l’ombrage de la surface au lieu d’apparaître à facettes. Les coutures des câbles, des graphes et du modificateur de soudure restent lisses.
- `scene.check_contacts` trouve une pointe fine qui traverse une surface dense.
- `mesh.reconstruct_volume` n’écrit plus hors de sa grille pour certaines boîtes.
- Dans la vue, déplacer un sommet d’une couture entraîne ses copies pendant l’aperçu. Régler une cible de morphing ne crée qu’une étape d’annulation.

### Matériaux et cuisson

- Le relief suit le matériau. `material.shaderixel_import` lit `.sxmat.json` et `.sxdecal.json`, les décalcomanies aussi, avec la hauteur et le parallaxe. Un GLB garde le relief dans `extras.MeshShade.relief` et `shaderixel.exchange` le transmet.
- Nouvel outil `material.audit` : images absentes, relief oublié, textures sans UV, avec l’appel qui corrige.
- Les cuissons acceptent `channel=uv1`, `edge_radius` et `ao_distance`. Le résultat donne les distances utilisées.
- Cyveyl affiche les petits triangles et les lampes étendues comme le mode `path`. `tone=agx` relève les tons sombres.
- La caméra s’approche jusqu’à 5 mm.

### Import et export

- `unreal.prepare` accepte plusieurs matériaux, un UV1 existant et les couleurs de sommet, sans composant IA. `accept` admet les défauts voulus. Chaque niveau refusé dit pourquoi.
- Les couleurs de sommet d’un FBX écrit par Blender avec ses réglages par défaut étaient lues trop sombres ou trop claires sans avertissement. L’import le signale et `vertex_colors=srgb` les lit correctement.
- Les noms des couches UV et couleur suivent l’import, l’enregistrement et l’export BLEND et FBX. Un aller-retour FBX ne multiplie plus les sommets.
- `mesh.export` écrit les tangentes avec `tangents`.
- Une erreur de lecture ou d’écriture nomme le fichier et la raison.
- L’import d’un `.blend` place correctement les objets désactivés ou exclus, avec leurs modificateurs, et les laisse masqués.
- L’export OBJ ne remplace plus une image déjà présente dans le dossier.
- Un message de Windows avec accents ne ferme plus le CLI et le serveur MCP.

### Visage et photos

- `mesh.face.check` ne répond plus « bon » quand rien n’a été mesuré.
- `view.photo.solve` accepte les photos prises à plus de 50 m. Changer l’origine demande de recalculer les caméras.

### CLI, MCP et SDK

- `material.audit` rejoint les profils MCP `materials` et `production`. Dans le SDK Python, appelez `c.audit_materials()` pour obtenir le rapport sans modifier la scène.
- `describe` documente les 1351 paramètres, avec unité et valeur par défaut.
- Une valeur refusée renvoie la valeur reçue, l’intervalle ou la liste acceptée. Un paramètre inconnu propose le nom le plus proche.
- `meshshade-cli --version` donne la version. Les erreurs `NoMesh` et `SceneLimit` disent quoi corriger.

### Performances

- Sur 65 000 quads, une subdivision Catmull-Clark à deux niveaux passe d’environ 3,3 s à 0,5 s. La soudure est environ trois fois plus rapide, le lissage deux fois.
- L’export OBJ d’un million de sommets passe d’environ 3 s à 0,8 s.

## [0.17.0] - 2026-12-25

### MCP et SDK Python

- Le catalogue complet passe de 245 à 270 outils. Les profils `sculpt` et `animation` donnent accès aux zones, aux photos, aux contrôles du visage et aux aperçus sur le processeur. Le profil `animation` inclut aussi les nouvelles opérations de morphing. Le profil `production` propose `mesh.export_unreal_update` et `mesh.preview_image`.
- Le SDK Python couvre les 25 nouveaux outils, dont `zone_remove` et `photo_remove`. Supprimer une zone conserve le masque de sculpture. Retirer une photo du projet conserve le fichier image.

### Personnages

- Un masque de sculpture se garde comme zone nommée avec `mesh.zone.store`. Les zones se rechargent, se combinent, se copient entre deux maillages de même topologie et s’enregistrent dans le projet. `mesh.region.*` accepte `zone` à la place d’une boîte.
- `mesh.morph.extract_zone` prend une seule zone d’un autre visage, par exemple le nez. La peau autour de la zone cale le donneur. La forme, la taille et la position peuvent recevoir trois poids séparés. Les parties fermées comme les yeux restent rigides.
- `mesh.morph.freeze` fixe le visage composé dans le neutre et garde les expressions.
- `mesh.face.bake` fixe le visage composé et refait ses expressions. Chaque zone prend celles de son donneur, tournées, mises à l’échelle et dosées comme sa forme. Les paupières et les lèvres sont ensuite reposées et le résultat est contrôlé. Environ 35 s pour 75 expressions sur 1,9 million de sommets. **Freeze face** l’utilise quand le visage a des expressions.
- Dans **Sculpt**, **Zones** gère les zones et les affiche en couleur. **Face** choisit un donneur par zone, règle les poids et propose un visage au hasard.
- `mesh.morph.save` et `mesh.morph.load` échangent les cibles dans un fichier binaire. `mesh.morph.load` lit aussi les fichiers `.morph` du module ue27.
- `mesh.surface.save` peut joindre les cibles, les zones et le skinning au fichier MSF1 avec `blocks`.

### Photos de référence

- `view.photo.load`, `view.photo.mark` et `view.photo.solve` retrouvent la caméra d’une photo à partir de repères posés sur le modèle. L’erreur de chaque repère est donnée en millimètres. `identity` cherche en même temps les poids de cibles `FaceIdentity`.
- Dans la vue, une bande de vignettes montre les photos de l’objet. Un clic regarde par la caméra de la photo, superposée, en moitié-moitié, en clignotement ou en contour. Tourner la vue quitte la photo sans saut. Un repère à plus de 6 mm s’affiche en rouge.
- `mesh.photo.measure` mesure en millimètres l’écart entre les contours tracés avec `view.photo.contour` et le bord du modèle, avec son signe.
- `mesh.photo.fit_shape` cherche la déformation la plus lisse qui amène une zone sur les repères et les contours, puis affine les caméras. Le résultat est une cible `FaceIdentity` ou un nouveau maillage. Les zones verrouillées et le reste du modèle ne bougent pas. 5 s pour 3,9 millions de triangles.
- `view.photo.save` et `view.photo.open` échangent un fichier `meshshade.photo_views.v1`. Les photos s’enregistrent aussi dans le projet.
- `render.image` passe par la caméra de la photo affichée.
- `mesh.preview_image` dessine une image grise sur le processeur, sans Vulkan : 0,5 s pour 3,9 millions de triangles en 1100 × 1100.

### Contrôles

- `contact_tolerance_mm` accepte les croisements peu profonds et les signale. `allow_contact` accepte les contacts entre deux zones, par exemple les paupières. Sans ces paramètres, tout nouveau croisement reste refusé.
- Le rapport donne la profondeur des nouveaux croisements et les zones concernées.
- `mesh.verify_canonical` sépare les défauts présents dans la référence des défauts nouveaux. Une référence comparée à elle-même est valide. `strict=true` rétablit l’ancien verdict.
- `mesh.face.check` contrôle un visage qui parle : écart entre les paupières et le globe, œil fermé dans un clignement, lèvres au repos, faces repliées, taille des expressions et écart à la tête de départ. Chaque ligne répond « bon » ou « à revoir ». Une paupière enfoncée est signalée avec l’œil et la profondeur.
- `mesh.face.seat_lids` repose les paupières sur le globe au repos et dans chaque expression. Le bord revient à un écart normal, la doublure passe sous le globe et l’œil se ferme complètement. Une tête saine ne bouge presque pas.

### Unreal

- `mesh.export_unreal_update` écrit la forme et les expressions d’un personnage déjà présent dans Unreal. Les points gardent leur numéro. Les poids de peau, les matériaux et les cheveux ne sont pas touchés, et les os déplacés sont transmis à part.
- Le nouveau plugin **MeshShade Update** lit le personnage pour MeshShade, contrôle la mise à jour puis l’écrit sur place, avec ou sans fenêtre. Rien n’est écrit si un seul contrôle échoue. Il contient du C++ et se compile pour chaque version d’Unreal. `MeshShadeLive` reste sans C++.

### Performances

- Le contrôle des croisements ne relit que les triangles proches de l’édition. Sur une tête de 1,9 million de sommets, dix déformations locales passent d’environ 22 s à 0,5 s au plus après la première édition, avec les mêmes croisements trouvés.
- À partir de 16 Mio de données, `scene.save` écrit la géométrie, les cibles et les poids dans un fichier binaire sous `Nom.assets`.

### Compatibilité des projets

Les projets qui contiennent des zones, des photos ou un fichier binaire utilisent le format 12, illisible par la 0.16.0. Déplacer le dossier `Nom.assets` avec le projet. `binary=false` garde tout dans le JSON. Les formats 1 à 11 restent lisibles.

## [0.16.0] - 2026-12-22
<!-- cyinstaller: severity=recommended -->

### Personnages et CyDNA

- Les armatures acceptent jusqu’à 512 os et huit influences par sommet. Le transfert des poids et l’ajustement du squelette et des accessoires par interpolation RBF accompagnent les changements de proportions.
- Le contrôle du maillage de référence repère les inversions, les coutures UV rompues et les écarts de symétrie. Les cibles de déformation se sculptent séparément, se mélangent et s’exportent pour CyDNA en JSON ou en `.cydnapack`.

### Ajouts pour les clients IA et les scripts

- `render.sheet` réunit plusieurs vues cadrées dans une image. `render.sheet` et `render.image` peuvent renvoyer l’image directement au client MCP, sans fichier.
- Les outils de création et d’édition renvoient les dimensions, l’aire, le volume et les bords ouverts. `mesh.measure` complète ces mesures.
- `scene.batch` exécute une liste d’outils en une seule étape d’annulation et ne change rien en cas d’échec.
- `mesh.boolean` calcule des opérations booléennes exactes sans Blender. `mesh.revolve`, les groupes, la sélection de sommets par zone et les réglages `segments` et `rings` complètent la modélisation.
- `mesh.unwrap` et `mesh.export` créent des UV et écrivent GLB, OBJ, STL et PLY sans Blender. `scene.export_file` utilise cet export pour les objets statiques si Blender est absent.
- `scene.check_contacts` mesure les écarts, les pénétrations, les joints ouverts, les faces doublées et les pièces flottantes d’un assemblage, avec leur position. `support.set` relie une fixation à son support et `support.follow` la replace après une modification.
- `focus` dans `render.sheet` et `render.image` cadre un défaut et peint ses faces en rouge. `mesh.analyze_topology` donne la position et le matériau des défauts et nomme les contrôles non lancés.
- `uv.stretch` mesure l’étirement des textures par matériau. `material.clean_borders` redresse les frontières de matériaux en dents de scie.
- Les maillages acceptent quatre canaux UV, conservés à l’édition et dans les échanges GLB et FBX.
- `export_unreal_assembly` transmet la hauteur et le relief POM, et nomme les fichiers d’après les objets. Les textures ne sont plus copiées en double dans le paquet.
- `shaderixel.exchange` refuse un modèle incompatible avant de préparer le lot et explique la correction.
- `--tools` pour la CLI et `--mcp-tools` pour l’éditeur réduisent le catalogue annoncé. `tools.find` et `tools.invoke` donnent accès aux autres outils.

### Corrections

- Les projets utilisant une triangulation suivie d’un bake se rouvrent.
- Ctrl+S enregistre toujours le projet affiché, même si un client MCP en a ouvert un autre. Remplacer un travail non enregistré par MCP demande `discard_changes=true`.
- Un décalque vide ou une scène refusée par le GPU ne ferme plus l’éditeur. Des copies de récupération sont proposées après un arrêt imprévu.
- Les brosses, le déplacement, le lissage et l’édition de sommets n’ouvrent plus les arêtes vives. Le modificateur de lissage agit donc davantage sur les maillages à arêtes vives.
- La reconstruction volumétrique garde les volumes qui se chevauchent et signale les parties perdues.
- L’épaisseur des coques est exacte, les coudes des balayages gardent leur section, le miroir et la subdivision conservent normales, couleurs, UV et quads.
- Les sphères et les nœuds ont une couture UV correcte. Les anciens fichiers se rouvrent.
- Les échanges FBX et OBJ conservent textures et peinture. L’import GLB n’ajoute plus d’Icosphere. Blender est détecté dans les bibliothèques Steam et dans les chemins accentués.
- Les cartes de normales restent visibles de près et les faces arrière sont éclairées correctement.
- La grille du sol ne cache plus la géométrie située sous le niveau zéro dans les vues cadrées.
- `meshshade-cli` et l’éditeur retrouvent leurs ressources lorsqu’ils sont lancés depuis le PATH sous Windows.

### Performances

- Les rendus PNG de grande taille, la peinture sur grandes toiles, la sculpture et la sélection sur maillages denses sont nettement plus rapides.
- L’éditeur se met en veille quand rien ne change et reste utilisable pendant une opération longue lancée par un client.
- Blender reste prêt entre deux opérations (`MESHSHADE_WARM_BLENDER=0` pour désactiver). Les instances liées partagent leur maillage dans les fichiers exportés.

### Compatibilité des projets

Conserver une copie pour la 0.15.0, qui lit les formats 1 à 9. Les cibles de déformation, les armatures de plus de 128 os ou les liaisons à huit influences nécessitent au moins le format 10. Les groupes, les supports, plus de deux canaux UV et certaines primitives avec des réglages de résolution ou de couture utilisent le format 11.

## [0.15.0] - 2026-12-16
<!-- cyinstaller: severity=recommended -->

- Le panneau AI Reconstruction installe séparément les composants de géométrie, de segmentation, Qwen3-VL 8B et LocalMesh avec TRELLIS.2. Les modèles et environnements IA sont téléchargés à la demande.
- La sculpture sur copie protège les zones choisies, conserve le relief et produit des variantes. L’ajustement à partir d’une image reste expérimental et conserve les triangles existants.
- La comparaison sur sept vues mesure les écarts de silhouette. Les contrôles d’épaisseur, de topologie et d’UV complètent la reprojection adaptative et son masque de contrôle.
- L’éditeur de graphes rejoue les opérations de scène et réutilise les fichiers vérifiés. Les étapes compatibles peuvent être distribuées selon la mémoire disponible sur les machines configurées.
- La préparation Unreal produit des LOD, un second canal UV et des collisions tenant compte du passage protégé. Les échanges avec Shaderixel conservent les applications séparées.

## [0.14.0] - 2026-12-15
<!-- cyinstaller: severity=recommended -->

- Les instances liées partagent la géométrie et les prises de leur source. Chaque placement conserve ses transformations et ses matériaux. Le SDK permet de vérifier les connexions et de prévisualiser une mise à jour de la source.
- MeshShade génère des LOD en protégeant les bords ouverts, les coutures UV et les limites de matériaux. Le viewport Vulkan en mode raster sélectionne le niveau par distance et regroupe les instances compatibles. Le lancer de rayons conserve le détail maximal.
- La reconstruction volumétrique crée un nouveau maillage à partir de voxels. La précision des unions, différences et intersections dépend de la résolution choisie.
- Les outils de topologie repèrent les défauts de géométrie et les chevauchements UV. La correction de l’orientation et le transfert des attributs proposent un aperçu avant application. Le bake high poly vers low poly peut aussi transférer les matériaux et signaler les zones manquées.
- Les échanges glTF et GLB préservent les textures PBR, les UV secondaires et les couleurs de sommets. L’export Unreal regroupe les instances dans un Blueprint ISM ou HISM avec LOD, matériaux et collisions UCX. Le SDK synchronise la couleur, la rugosité et le métal avec un calque de remplissage Shaderixel Paint 3D.

## [0.13.0] - 2026-12-14
<!-- cyinstaller: severity=recommended -->

- Cyveyl 2.4 rejoint le viewport avec un aperçu ReSTIR progressif, les décalques projetés, les mesh decals et les matériaux Shaderixel. Le rendu hors ligne est aussi disponible. Cyveyl requiert un GPU compatible avec les requêtes de rayons Vulkan.
- La limite d’un million de triangles par objet est levée. La capacité dépend de la mémoire, des tampons Vulkan et des indices sur 32 bits.
- Le transfert high poly vers low poly produit six cartes, dont la normale tangente, la courbure, l’occlusion ambiante et la hauteur. Le relief POM se règle par emplacement de matériau.
- Le bevel natif arrondit les arêtes convexes d’un volume fermé par sélection ou seuil d’angle. Il prend en charge les raccords sphériques et les cadres creux. Les profils et les maillages importés peuvent conserver leurs normales personnalisées.
- Les prises modulaires typées alignent les pièces selon leur polarité, leur orientation et le jeu demandé. Les commandes de modélisation, de transfert et d’assemblage sont accessibles dans le SDK Python et par MCP.

## [0.12.1] - 2026-12-13
<!-- cyinstaller: severity=recommended -->

- Le rendu par lancer de rayons accepte des scènes de plusieurs millions de triangles, jusqu’à un million par objet, selon la mémoire et les limites Vulkan.
- Les objets peuvent recevoir plusieurs matériaux par sélection de faces. Les textures importées conservent leur résolution dans un atlas dynamique.
- Le rendu PBR utilise une réflexion GGX. MeshShade calcule les masques de courbure et suit les modifications des fichiers Patina de Shaderixel. Le plugin MeshShade Live synchronise les instances de matériaux dans Unreal.
- L’extrusion de profils, le balayage, les tubes, le loft et la sélection de faces par critères sont disponibles dans le SDK Python.
- Les décalques projetés et les mesh decals s’exportent vers GLB et Unreal. Dans Unreal, exécuter le script fourni pour les importer.

## [0.11.0] - 2026-11-28
<!-- cyinstaller: severity=recommended -->

- Installateurs Windows x64 et Linux x64 (.run et .deb), plus archives portables autonomes avec leur propre moteur CyInstaller.
- Mise à jour en mode GitHub avec HTTPS et vérification SHA-256. Les installations Windows 0.10.1 signées nécessitent une réinstallation hors ligne en conservant leurs données.
- CyUI 1.3.0 et catalogue CyModelHub dans l’assistant de conception. Les modèles texte GGUF compatibles sont lus depuis leur chemin partagé par llama.cpp.
- Préférences et projets portables préservés par copie. L’éditeur rouvre le projet enregistré après une relance de mise à jour.

## [0.10.1] - 2026-11-26
<!-- cyinstaller: severity=recommended -->

- Premier setup Windows x64 géré par CyInstaller. Le menu **File → Check for updates…** ouvre la recherche de mises à jour.
- Découverte MCP avec CyMCPSDK 0.7.5. Le profil Free permet de piloter l’éditeur localement sans jeton.
- Manuel CyDoc hors ligne en anglais et en français, accessible via **File → Documentation** ou **F1**.

## [0.10.0]

- Paquet portable avec les outils de modélisation, de retopologie, de CAO et de rendu Vulkan.
