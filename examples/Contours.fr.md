# Confluence · Contours et emprises des planchers

**MeshShade · Lot 13**  |  [Les trois bras](Recette/TroisBras.png)  |  [Édition du contour](Recette/Contours.png)  |  [Visite après découpe](Recette/VideProtege.png)  |  [Rapport des essais](Recette/contours.json)

Extraire le dossier complet sur Windows et lancer **Open-Visite.cmd** avec un pilote Vulkan. Le projet s’ouvre rue des comptoirs. Les 21 niveaux et les 16 gaines sont dans leur état initial. Les essais ci-dessous se font sur la copie fournie. **Ctrl+Z** annule chaque opération et **Ctrl+Maj+Z** la rétablit.

## Observer un changement de trajet

1. Au départ, conserver l’orientation du regard. Avec **M**, chercher `cafe`, choisir **Café du quai** et valider avec **Entrée**. La marche prévue est de 94,46 m.
2. Appuyer sur **F7**, puis sur **Vide devant moi**. La découpe de 6 × 4 m est centrée au point (220, 0). Le nouveau trajet de 95,99 m contourne ses garde-corps. La zone sombre indique l’absence de plancher.
3. Faire glisser le sommet inférieur gauche de (217, −2) à (220, −2) et relâcher. Pour une saisie exacte, sélectionner le sommet, entrer 220 dans son champ **X** et valider avec **Entrée**. Le vide occupe maintenant 18 m². Le trajet passe à 95,49 m.
4. Appuyer sur **F7** pour revenir à la vue à hauteur humaine. **Espace** lance la marche guidée. **Début** ramène au départ.
5. Pour retrouver les contours initiaux du niveau, rouvrir **F7**, choisir **Origine**, puis revenir à la visite. **Ctrl+S** enregistre le projet dans son état courant.

![L’ouverture modifiée et le détour en orange vers le Café du quai.](Recette/Contours.png)

## Modifier les planchers d’origine

Ouvrir **F7** depuis la visite ou l’éditeur. On peut aussi passer par **F6 → Niveaux → Modifier les contours**. Choisir le pont puis le contour. **Tout le niveau** montre notamment les trois bras au niveau 0. **Cadrer le contour** isole la sélection à l’écran. La molette zoome autour du curseur et le glissement avec le bouton droit déplace la vue. La grille est en mètres, X vers la droite et Y vers le haut.

| Action | Utilisation |
| --- | --- |
| Déplacer un contour | Modifier **X min** et **Y min**. La forme est conservée. Les autres contours du même niveau restent à leur place. |
| Redimensionner | Modifier **Largeur** et **Profondeur**. L’angle inférieur gauche de la boîte englobante reste fixe. |
| Modifier un sommet | Cliquer sur un point ou utiliser les flèches. Glisser sur un pas de 25 cm ou saisir des coordonnées et valider avec **Entrée**. Un glissement entier donne une seule opération dans l’historique. |
| Affiner un bord | **Insérer après** ajoute un sommet au milieu du segment suivant. Déplacer ce point pour créer un décroché. **Retirer le sommet** relie ses deux voisins. |
| Tracer une forme | Cliquer sur **Tracer un contour**, poser au moins trois sommets et choisir **Fermer le tracé**. Le dernier côté est automatique. **Échap** abandonne le tracé en cours. |
| Percer ou ajouter | Une boucle entièrement dans le plancher crée un vide. Une boucle extérieure disjointe crée une dalle. Une troisième boucle dans un vide crée un îlot. Pour prolonger une dalle en continuité, déplacer ses sommets. |
| Revenir en arrière | **Supprimer le contour** efface la boucle sélectionnée. **Origine** rétablit tous les contours du niveau sélectionné en conservant son altitude et son nom. |

Les surfaces ajoutées ou retirées sont mesurées par rapport au plan initial. Les boucles ne doivent ni se croiser ni se toucher. Le projet accepte au plus 192 boucles par niveau, 3 à 512 sommets par boucle, 2 048 sommets par niveau, 5 cm au minimum par arête et 0,25 m² au minimum par boucle. Une modification invalide laisse le projet à sa dernière révision valide.

## Lire la desserte et les collisions

Le turquoise clair indique le sol praticable de la grille de 25 cm. Les points représentent les destinations, les carrés les paliers, le cercle blanc le visiteur et le chemin orange l’étape piétonne en cours. Un palier indisponible apparaît en orange. La case **Afficher les passages libres** masque ou réaffiche la grille calculée.

La validation d’un tracé recalcule les ajouts et retraits de surface, les protections de rive, les ouvertures de gaine et l’accès aux paliers. Le contrôle des obstacles conserve le mobilier, les parois et les objets de modélisation. Si la position du visiteur perd son sol, la visite cherche un point libre à proximité, puis le départ. Une destination dont le sol disparaît reste sélectionnée et le guidage signale l’interruption.

Pour observer une correspondance, chercher **Eau potable** depuis le départ. Sur le niveau 0, tracer un vide autour d’**Accueil** englobant le carré de (185, −14) à (195, −4). Le trajet rejoint **Forum**. L’arrêt inférieur à −25 m reste disponible. Annuler la découpe rétablit l’accès par Accueil si l’ascenseur est en service. Les fermetures décidées dans **F6** restent distinctes des arrêts isolés par manque de sol.

![Les trois bras du niveau 0 disposent de contours indépendants.](Recette/TroisBras.png)

## Portée et fichiers

Les 508 contours et 5 125 sommets de référence sont déduits des faces horizontales de la maquette et des composants de construction du lot 12. L’extraction échantillonne à 12,5 cm, ferme les petits joints, simplifie les lignes et écarte les micro-surfaces inférieures à 2 m². Ces contours constituent une approximation éditable. Le volume et les matériaux d’origine sont conservés dans les zones inchangées. Les emprises de gaine sont traitées séparément des trous dessinés à la main.

**F7** s’applique aux 21 planchers du plan initial. **F6** conserve les réglages des niveaux rectangulaires ajoutés et des gaines. **F5** déplace le mobilier et les ensembles intérieurs. **F4** commande les portes de fret et **F9** bascule entre visite et éditeur. Une modification d’emprise ne déplace ni la coque ni le mobilier. Une extension au-delà d’une paroi peut donc demeurer inaccessible.

Le format de projet 18 enregistre les contours en mètres dans `walk_layout.building`. Les changements s’appliquent à la visite liée au projet ouvert dans la même instance. Le GLB de référence et les exports de fabrication restent inchangés. Conserver ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.assets` et `Projet/Confluence.walk`. La bibliothèque de visite et les ressources binaires restent identiques à celles du lot 12.

## Opération groupée via le SDK

Avec un client connecté à l’instance active, lire les boucles du niveau, ajouter la découpe puis renvoyer **toute la liste** pour conserver les autres bras. L’exemple part du plan initial. Les coordonnées sont absolues dans le repère du projet. Le premier point ne doit pas être répété à la fin.

```python
model = client.invoke("walk.structure")
rings = model["items"]["deck.14"]["contours"]
opening = [[217, -2], [223, -2], [223, 2], [217, 2]]
client.invoke("walk.build", expected_revision=model["revision"], changes=[
    {"id": "deck.14", "contours": rings + [opening]}
])
```

On peut modifier simultanément le tracé et la desserte dans la même transaction. Pour rétablir les seuls contours, relire la révision et utiliser `model["source"]["deck.14"]["contours"]` comme nouvelle liste.

## Contrôles reproductibles

| Configuration | Niveaux | Gaines | Destinations visitées | Trajets orientés entre arrêts |
| --- | ---: | ---: | ---: | ---: |
| État initial | 21 | 16 | 231 | 330 |
| Découpe et proue prolongée de 10 m | 21 | 16 | 231 | 330 |
| Palier Accueil isolé au niveau 0 | 21 | 16 | 231 | 322 |
| Transit et Vigie redimensionnés | 21 | 16 | 231 | 330 |
| Emprise retouchée et desserte du Jardin | 22 | 17 | 232 | 332 |

L’aller et le retour sont comptés séparément. Chaque destination fait aussi l’objet d’un essai de collision. Les sondes vérifient le maillage indépendamment de la grille, en excluant les cabines. Les essais d’enregistrement utilisent des copies temporaires.

Depuis le dossier extrait, sous Windows avec Python 3.10 ou plus récent, lancer les suites sur le projet initial intact.

```powershell
python -B tests/visit_contours.py MeshShade.exe Projet/Confluence.meshshade Essais/Contours
python -B tests/visit_levels.py MeshShade.exe Projet/Confluence.meshshade Essais/Niveaux
python -B tests/visit_layout.py MeshShade.exe Projet/Confluence.meshshade Essais/Amenagement
python -B tests/visit_sync.py MeshShade.exe Projet/Confluence.meshshade Essais/Quais
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Essais/Navigation
```

Consulter les rapports [Contours](Recette/contours.json), [Niveaux](Recette/niveaux.json), [Aménagement](Recette/amenagement.json), [Synchronisation](Recette/synchronisation.json) et [Visite](Recette/controle.json). Pour préparer une autre copie depuis la référence intacte du lot 12, `examples/build_contours.py` accepte le projet source et un chemin de destination du même nom dans un dossier neuf. Cette préparation nécessite NumPy et OpenCV. La visite et l’édition courantes fonctionnent sans Python.
