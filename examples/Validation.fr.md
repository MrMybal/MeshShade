# MeshShade · Validation incrémentale de Confluence

**Lot 8** · [Comparaison avec le lot 7](Comparaison/Comparaison.html) · [Recette complète](Bilan/Recette.html) · [Écarts en CSV](Comparaison/comparaison.csv) · [Détail des contrôles](Comparaison/controle.json)

## Ouvrir la station

Extraire l’ensemble du dossier puis lancer **Open-Validation.cmd** sous Windows avec Vulkan. Le lanceur ouvre [Confluence](Projets/Lot4/Confluence.meshshade) dans l’éditeur fourni. Il utilise un profil local au dossier extrait. Pour ouvrir une autre étude, déposer le fichier sur le lanceur. Garder les dossiers `.assets` avec leurs projets et enregistrer les essais sous un autre nom pour préserver les témoins.

Dans **Architecture**, sélectionner le bras Escale et l’onglet **Porte**. Réduire la largeur de 10 à 6 m, relâcher puis annuler. Le modèle garde le mur, son cadre et son rideau associés à la même ouverture. La voie de transit signale le défaut. Les cinq autres livraisons, les vols et les parcours piétons conservent leurs diagnostics.

Dans **Station**, choisir Chantiers et saisir `6` pour la porte lourde locale. Activer ensuite **Modifier le modèle commun** et saisir `8` pour cette porte. Les deux autres bras héritent de la largeur. L’exception de Chantiers reste à 6 m jusqu’au rétablissement de l’héritage.

## Lire les contrôles

Une validation complète de la station comprend **6 livraisons, 6 traversées aériennes et 52 tronçons piétons**. Les compteurs décrivent ces 64 contrôles. Chaque livraison et chaque vol incluent plusieurs étapes. Un trajet concerné est vérifié de bout en bout.

| Modification | Contrôles relancés | Réutilisés |
| --- | ---: | ---: |
| Consultation sans changement | 0 | 64 |
| Porte locale rétrécie | 1 | 63 |
| Largeur héritée par deux bras | 2 | 62 |
| Largeur commune sans exception | 3 | 61 |
| Plateforme de fret mise hors service | 6 | 58 |
| Altitude de vol modifiée | 6 | 58 |
| Obstacle déplacé de l’anneau à la voie de vol | 6 | 58 |
| Retrait de l’obstacle sur la voie de vol | 4 | 60 |

Le moteur conserve un instantané par document. Chaque contrôle mémorise les zones examinées en coordonnées du monde ou du bras, les appuis et les tables de transfert utilisés. Une modification géométrique est confrontée aux zones de l’ancienne et de la nouvelle emprise. Les rôles, les identifiants, les copies en série et les paramètres logiques sont également pris en compte. Les objets masqués restent contrôlés.

La présélection spatiale est conservatrice. Une zone voisine peut donc déclencher un contrôle supplémentaire. La réouverture commence sans cache. La sélection d’un seul trajet et les aperçus privés ne remplacent pas la dernière validation complète. Les résultats réutilisés portent la révision courante, y compris les diagnostics imbriqués. Le cache reste en mémoire et ne change ni les formats de projet ni les GLB.

## Inspecter une modification dans le SDK

Depuis la racine du dossier extrait, le script suivant utilise une scène de travail isolée. Il ne sauvegarde aucune modification.

```python
from pathlib import Path
import sys
sys.path.insert(0, "scripts")
from meshshade_sdk import Client

with Client(str(Path("bin/meshshade-cli.exe").resolve())) as c:
    c.invoke("scene.open", path=str(Path("Projets/Lot4/Confluence.meshshade").resolve()))
    base = c.invoke("plan.validate")
    edit = dict(expected_revision=base["revision"], request_id=1,
                changes=[dict(id="escale.porteT", width=6)])
    report = c.invoke("plan.preview", metrics=True, **edit)
    print(report.pop("metrics"))
    assert report == c.invoke("plan.preview", full=True, **edit)
    assert c.invoke("plan.validate") == base
```

Les commandes `plan.validate`, `plan.preview` et `plan.apply` acceptent `metrics=True` pour les installations v2 et v3. Les listes `routes`, `flights`, `walking`, `walks` et `stairs` identifient les contrôles recalculés. La liste `changed` indique les objets dont les formes de collision ont été reconstruites ou retirées. Une variation de durée ou d’état peut modifier un trajet sans déplacer de géométrie. Les deux commandes de contrôle et d’aperçu acceptent aussi `full=True` pour ignorer le cache sans le modifier.

## Reproduire les mesures

Les [relevés du lot 7](Lot7/mesures.json) sont conservés avec sa CLI de référence dans le sous-dossier `Lot7`. Les deux nouvelles séries utilisent les mêmes scripts et les mêmes [21 documents](Projets/originaux.json). Chaque opération CLI est échantillonnée 60 fois au total après chauffe. L’éditeur présente 120 images en rotation et mesure 80 déplacements du montant par porte, en rastérisation à 1 440 × 880. Le délai s’arrête au retour de la présentation Vulkan.

La comparaison historique donne les durées des campagnes sur le même poste en utilisation partagée. La comparaison alternée réexécute les deux CLI successivement, en inversant l’ordre à chaque tour. Elle mesure 30 paires après deux tours de chauffe. Les requêtes et la lecture des réponses du SDK sont incluses. Le relevé mémoire correspond au jeu de travail du processus CLI, hors mémoire vidéo. Il est pris après ouverture pour la campagne historique et après validation pour les paires.

Avec Python 3 sous Windows, exécuter depuis le dossier extrait. Utiliser des noms de sortie neufs.

```powershell
python -B tests/incremental.py bin/meshshade-cli.exe --reference Lot7/bin/meshshade-cli.exe --project Projets/Lot4/Confluence.meshshade
python -B tests/compare_validation.py NouvelleComparaison --runs 30
python -B tests/qualification.py NouvelleSerieA --runs 30
python -B tests/qualification.py NouvelleSerieB --runs 30
python -B tests/qualification_report.py --merge NouveauBilan NouvelleSerieA NouvelleSerieB
```

Les essais de cohérence comparent le diagnostic de chaque scénario à un calcul intégral et à la CLI du lot 7. Pour les aperçus, ils comparent la géométrie de chaque composant effectivement modifié. L’ancienne CLI pouvait également renvoyer des composants inchangés après réouverture. Le bilan conserve les temps de traitement de ces réponses d’origine. Les durées varient avec la charge du poste. Aucun seuil contractuel n’est fixé.
