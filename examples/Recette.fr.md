# MeshShade · Recette transversale et performances

Le lot 7 réunit la recette supplémentaire de la section 13 et les mesures de la section 12.3 de la passation V7. Le tableau initial s’arrête au lot 6. Les 21 documents de référence ont été repris des livraisons des six lots.

## Lire les résultats

Extraire l’archive complète dans un dossier accessible en écriture. Ouvrir [le bilan des deux séries](Bilan/Recette.html) dans un navigateur. Le menu **Comparer** change la mesure présentée. Le tableau rassemble la médiane et le 95ᵉ percentile. Les six images donnent accès aux captures ainsi qu’aux GLB exportés dans ces vues.

- [Synthèse CSV](Bilan/mesures.csv) pour les comparaisons dans un tableur.
- [Rapport JSON](Bilan/mesures.json) avec les échantillons, les décomptes de géométrie, les contrôles et les empreintes des exécutables.
- Les [première](Resultats/Recette.html) et [seconde](ContreEssai/Recette.html) séries ont été effectuées sur le même poste en utilisation partagée. Les deux séries sont conservées et tous les échantillons sont regroupés pour le bilan.
- [Empreintes des originaux](Projets/originaux.json) pour vérifier les documents et leurs géométries externes.

## Reprendre les études

Sous Windows avec Vulkan, **Open-Recette.cmd** lance l’éditeur fourni sur l’atelier. On peut aussi déposer un fichier `.meshshade` sur ce lanceur. Il utilise un profil dans le dossier extrait. Pour conserver le corpus de référence, enregistrer les essais sous un autre nom et garder les répertoires `.assets` avec leurs projets.

| Lot | Projet à ouvrir | Point à vérifier |
| --- | --- | --- |
| 1 | [Transit](Projets/Lot1/Transit-0-10m.meshshade) | Glisser un montant de 10 vers 6 m, relâcher puis annuler. Le même essai existe à 120°. |
| 2 | [Construction](Projets/Lot2/Construction.meshshade) | Examiner la découpe au passage de l’escalier. |
| 3 | [Escale](Projets/Lot3/Escale.meshshade) | Comparer les deux arrivées avec la variante à obstacle. |
| 4 | [Confluence](Projets/Lot4/Confluence.meshshade) | Vérifier les six livraisons et les six vols. Les variantes isolent un quai et un obstacle aérien. |
| 5 | [Travée 17](Projets/Lot5/Travee-17.meshshade) | La version 12 reste éditable sans plan. Le balayage utilise le gabarit du lot 5 sur les versions ouverte et fermée. |
| 6 | [Atelier](Projets/Lot6/Atelier.meshshade) et [Soute](Projets/Lot6/Soute.meshshade) | En mode Architecture, choisir **Construction** ou l’onglet **Structure**. Masquer **Parcours** puis activer **Vue éclatée** et régler le décalage. |

La séparation des étages ne modifie que la copie affichée. Sélectionner un niveau, revenir à l’escalier ou activer la coupe rétablit les coordonnées de travail. La simulation de livraison et la visualisation des vols utilisent aussi des objets temporaires.

## Refaire les mesures

Avec Python 3 sous Windows, depuis la racine du dossier extrait, choisir un nom de sortie qui n’existe pas encore. Le programme utilise la bibliothèque standard, le SDK et les exécutables fournis.

```powershell
python -B tests/qualification.py NouvelEssai --runs 30
python -B tests/qualification.py SecondEssai --runs 30
python -B tests/qualification_report.py --merge NouveauBilan NouvelEssai SecondEssai
```

Le script compare les empreintes avant et après l’essai. Il ouvre des processus dédiés en fenêtre masquée, utilise des projets temporaires pour les sauvegardes et vérifie les aperçus concurrents dans une session d’éditeur locale. La requête de 10 m est retenue jusqu’à la livraison de celle de 6 m afin de garantir un ordre de réception inversé. Le SDK `PlanPreviews` vérifie le numéro de requête et la révision du document. Le script éprouve aussi une annulation et une transaction refusée en cours de modification.

Les mesures d’ouverture et de sauvegarde dépendent du format de départ. Le bras Escale est stocké en texte et la station utilise des tableaux binaires. Les nombres de maillages uniques et de triangles proviennent de `scene.budget`. La mémoire mesure le jeu de travail du processus CLI après ouverture. Le rendu est mesuré pendant une rotation en mode raster. Le délai de glissement s’arrête au retour de la présentation Vulkan. Les temps d’aperçu SDK comprennent les diagnostics du plan et la réponse du service local.

Le test GLB compare deux ouvertures du même projet. Dans un essai séparé de création puis relecture d’un document texte, la normalisation des normales du garde-corps a produit un écart maximal de 5,96 × 10⁻⁸ sur leurs composantes. Les positions étaient identiques. Les six comparaisons d’export à document rouvert exigent une égalité binaire stricte.

Cette campagne fournit une référence locale. Elle ne fixe aucun seuil de performance. Elle ne relance pas les imports Unreal du lot 5.
