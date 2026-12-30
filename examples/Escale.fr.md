# Escale · Construction et desserte

Ouvrir **Open-Escale.cmd** dans `examples` pour lancer le projet complet avec l’éditeur fourni. Le lanceur place les préférences dans `Profile` à côté de l’exécutable. Conserver une copie du projet initial en utilisant **Ctrl+Maj+S** pour les variantes. Seule cette version d’étude lit les projets MeshShade de format 14. Les projets antérieurs, dont le seuil de transit en version 13, restent lisibles.

## Lot 2 · Contrôler une trémie

Dans **Architecture → Tools → Bâtiment**, choisir **Escalier 3D** ou ouvrir directement `Construction.meshshade`. La dalle au-dessus de la halle sert de palier à la coursive. Le bouton **Tous les plafonds** montre aussi le toit de la coursive. La vue de travail conserve la dalle percée.

1. Afficher **Coupe verticale**. Le curseur déplace le plan de coupe en Y. À 7,85 m, les 30 marches sont visibles dans l’axe, en ambre. Le trait vert indique les 2,10 m d’échappée demandés. Le quadrillage est au pas de 1 m.
2. Dans **Paramètres**, choisir `Escalier`, remplacer 30 par 31 et appuyer sur **Entrée**. La hauteur et le giron se recalculent. Passer X min de −24 à −25 m. La découpe, ses chants et le garde-corps suivent le nouvel escalier.
3. Choisir `tri` et passer sa cote de −40 à −39,50 m. Le contrôle `stair.landing` signale le défaut de raccord à l’étage supérieur. **Ctrl+Z** annule la dernière modification et **Ctrl+Maj+Z** la rétablit.
4. Dans `Escale.meshshade`, la réservation `Gaine` traverse le plancher de la halle. Réduire son emprise en X à [−5, 5] m bloque la course du plateau sur les deux trajets. Annuler les deux changements pour revenir au plan initial.

La coursive à −34,60 m, l’escalier, les profils en H et l’enveloppe simplifiée de la halle servent d’hypothèses de construction. Les niveaux de fret et les points des parcours proviennent de la V7. Les baies ont deux prises `freight.door` sur les faces intérieure et extérieure du mur, au niveau du seuil. Changer les cotes dans le plan conserve les identifiants des objets et déplace les prises liées.

## Lot 3 · Livrer une palette

Dans **Architecture → Tools → Desserte**, choisir **Transit** ou **Fret lourd**, puis **Lancer**. La caméra suit la charge. L’arrêter avec **Pause**, cliquer une étape dans la liste ou parcourir la barre du bas dans les deux sens. **Vue du bras** donne un cadrage fixe. **Arrivée** examine directement la réception. Le curseur manuel permet aussi d’examiner l’aval d’un défaut. La lecture automatique s’arrête au premier conflit.

| Destination | Seuil en mètres (X, Y, Z) | Réception en mètres | Durée accélérée |
|---|---|---|---|
| Transit | 265 / −18,68 / −54 | 265 / −12,68 / −54 | 20,5 s |
| Fret lourd | 407 / −28,68 / −57 | 407 / −22,68 / −57 | 27 s |

Le départ est à (−24, 0, −40). Le plateau descend de 14 m. Sur Escale à 0°, l’alignement est une attente sans rotation. Le déport de 36,50 m garde la palette en travers. Au-delà du transit, la pente de −7,5 % fait perdre 3 m entre X = 310 et X = 350 m. La pose tient compte des deux raccordements.

La position et l’inclinaison de la charge ont été comparées à 2 001 instants par destination avec `parcoursFret()` de la V7. Une différence volontaire concerne le plateau vide. Il reste à −54 m après le transfert. La V7 le fait remonter brièvement d’environ 3 cm lorsque la palette aborde la rampe à plus de 306 m de distance.

| Essai | Résultat attendu |
|---|---|
| **Porte** → ramener la largeur de 10 à 6 m par un jambage ou au clavier | Il manque 0,74 m pour le gabarit de 6,74 m. L’autre quai reste accessible. |
| **Desserte** → décocher **Porte ouverte** | Le volet coupe le trajet choisi. |
| **Bâtiment** → `shift` → décocher **En service** | Les deux livraisons sont bloquées au déport commun. |
| **Bâtiment** → `receiveL` → saisir −0,50 m de décalage Z | Le raccord de réception du fret lourd est en défaut. |
| Ouvrir `Escale-obstacle.meshshade`, choisir **Fret lourd**, puis **Cadrer le premier conflit** | Le câble de 6 mm à X = 330 m intercepte l’enveloppe sur la rampe. Le transit reste libre. Masquer le câble ne le retire pas du contrôle. |

## Fichiers et vérification

Le plan éditable `escale.plan.json` est en mètres, Z vers le haut, dans le repère du bras Escale. `manifest.json` réunit les liaisons, les prises en coordonnées locales et monde, les pivots, les matériaux et les diagnostics par variante. `comparaison-V7.json` donne les écarts relevés sur les deux trajectoires. Chaque STL contient les triangles statiques en coordonnées monde XYZ, plateau en position de conception. Les fichiers `*-coupe.json` décrivent les segments à Y = 7,85 m. Les repères, la charge de démonstration et les masquages temporaires appartiennent à l’aperçu.

Depuis la racine du dossier Windows, avec Python 3.10 ou plus récent, lancer les contrôles ou régénérer les exemples dans un dossier distinct.

```powershell
python -B tests/facility.py bin/meshshade-cli.exe
python -B examples/build_escale.py bin/meshshade-cli.exe Essais
```

Le SDK expose `plan.inspect`, `plan.preview`, `plan.apply`, `plan.validate`, `plan.section` et `plan.sample`. Les changements utilisent la révision retournée par `plan.inspect`. Exemple de modification groupée pour déplacer le quai lourd de 50 cm en X tout en conservant la porte à sa place.

```python
rev = c.invoke("plan.inspect")["revision"]
c.invoke("plan.apply", expected_revision=rev, changes=[
    {"id": n, "x": 407.5} for n in ("tableL", "gateL", "dropL")
])
c.invoke("plan.validate", route="routeL")
```

Il reste 1,13 m du côté le plus proche. Ce décalage horizontal reste compatible avec la porte de 10 m. Un décalage vertical de 50 cm à la réception rompt l’appui.

## Limites de l’étude

- Un seul bras à 0°, un seul colis à la fois et deux itinéraires déclarés. La coque complète, la circulation simultanée et les autres bras restent hors périmètre.
- Le contrôle utilise les triangles, y compris ceux des objets masqués. Il balaie le gabarit en translation, subdivise les changements d’inclinaison avec une marge conservatrice, puis vérifie la course du plateau et les appuis sur deux bandes sous la palette. Le contrôle d’appui est géométrique. Il ne dimensionne ni les machines ni la structure.
- La coupe de l’éditeur est centrée sur le premier escalier. Le SDK accepte les trois axes. Utiliser l’export de maillage pour ces projets. Les anciens exports de plan SVG et IFC sont désactivés pour préserver les réservations.
