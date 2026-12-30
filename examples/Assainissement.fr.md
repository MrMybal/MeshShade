# Confluence · Coque assainie

**MeshShade · Lot 19**  |  [Assemblage inspecté](Recette/Assemblage.png)  |  [Passages](Recette/ouvertures.json)  |  [Recette](Recette/assainissement.json)

Extraire le dossier complet sur Windows et lancer **Open-Visite.cmd** avec un pilote Vulkan. La visite et l’édition fonctionnent sans Python. Garder ensemble `Confluence.meshshade`, `Confluence.walk` et le dossier `Confluence.assets`. Le projet initial du lot 18 reste disponible séparément.

## Comprendre le contrôle

Les 627 modules contiennent 50 111 corps fermés et orientés. Un corps peut être un caisson, une barre, une tôle ou un vitrage. Les fixations, emboîtements et recouvrements entre corps ont été classés d’après les opérations de construction du Plan 3D 08. Cette interprétation conserve les assemblages du modèle. La station comporte toujours des passages ouverts et des pièces qui se pénètrent. Le contrôle porte sur l’intégrité géométrique de chaque corps. Il ne certifie ni un volume unique, ni la tenue en pression.

| Mesure locale | Lot 18 initial | Lot 19 |
| --- | ---: | ---: |
| Modules | 627 | 627 |
| Triangles placés | 820 552 | 908 480 |
| Arêtes de bord | 26 934 | 0 |
| Arêtes à plus de deux faces | 12 057 | 0 |
| Sommets pincés | 650 | 0 |
| Orientations incohérentes | 211 | 0 |
| Triangles dégénérés | 147 | 0 |
| Paires qui se croisent dans une même composante | 14 364 | 0 |

La séparation des pièces auparavant soudées par simple coïncidence de sommets explique une partie de la baisse des auto-intersections. Les 14 364 paires initiales ne représentent donc pas autant de réparations individuelles.

- **Surfaces corrigées**. Les deux peaux de 60 plaques courbes ont désormais des diagonales correspondantes. Les coins de six panneaux repliés ont été remis en ordre. La reprise des portiques conserve la découpe des hangars. Les arêtes en T issues des découpes ont été subdivisées et les fragments dégénérés retirés. Aux jonctions du noyau, une surface commune conserve l’appui piéton.
- **Épaisseurs de modélisation**. Les 5 149 surfaces minces ont reçu un dos et des retours sur leur propre périmètre. L’épaisseur choisie est de 2 mm, ramenée à 0,5 mm pour les marquages du pont central afin de dégager les incrustations. Ce sont des choix de maquette. Les montants longent les ouvertures.
- **Raccords**. Le contrôle conserve 1 632 670 paires de triangles en contact entre corps à l’intérieur des modules et 619 096 entre modules. Les 2 019 couples de modules comprennent 1 980 relations du projet initial et 39 raccords dus aux retours et aux ajustements. Ces derniers concernent les bras, les encadrements, la rotonde, les portiques et la tour. Le registre permet de les examiner séparément.

Le champ historique `watertight` exige aussi l’absence de tout contact entre pièces. Il est vrai pour 93 modules. Le champ `assembly_closed` vérifie la fermeture des corps avec leurs raccords de référence et vaut vrai pour les 627 modules livrés. Les rubriques `issues` incluent les contacts enregistrés. `defects` compte les résultats hors assemblages. Les contrôles de fermeture et d’intersection ne se substituent pas à une validation mécanique.

## Inspecter et modifier

1. Appuyer sur **F8**, choisir **Coque**, chercher `0428` et sélectionner **Proue niveau 01**. Ouvrir **Étanchéité et intersections**.
2. Choisir **Assemblages de référence** puis **Cadrer le défaut**. Le bleu et le turquoise montrent les deux pièces et leurs identifiants. Les commandes de réparation ne suppriment pas ces contacts. Une intervention volontaire reste possible dans **Voir dans Topologie**.
3. Pour reproduire une fuite, choisir le module `0143` sur une copie, ouvrir **Modifier la topologie**, puis **Faces**, saisir **0** et sélectionner **Supprimer la face**. Revenir au contrôle. **Garder ouvert** protège le contour, **Libérer le bord** permet de le modifier et **Restaurer la face** referme le trou.
4. Les baies paramétrées sont redécoupées après réparation. Choisir une destination avec **M**, modifier la coque, puis appuyer sur **F8** pour revenir à la visite. **Espace** lance la marche guidée. **Ctrl+S** enregistre les corrections et les protections.

![Inspection des corps assemblés de la proue](Recette/Assemblage.png)

Un déplacement de sommet ou une face ajoutée ne reprend pas automatiquement l’autorisation des contacts locaux d’origine. Le contrôle en visite est prudent. Il remet les contacts du module modifié à vérifier et réexamine les liaisons entre modules. Après modification des planchers, le contrôle global suspend la reconnaissance automatique des raccords. Le [test avec défaut volontaire](Recette/controle_negatif.json) signale le croisement injecté et 112 contacts externes à revoir sur une copie.

## Vérifications et réutilisation

La grille des supports et des obstacles de coque a été recalculée sur les 21 niveaux. Les 416 490 échantillons des 18 zones de passage sont libres d’obstacles de coque, avant et après intervention. Ces échantillons couvrent les galeries, les passerelles, les halls, les portiques, le transit et le fret. Le contrôle de la visite vérifie 231 destinations, 330 liaisons et 16 ascenseurs. Le trajet guidé vers la Vigie arrive à +85,5 m après trois montées ou descentes en ascenseur.

La recette d’édition compare 20 états à une reconstruction complète. Elle vérifie notamment la protection après réouverture, l’annulation, la restauration d’une baie et un déplacement de plancher de 10 m. Le retrait du triangle bloquant le Belvédère actualise 30 cellules de collision et rétablit le trajet de 322,5 m.

```powershell
.\MeshShade.exe --check-hull Projet\Confluence.walk coque.json
.\MeshShade.exe --check-visit Projet\Confluence.walk reseau.json
python -B tests/visit_sanitation.py MeshShade.exe Projet/Confluence.meshshade Essais/Coque
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Essais/Visite
```

Le projet utilise la version 24. Les identifiants des modules, des instances et des matériaux ont été conservés. Les numéros locaux de faces et de sommets peuvent changer. Le [fichier de correspondance](Recette/correspondance.json.gz) donne le modèle, les opérations sources, le corps et le triangle parent de chaque face. Les tableaux `source_faces` et `body` sont des entiers non signés de 16 bits en petit-boutiste, stockés en hexadécimal. Les tests de topologie historiques utilisent la numérotation des lots précédents.

Pour reconstruire la référence, utiliser Python avec NumPy et OpenCV. Le script contrôle les empreintes du projet principal du lot 18 et du fichier de visite associé pour éviter la perte de modifications personnalisées. La destination doit être vierge. Adapter le chemin du lot 18 au besoin.

```powershell
python -B examples/build_sanitation.py ..\Etancheite-Lot18\Projet\Confluence.meshshade Recette\fabrication.json.gz Essais\Projet\Confluence.meshshade
python -B tests/visit_clearances.py ..\Etancheite-Lot18\Projet\Confluence.walk Projet\Confluence.walk
```

[Inventaire des modules](Recette/inventaire.json) · [Corrections](Recette/operation.json) · [Types de contacts](Recette/assemblages.json) · [Liaisons entre modules](Recette/raccords.json) · [Géométrie finale](Recette/coque_visite.json) · [Grilles et volumes](Recette/reconstruction.json) · [Visite](Recette/controle.json)
