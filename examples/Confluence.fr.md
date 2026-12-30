# Confluence · Trois bras et noyau central

Lancer **Open-Confluence.cmd** dans `examples` après extraction de l’archive. L’éditeur d’étude place ses préférences dans `Profile`. Garder chaque dossier `.assets` à côté du projet homonyme. La recette de station utilise `meshshade.plan` version 3 et les projets MeshShade utilisent le format 15. Les projets des lots précédents restent lisibles avec cet éditeur.

## Explorer la station

Dans l’espace **Architecture**, le panneau **Tools** propose quatre onglets.

- **Station** montre la structure et le bilan des contrôles. Choisir **Anneau** pour les neuf accès agents et les trois sorties, ou **Vigie** pour suivre les liaisons verticales. Choisir un bras puis **Quartier** ou **Maintenance**. Dans ces deux vues, **Cadrer un local** ouvre la liste des pièces du bras.
- **Fret** propose six destinations. Cliquer sur **Lancer** pour partir du tri, cliquer sur une étape pour s’y placer ou faire glisser le curseur. **Arrivée** cadre la réception. Le déport latéral conserve le cap. **Vue du bras** donne un cadrage fixe.
- **Vol** propose six couples ordonnés. **Hangar** centre la vue sur le pivot, **Voies** cadre les deux branches de la trajectoire, **Lancer** suit le Tellure. Les étapes Approche, Pivot central et Sortie sont cliquables. Les pointillés indiquent le troisième axe. Le cadre coloré matérialise le gabarit contrôlé.
- **Porte** ouvre la baie de la destination choisie. Le glissement d’un jambage modifie cette occurrence. **Coupe du seuil** vérifie le passage à l’altitude du gabarit.

Les repères et les vues filtrées ne modifient ni les coordonnées d’étude ni les collisions. Le clic droit permet d’orbiter et le bouton central de déplacer la vue. Pour cadrer librement pendant la lecture, décocher le suivi.

## Programme par bras

Les locaux et leurs noms reprennent `Plan_3D_07/Programme.csv`. Les commerces du tableau sont ceux de la rue à Z = 0 m. L’accueil et les consignes du hall bas sont comptés séparément.

| Bras | Angle | Commerces | Cabines | Lits | Locaux techniques | Quais |
|---|---:|---:|---:|---:|---:|---:|
| Escale | 0° | 8 | 20 | 20 | 6 | 2 |
| Chantiers | 120° | 6 | 36 | 72 | 6 | 2 |
| Résidence | 240° | 10 | 32 | 32 | 6 | 2 |
| Ensemble | | 24 | 88 | 124 | 18 | 6 |

### Modifier une occurrence et le modèle commun

1. Dans **Station**, choisir **Chantiers**. Laisser **Modifier le modèle commun** décoché. Entrer 6 dans **Lourd (m)** et valider avec **Entrée**. Le bilan passe à 5/6. Dans **Porte**, sélectionner **Chantiers / Fret lourd**. Le gabarit de 6,74 m dépasse de 0,37 m à chaque extrémité.
2. Revenir à **Station** et cocher **Modifier le modèle commun**. Entrer 8 dans **Lourd (m)**. Escale et Résidence passent à 8 m. Chantiers conserve 6 m. Le fichier `Variante-Chantiers.meshshade` contient cet état.
3. Décocher la modification commune et cliquer sur **Hériter** à côté de la largeur locale. Chantiers reprend 8 m et les six trajets sont libres. **Ctrl+Z** annule un changement et **Ctrl+Maj+Z** le rétablit.

Chaque occurrence conserve ses identifiants, ses prises et son orientation. Les propriétés surchargées sont stockées dans `arms[].overrides`. Les éléments du moyeu, l’alimentation et le plateau restent uniques. Dans le SDK, `porteL` désigne le modèle commun, `chantiers.porteL` sa deuxième occurrence. La remise à la valeur commune d’une seule propriété se fait avec la modification `{"id":"chantiers.porteL","reset":"width"}`.

## Contrôles de circulation

**Fret.** Le départ monde est (−24, 0, −40) m. La descente de 14 m précède le pivot de 0°, +120° ou −120°. Le déport et les quais suivent les axes locaux. Le transit arrive à −54 m, le lourd à −57 m après la rampe à −7,5 %. Le fichier `comparaison-V7.json` compare position et orientation sur 2 001 poses par trajet avec la fonction de lecture de la V7. Comme au lot 3, le plateau vide reste à −54 m quand la palette monte légèrement sur la rupture de pente. L’écart maximal du plateau seul est d’environ 3 cm.

**Piétons.** Les 52 tronçons comprennent les 24 secteurs jointifs de l’anneau entre 90 et 100 m d’apothème, neuf entrées agents, trois branches vers les halls, les paliers, ascenseurs, galeries et accès à la vigie. Les planchers sont vérifiés sur trois lignes par tronçon, avec une tolérance de raccord de 1 mm. Les cabines d’ascenseur sont prises à leur palier de destination pour la sortie. Les trois trémies du pont de vol à 71 m du centre sont distinctes du plateau de fret. Leurs panneaux sont représentés en position fermée.

**Vol.** Les entrées sont à 60°, 180° et 300°. Le Tellure suit un axe sur 630 m, pivote sur place de 60° dans un sens ou dans l’autre et repart sur 630 m. La boîte de contrôle de 79,6 × 70,7 × 31,2 m inclut les ailes. Le rayon horizontal aux coins vaut 53,23 m. Le centre de vol à −4,60 m et les 28 secondes de lecture accélérée sont des choix de démonstration. La translation est balayée continûment. Les intervalles angulaires susceptibles de toucher un obstacle sont subdivisés jusqu’à une incertitude de 0,5 mm au coin.

Ouvrir `Obstacle-vol.meshshade`, puis **Vol → Cadrer le premier conflit**. Le pylône à (−205, 34, −4,60) m coupe le bord du gabarit. Les quatre trajets utilisant le seuil à 180° sont bloqués. Les deux sens entre 60° et 300° restent libres. Un obstacle masqué reste contrôlé.

## Vérification et fichiers

`confluence.plan.json` contient les paramètres, les trois programmes et le gabarit de bras. `manifest.json` donne pour chaque variante les identifiants, pivots, prises, matériaux, résultats des contrôles et limitations. Les STL sont en coordonnées monde XYZ, en mètres, Z vers le haut. Les mobiles de prévisualisation et les guides ne sont pas exportés.

Depuis la racine du dossier Windows, avec Python 3.10 ou plus récent, lancer les vérifications ou régénérer les projets dans un répertoire distinct.

```powershell
python -B tests/station.py bin/meshshade-cli.exe
python -B examples/build_confluence.py bin/meshshade-cli.exe Essais
```

Le SDK accepte par exemple `plan.validate` et `plan.sample` avec `route="residence.routeL"` ou `route="flight.60.180"`. Pour une pose, ajouter `progress=0.5`. Le résultat complet de `plan.validate` comprend `routes`, `flights`, `walking`, `arms`, `cuts` et `bindings`. Utiliser la révision de `plan.inspect` pour `plan.preview` et `plan.apply`.

## Portée

Cette maquette de préconception reprend les dimensions et le programme de la V7. La coque, les équipements, les aménagements intérieurs et le Tellure sont des volumes d’étude simplifiés. Le modèle simule une livraison ou un vol à la fois. Il ne valide ni le trafic simultané, ni les calculs de structure, ni la pressurisation. Les parcours piétons testés relient l’anneau, les halls et la vigie. Les circulations intérieures de chaque cabine ne sont pas incluses. Utiliser les exports de maillages pour ce format de station. Les anciens exports SVG et IFC restent désactivés pour ces plans.
