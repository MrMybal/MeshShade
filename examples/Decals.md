# Décalques MeshShade et profils Shaderixel

MeshShade 0.18.0 lit un PNG RGBA, un préréglage `MeshShade.Decal.1` ou un profil Shaderixel `.sxdecal.json` ou `.sxmat.json`. Pour projeter un motif avec son relief, passez le chemin du profil à `decal.project` et gardez les images à côté du JSON.

## Un matériau par fichier

Exporter par exemple `Badge.decal.json` et les PNG côte à côte. Le seul champ de texture obligatoire est `base_color`. Le masque est son alpha droit, sans prémultiplication. L’opacité finale vaut alpha × opacity. Les valeurs 0 et 1 correspondent à transparent et opaque.

```json
{
  "format": "MeshShade.Decal.1",
  "opacity": 0.92,
  "maps": {
    "base_color": "Badge_RGBA.png",
    "normal": "Badge_N.png",
    "directx_normal": true,
    "orm": "Badge_ORM.png",
    "emissive": "Badge_E.png",
    "height": "Badge_H.png"
  },
  "parallax": { "depth": 0.02, "min_steps": 8, "max_steps": 32 }
}
```

| Clé | Interprétation |
| --- | --- |
| `base_color` | RGB sRGB et alpha linéaire non prémultiplié |
| `normal` | Normale tangentielle linéaire. +Y par défaut, −Y avec `directx_normal: true` |
| `orm` | R occlusion, G rugosité, B métal. Données linéaires |
| `emissive` | RGB sRGB |
| `height` | Hauteur linéaire dans le canal rouge, du noir au fond au blanc en surface |
| `parallax` | Avec `maps.height`, profondeur en unités UV et nombre minimal et maximal de pas. Une profondeur nulle désactive le relief |
| `opacity` | Nombre de 0 à 1. Par défaut 1 |

Aucun code ne s’exécute à la lecture. Les chemins relatifs partent du dossier du JSON. Omettre les clés inutilisées. Dans un graphe Shaderixel, publier une sortie RGBA aplatie et les cartes PBR optionnelles. Les UV des bords peuvent se répéter dans le rendu MeshShade. Laisser une petite marge transparente pour les motifs isolés.

`decal.project` et `decal.mesh` acceptent un `path` PNG ou JSON, ou un dictionnaire `maps` directement. `decal.set` permet de recharger un jeu de cartes. `decal.export_preset` écrit un JSON référençant les images. Il ne recopie pas les PNG. La synchronisation SXL des revêtements Patina ne surveille pas ces fichiers.

## Placement et export

`scene.export_decals` génère un manifeste **MeshShade.Decals.1** de décalques visibles. Avec `package=true`, passer le chemin d’un dossier vide. Les images y sont copiées une seule fois par chemin source. Les options `glb` et `unreal` contrôlent les fichiers supplémentaires. L’export depuis l’interface active les deux. Sans `package`, donner un nom de fichier JSON. Les images restent référencées par chemin.

- Coordonnées en mètres, monde droit avec Z vers le haut. `position` est le centre du projecteur ou la translation de l’objet. Les angles XYZ sont en degrés. `axis_u`, `axis_v` et `normal` donnent directement la base orthonormée en espace monde.
- `mode=projected` utilise `dimensions` en largeur, hauteur, profondeur totales. Projection le long de −normal. L’image se lit vers +U et +V, UV (0,0) en bas à gauche. MeshShade limite la projection à `target` et aux triangles dont la normale forme un angle inférieur à `angle`. `offset` décale la surface découpée en mètres. Le volume reste fixe dans le monde lorsque le récepteur se déplace. Supprimer le récepteur supprime les projections liées. Les figer auparavant pour les conserver.
- `mode=mesh` contient un maillage UV. Rotation et échelle sont déjà incorporées dans `mesh.positions`. Ajouter uniquement `position`. Dans le paquet Unreal, le FBX d’un objet contient toutes ses répétitions en coordonnées monde. L’importer une seule fois à l’origine.
- `order` trie les calques en raster et dans Unreal. En lancer de rayons, l’intersection la plus proche prime. Décaler deux marquages superposés pour les départager. Les décalques ne projettent pas d’ombre.
- Le GLB embarque les deux décalques comme géométrie UV statique avec alpha BLEND. Un moteur qui conserve seulement le GLB ne dispose pas d’un projecteur dynamique. Le manifeste permet de le reconstruire. Ne pas importer à la fois les décalques du GLB et ceux du manifeste sur le même support.

## Unreal Engine 5.5

Activer Python Editor Script Plugin et Editor Scripting Utilities. Charger séparément le support au bon emplacement. Exécuter le fichier `unreal_decals.py` livré dans le paquet depuis Unreal Editor. Vérifier les acteurs puis enregistrer le niveau. Un nouvel import du paquet identique ignore les acteurs déjà marqués. Un paquet modifié crée une nouvelle série d’acteurs et de ressources. Il ne remplace pas l’ancienne série.

Le projecteur utilise un DecalActor. Le maillage UV utilise un StaticMeshActor avec matériau Deferred Decal et Nanite désactivé sur le décalque. Le récepteur peut utiliser Nanite. Unreal utilise ses propres règles de réception dans le volume. Il ne reproduit pas le filtre par objet et l’angle de MeshShade. Utiliser **Freeze to mesh decal** pour conserver précisément la découpe. Le parent Unreal lit la rugosité et le métal de l’ORM. Son canal d’occlusion n’est pas appliqué. Le rendu peut varier selon le mode de décalque du moteur, son éclairage et les canaux acceptés par le récepteur.
