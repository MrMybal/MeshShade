# MeshShade · Deux architectures, un même plan

**Lot 6 — Généralisation**

Extraire le dossier complet dans un emplacement accessible en écriture. Sous Windows, lancer **Open-Atelier.cmd** ou **Open-Soute.cmd**. Les deux lanceurs utilisent le profil local du dossier extrait. L’éditeur utilise Vulkan. Conserver chaque fichier `.meshshade` avec le répertoire `.assets` qui porte son nom.

| Étude | Emprise hors accès | Niveaux Z | Escalier | Parcours validés |
| --- | --- | --- | --- | --- |
| [Atelier](examples/Atelier.meshshade) | 18 × 12 m | 0 et +3,60 m | 20 hauteurs de 180 mm, giron 320 mm | Entrée et atelier, entrée et lecture |
| [Soute](examples/Soute.meshshade) | 24 × 18 m | −2,40 et +0,60 m | 15 hauteurs de 200 mm, giron 264 mm | Contrôle des cales, accès au pupitre, ravitaillement |

## Du parvis à la bibliothèque

![Atelier et bibliothèque](Captures/01-Atelier.png)

Dans **Architecture**, choisir le **Niveau visible** pour isoler [le rez-de-chaussée](Captures/02-RDC.png) ou [l’étage](Captures/11-Etage.png). Revenir à **Ensemble** pour suivre une montée complète. Masquer les plafonds pour examiner les pièces.

1. Activer **Parcours** et sélectionner **Entrée et atelier**. Le passage de 1,28 × 2,12 m reste au rez-de-chaussée.
2. Choisir **Entrée et lecture**. Ce parcours de 1,14 × 2,04 m franchit l’escalier puis la porte de la bibliothèque. Le tracé indique les tronçons libres en vert et la montée en jaune.
3. Ouvrir **Coupe verticale**. Déplacer le plan de coupe pour examiner la trémie de 6,40 × 2 m, les paliers et l’échappée requise de 2,14 m. Désactiver la coupe pour revenir à la vue 3D.

![Coupe de l’escalier et du plancher](Captures/03-Coupe.png)

**Essai de porte étroite.** Ouvrir [Atelier-Conflit](examples/Atelier-Conflit.meshshade) depuis le menu **File**. Choisir **Entrée et lecture**, puis **Voir le défaut**. [La porte de 1 m](Captures/04-Porte-etroite.png) bloque la visite. La fabrication reste accessible. Dans **Paramètres**, choisir `Bibliotheque`, saisir `1.50` dans **Largeur (m)** et appuyer sur **Entrée**. Vérifier les deux parcours. Annuler la modification pour retrouver le défaut.

## Du sas à l’arrimage

![Pont de fret et coursive](Captures/05-Soute.png)

1. Dans **Desserte**, cliquer sur **Lancer** pour suivre la palette sur 19,80 m en 13 s. **Arrivée** place la charge [au point d’arrimage](Captures/08-Arrimage.png). Décocher **Porte ouverte** pour tester la fermeture, puis la rétablir.
2. Dans **Porte**, examiner [le sas](Captures/07-Sas.png). Son ouverture de 5 × 3,24 m laisse 740 mm de chaque côté du gabarit de 3,52 m, avec 720 mm au-dessus. La vue de face mesure l’ouverture. **Desserte** vérifie le trajet complet.
3. Dans **Structure**, choisir **Contrôle des cales** puis [Accès au pupitre](Captures/06-Equipage.png). Le premier parcours reste sur le pont. Le second rejoint la [coursive](Captures/10-Coursive.png), trois mètres plus haut. La hauteur libre requise dans l’escalier est de 2,10 m.

**Essai de sas étroit.** Ouvrir [Soute-Conflit](examples/Soute-Conflit.meshshade). Dans **Porte**, conserver le centre verrouillé. Avec 3,25 m d’ouverture, il manque 135 mm de chaque côté. Les deux parcours de l’équipage restent libres. Saisir `5.00` dans **Largeur (m)**, valider par **Entrée** et vérifier la reprise du ravitaillement dans **Desserte**.

![Conflit de part et d’autre du sas](Captures/09-Sas-etroit.png)

## Reproduire et modifier les essais

Les plans [atelier.plan.json](examples/atelier.plan.json) et [soute.plan.json](examples/soute.plan.json) utilisent le format `meshshade.plan` version 2, en mètres, avec Z vertical. Les noms et cotes sont dans les plans. Les deux scènes utilisent les mêmes opérations de construction, de coupe, de contrôle et d’enregistrement. L’atelier fonctionne sans réseau de fret.

- Les niveaux donnent les altitudes. Une réservation d’escalier relie deux niveaux et découpe le plancher supérieur. Un parcours `walks` enchaîne des points `[x, y, niveau]` et, pour changer de niveau, une référence à l’escalier.
- Les profils décrivent la section, l’axe d’extrusion, la couleur et, si nécessaire, le nombre de répétitions et le pas. Les ouvertures sont attachées aux murs.
- Les essais modifient ensemble l’altitude haute et le nombre de marches. Ils vérifient l’atelier à +3,96 m avec 22 marches et la coursive à +0,90 m avec 17 marches. Ils couvrent aussi la descente, les défauts de plancher, un obstacle masqué, l’échappée, l’annulation et la réouverture.

Avec Python 3, depuis le dossier extrait, exécuter les commandes suivantes. Choisir un répertoire de sortie neuf pour conserver les essais précédents.

```powershell
python -B tests/layouts.py bin/meshshade-cli.exe
python -B examples/build_layouts.py bin/meshshade-cli.exe NouvelleEtude
```

Le [rapport de contrôle](examples/manifest.json) regroupe les résultats après réouverture, les variantes, 21 positions par parcours et le décompte des maillages. Les coupes de [l’atelier](examples/Atelier-coupes.json) et de [la soute](examples/Soute-coupes.json) donnent les segments en coordonnées du projet. Les exports [Atelier.glb](examples/Atelier.glb) et [Soute.glb](examples/Soute.glb) ont Y vertical et conservent les instances. Les tracés de contrôle restent dans l’éditeur.

**Indépendance du moteur.** Les plans ont été reconstruits avec `MESHSHADE_RADIAL_LAYOUT` désactivé puis activé. Les [13 empreintes comparées](examples/comparaison.json) couvrent les documents, les géométries, les exports, les coupes et le rapport. Seul le nom de fichier généré pour chaque géométrie est écarté de la comparaison du document. Le contenu binaire est vérifié séparément. La version distribuée conserve l’extension radiale pour rouvrir les études des lots précédents.

**Portée des contrôles.** Ces maquettes de préconception vérifient les trajets définis et les gabarits choisis. Le contrôle comprend les obstacles, l’appui du parcours au centre et sur ses bords, les marches et les paliers. Il ne recherche pas de chemin de remplacement et ne certifie ni la structure ni la conformité réglementaire.
