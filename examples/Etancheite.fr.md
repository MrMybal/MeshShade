# Confluence · Contrôle et correction de la coque

**MeshShade · Lot 18**  |  [Intersection](Recette/Intersection.png)  |  [Bord protégé](Recette/BordProtege.png)  |  [Recette](Recette/etancheite.json)

Extraire le dossier complet sur Windows avec un pilote Vulkan. La visite et l’édition fonctionnent sans Python. Garder ensemble le fichier de projet, le fichier `.walk` et le dossier `.assets` de chaque copie.

| Lanceur | Contenu |
| --- | --- |
| **Open-Visite.cmd** | Géométrie du lot 17, contrôle activé dans le projet de version 23 |
| **Open-Variante.cmd** | Copie corrigée du fond, de trois ossatures et d’un élément de contrôle du noyau |

## Examiner la coque

1. Appuyer sur **F8**, choisir **Coque**, chercher `0428` puis sélectionner **hull.0428 / Proue niveau 01**.
2. Ouvrir **Étanchéité et intersections**. Filtrer par type, parcourir les résultats avec les flèches ou saisir leur numéro et valider avec **Entrée**. Cliquer sur une face passe au résultat suivant qui la concerne dans le filtre actif.
3. Choisir **Cadrer le défaut**. Le rouge et l’or indiquent les faces en cause. Le turquoise marque les ouvertures protégées. Faire glisser avec le bouton droit pour tourner ou le bouton central pour décaler la vue. La molette zoome.
4. Utiliser **Voir dans Topologie** pour intervenir sur les faces ou **Aperçu et profils** pour voir les découpes et la déformation finale. **F8** revient à la visite. **Annuler** et **Rétablir** parcourent les opérations. **Ctrl+S** enregistre dans la copie ouverte.

![Deux triangles d’essai qui se traversent sur le module 0143](Recette/Intersection.png)

### Essayer une fermeture et protéger un passage

Sur une copie du projet principal, sélectionner `hull.0143` avec **F8**. Dans **Modifier la topologie**, choisir **Faces**, saisir **0** dans le champ **Face**, valider et cliquer sur **Supprimer la face**. Revenir à **Étanchéité et intersections**. La face manquante et la boucle de trois arêtes décrivent le même trou.

- **Garder ouvert** protège le contour et empêche son rebouchage. La protection est enregistrée et suit une subdivision du bord. **Libérer le bord** permet une fermeture ultérieure.
- **Restaurer la face** reprend les trois sommets et la pièce d’origine. Le triangle reçoit un nouvel identifiant. Le module 0143 retrouve alors ses 120 faces, sans bord libre ni intersection.
- **Fermer la boucle** triangule un contour simple de 3 à 256 points, plan à 1 mm près. Pour essayer une boucle à quatre points, partir du module intact et supprimer l’arête entre les points 13 et 25. Une fermeture qui traverse une autre surface ou recouvre un bord protégé est refusée. La restauration exacte d’un triangle d’origine peut rétablir les contacts d’origine.
- Les baies déclarées dans les paramètres de la coque sont redécoupées après réparation. Pour un passage dessiné en supprimant des faces, marquer volontairement le contour à conserver. **Topologie initiale** réinitialise aussi les protections du module.

[Contour protégé](Recette/BordProtege.png) · [Face restaurée](Recette/FaceRestauree.png) · [Boucle refermée](Recette/BoucleFermee.png)

### Corriger les intersections

**Atténuer la sculpture locale** réduit par huitièmes les déplacements des sommets concernés, en excluant les points protégés. La première solution qui retire le conflit sans ajouter de nouvelle paire dans le maillage local est retenue. Les déplacements sans rapport restent en place.

Pour une face superposée, dégénérée ou excédentaire, **Retirer** supprime le triangle indiqué et peut créer un bord libre. Vérifier ce bord avant d’enregistrer. **Inverser** corrige une orientation si le nombre d’erreurs diminue. Pour un bord ramifié ou un sommet pincé, examiner manuellement le raccord dans **Topologie**. Les intersections entre pièces distinctes peuvent correspondre aux assemblages de renforts, de panneaux et de vitrages.

### Vérifier le passage piéton

Sélectionner une destination avec **M**, modifier la coque, puis revenir à la visite avec **F8**. **Espace** lance la marche guidée. Les planchers restent pilotés par **F7** et les altitudes par **F6**. Une correction actualise les surfaces concernées, les collisions et le guidage.

Dans [l’essai du Belvédère](Recette/etancheite.json), deux triangles ajoutés se croisent sur le passage. Le retrait de la face 2822 libère le trajet de 322,5 m et modifie 30 cellules de collision. Annuler rebloque le passage. Rétablir le libère. Un autre essai vérifie une baie de 2,40 × 2,70 m après restauration du vitrage, déplacement du plancher de 10 m et fermeture de la baie.

## État des deux projets

Le contrôle local étudie les triangles et la sculpture avant courbes et découpes. Les bords sans face voisine incluent les contours de surfaces volontairement ouvertes. Une paire de triangles signale une traversée ou un recouvrement coplanaire de surface positive. Un simple contact tangent, une arête commune ou un point commun ne suffisent pas. Une même zone peut produire de nombreuses paires.

| Mesure locale sur 627 modules | Projet principal | Variante |
| --- | ---: | ---: |
| Arêtes de bord | 26 934 | 26 934 |
| Paires en intersection dans une même composante | 14 364 | 14 299 |
| Arêtes portant plus de deux faces | 12 057 | 12 013 |
| Sommets pincés | 650 | 597 |
| Modules fermés et orientés sans intersection locale | 93 | 93 |

La variante retire les deux triangles de 65 paires exactement superposées, de sens opposés, sur les modules 0100, 0110, 0111, 0112 et 0133. Les arêtes de bord des cinq modules sont identiques avant et après correction. Aucune cellule de collision ne change. Les deux projets conservent 21 niveaux, 16 ascenseurs, 231 destinations et 330 liaisons testées.

**L’étanchéité de l’ensemble reste à vérifier.** Les raccords ouverts du modèle de départ sont conservés tant que leur usage est incertain. Le contrôle final de la visite compte aussi les paires entre éléments distincts, après profils et baies, ainsi que les contacts entre modules. Il ne reconstitue pas un volume unique. Le panneau local permet de corriger les faces de référence. Un conflit présent uniquement après déformation se traite dans les profils ou le positionnement des pièces.

[Inventaire par module](Recette/inventaire.json) · [Faces retirées et mesures](Recette/corrections.json) · [Géométrie de la visite](Recette/coque_visite.json) · [Géométrie corrigée](Recette/coque_corrigee.json) · [Réseau corrigé](Recette/reseau_corrige.json)

## Reproduire les contrôles

Depuis le dossier extrait, les deux premières commandes produisent les contrôles sur le projet enregistré. Les deux suivantes demandent Python et s’appliquent aux copies livrées avant toute nouvelle édition.

```powershell
.\MeshShade.exe --check-hull Projet\Confluence.walk coque.json
.\MeshShade.exe --check-visit Variante\Confluence.walk reseau.json
python -B tests/visit_integrity.py MeshShade.exe Projet/Confluence.meshshade Essais/Etancheite
python -B tests/visit_topology.py MeshShade.exe Projet/Confluence.meshshade Essais/Topologie
```

La recette du lot 18 comporte 9 scénarios et 25 comparaisons avec une reconstruction complète. Elle vérifie les commandes, la sauvegarde, les protections, les trajets, la variante et le rejet de modifications invalides ou périmées.

Pour reprendre un projet personnalisé du lot 17, utiliser `python -B examples/build_integrity.py Ancien/Confluence.meshshade Nouveau/Confluence.meshshade` avec une destination vierge. L’outil conserve les modifications et active le contrôle sur la nouvelle copie.

Dans l’API, `walk.integrity` sans identifiant inventorie les modules. Avec `id`, il renvoie le bilan et la liste des cas, paginée par `start` et `limit`. Utiliser le champ `issue` du résultat et sa `revision` dans `walk.wall`, puis relire la liste après correction. Les indices d’API partent de zéro. Les actions disponibles sont `protect`, `release`, `seal`, `relax`, `reverse` et `discard`. Les deux dernières demandent le numéro `face`. Exemple sur le module 0143 juste après la suppression de sa face 0 et la lecture du diagnostic dans `scan` avec le client Python.

```python
client.invoke("walk.wall", expected_revision=scan["revision"], changes=[
    {"id": "hull.0143", "repair": {"action": "protect", "issue": scan["issues"][0]["issue"]}}
])
```

[Topologie](Recette/topologie.json) · [Catalogue](Recette/catalogue_topologie.json) · [Sculpture](Recette/sculpture.json) · [Profils](Recette/profils.json) · [Parois](Recette/parois.json) · [Contours](Recette/contours.json) · [Niveaux](Recette/niveaux.json) · [Aménagement](Recette/amenagement.json) · [Synchronisation](Recette/synchronisation.json) · [Visite](Recette/controle.json)
