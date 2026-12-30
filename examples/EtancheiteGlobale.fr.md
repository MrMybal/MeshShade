# Confluence · Étanchéité globale

**MeshShade · Lot 20**  |  [Contrôle de la coque](Recette/Etancheite.json)  |  [Gabarits](Recette/Gabarits.json)  |  [Visite](Recette/Controle.json)

Extraire le dossier complet sur Windows. Lancer **Open-Visite.cmd** avec un pilote Vulkan. Garder ensemble `Projet/Confluence.meshshade`, `Projet/Confluence.walk` et le dossier `Projet/Confluence.assets`. La visite ne nécessite pas Python. Le format 25 ajoute une peau intérieure transparente et ses joints aux données du lot 19. Les 627 modules architecturaux restent éditables.

## Reproduire et réparer une fuite

1. Dans la visite, ouvrir **F8 → Coque**. Rechercher **0113** dans la liste des modules, puis sélectionner la charpente du volume commun.
2. Choisir **Joints de coque → Retirer le panneau**. Le compteur passe à un joint à réparer. Rouvrir le menu et cliquer sur **Localiser une fuite** pour [voir le défaut en rouge](Recette/Localiser.png). La coupe des joints suit le niveau affiché à un mètre au-dessus du plancher.
3. Choisir **Joints de coque → Réparer le joint**. Le panneau se raccorde aux modules voisins. Les collisions et le guidage se mettent à jour dans la visite. Tester **Annuler** et **Rétablir**. Utiliser **Ctrl+S** pour enregistrer les changements voulus.
4. Pour laisser volontairement le panneau entier libre, choisir **Réserver un passage**. La zone apparaît en bleu dans la coupe. Seule l’action **Libérer et refermer** réactive ce panneau dans ce menu. La structure porteuse peut toujours occuper une partie du passage. Pour une porte plus petite, utiliser **+ Ouverture** sur la paroi correspondante.

Le menu dénombre les panneaux absents ou masqués. Un panneau peut couvrir plusieurs raccords. Après une modification importante, enregistrer puis exécuter **Verifier-Coque.cmd** dans le dossier du lot pour tester la géométrie complète. Le résultat actualisé se trouve dans `Controle-Coque.json` à côté du lanceur. La recette d’origine est conservée dans `Recette`.

## Ce qui a été vérifié

| Contrôle | Constat sur la version livrée |
|---|---|
| Continuité | 2 804 sommets, 5 556 triangles et une composante connexe. Les 339 modules de montage partagent 2 571 arêtes de jonction. |
| Bords | Les 66 arêtes libres forment exactement six entrées de quai et trois portiques centraux. Aucune intersection entre triangles de la peau. |
| Communication avec l’extérieur | Avec les entrées obturées uniquement pour le calcul, les 17 témoins sont exposés avant doublage et aucun après. En retirant les obturateurs de calcul, les 17 communiquent de nouveau avec l’extérieur. |
| Gabarits | 18 volumes de circulation piétonne et 9 couloirs de vol ont été vérifiés contre les triangles de la peau, sur les trois bras. |
| Visite | 21 niveaux, 16 ascenseurs, 231 destinations, 330 couples testés. Le trajet vers la [Vigie](Recette/Vigie.png) atteint +85,5 m après trois trajets en ascenseur. |

Le [retrait du panneau 0113](Recette/Fuite.json) découvre 14 modules voisins et expose les 17 témoins. Le [contrôle après réparation](Recette/Reparation.json) reproduit le rapport initial. La [recette des joints](Recette/joints.json) vérifie la mise à jour des masques par comparaison avec une reconstruction complète, la réouverture, les corrections depuis F8 et le guidage. Le [test de passage réservé](Recette/Passages.json) conserve une ouverture en proue et un panneau volontairement ouvert. La [recette du lot 19](Recette/assainissement.json) couvre les bords protégés, les assemblages, les intersections et les portes.

## Portée du diagnostic

La peau constitue un doublage indépendant. Elle relie les couples des bras, les seuils et les flancs des hangars, le noyau et la tour. Elle conserve les pièces et les assemblages de référence. Les ancrages partagés suivent les transformations des modules, leurs profils et les déplacements des planchers. En cas d’écart, les sommets communs prennent la moyenne des positions proposées. Les champs `bridged_nodes` et `max_joint_m` indiquent le nombre de points repris et l’écart maximal mesuré par rapport au premier ancrage. Une forte déformation peut entraîner un repli. Consulter alors les intersections et corriger le déplacement ou l’annuler.

Les portes paramétriques ouvertes découpent le doublage au droit de leur module. Chaque contour topologique protégé utilise une boîte de dégagement locale, qui peut dépasser le contour s’il est irrégulier. La sculpture locale des détails extérieurs reste indépendante du doublage. Les obturateurs de contrôle sont temporaires et n’apparaissent ni dans la visite ni dans les collisions.

Le contrôle vérifie les arêtes orientées de référence et les intersections des triangles. Il teste aussi les chemins d’air entre les centres de cellules voisines d’une grille de 1 m, en bloquant les segments qui traversent la géométrie. Les coordonnées de `interceptions` donnent un exemple par module. Plusieurs segments peuvent traverser une même fuite. Les 17 témoins ne couvrent pas toutes les cavités et une fente plus fine que la grille peut échapper au test d’air. Le contrôle géométrique ne certifie pas la tenue en pression.

## Commandes de vérification

Depuis le dossier extrait, sous PowerShell, avec Python 3 et NumPy pour les scripts de recette.

```powershell
.\MeshShade.exe --check-seal .\Projet\Confluence.walk .\Controle-Coque.json
python -B tests/visit_seal_geometry.py Projet/Confluence.meshshade Gabarits.json
python -B tests/visit_seal.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_confluence.py MeshShade.exe Projet/Confluence.meshshade Verification
python -B tests/visit_sanitation.py MeshShade.exe Projet/Confluence.meshshade Verification
```

L’API `walk.seal` liste les joints manquants et les passages réservés. Pour un module doté du champ `lining`, appliquer par `walk.wall` la valeur `missing`, `sealed` ou `open` avec la révision courante. Sur un module masqué, remettre aussi `visible` à vrai pour rétablir sa géométrie. Le diagnostic d’air complet s’exécute sur le projet enregistré.

Pour reconstruire une copie vierge depuis le projet de référence du lot 19, passer à `examples/build_seal.py` le fichier source et un nouveau chemin de destination en `.meshshade`. Les profils, les ouvertures et les points témoins de Confluence résident dans ce script et les données du projet.
