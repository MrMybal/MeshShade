# Préconception 3D · Seuil de transit

Lancer **Open-Transit.cmd** dans le dossier des exemples de la démonstration Windows. Ce lanceur utilise l’éditeur fourni dans le dossier parent et isole les préférences dans `Profile`. L’exécutable installé de MeshShade 0.18.0 refuse le format de projet 13. Les anciens projets sans plan gardent leur format habituel.

## Essayer la porte

1. Dans **Architecture → Tools → Préconception**, cliquer dans le vide de l’ouverture. Les ronds blancs des jambages permettent de modifier la largeur en gardant le centre à 8 m du début du mur.
2. Saisir **6** dans **Largeur (m)** et valider avec **Entrée**. On peut aussi faire glisser un jambage. Maintenir **Maj** pour un pas de 10 cm. **Échap** abandonne le geste.
3. Cliquer sur une hachure rouge pour localiser le premier contact en coordonnées monde. **Coupe du seuil** affiche une coupe horizontale dans le repère du bras. **Face** revient à la porte.
4. Enregistrer un brouillon sous un autre nom avec **Ctrl+Maj+S**. **Ctrl+Z** annule le geste entier. **Ctrl+Maj+Z** le rétablit. Rouvrir le brouillon pour retrouver la même porte `o17` et le conflit. L’historique est propre à la session.
5. Ouvrir `Transit-120-10m.meshshade` dans le même éditeur. Décocher **Verrouiller le centre** et déplacer la poignée centrale jusqu’à 10 m. Le gabarit reste sur la voie. Seul le jambage gauche empiète, de 0,37 m. Ramener le centre à 8 m libère le passage.

| Cas | Largeur libre | Jeu à gauche | Jeu à droite |
|---|---:|---:|---:|
| Porte centrée | 10,00 m | +1,63 m | +1,63 m |
| Porte centrée | 6,00 m | −0,37 m | −0,37 m |
| Décalage de +2 m | 10,00 m | −0,37 m | +3,63 m |

La palette de 6,56 m se déplace en travers. Avec les 9 cm de marge à chaque extrémité, le gabarit mesure 6,74 m. À 6 m, il manque 0,74 m au total. Un contact à 6,74 m est classé en conflit. Le calcul utilise une tolérance numérique de 0,000001 m.

## Portée de cette version

- Un projet contient au plus une travée de plan. Les fichiers à 0° et 120° sont indépendants. D’autres objets ordinaires peuvent coexister dans la scène.
- La voie rectiligne est fixe, horizontale et perpendiculaire au mur. Le contrôle porte uniquement sur le franchissement de ce mur. Il compare le gabarit de circulation à l’ouverture rectangulaire sur toute son épaisseur. Les autres obstacles, les mécanismes, la rampe et la livraison complète restent à vérifier.
- La coupe est calculée à mi-hauteur du gabarit. Les deux jambages et le linteau font partie du mur BIM. Aucun ouvrant, joint ou rail supplémentaire ne réduit la largeur brute. Les repères ne sont jamais exportés. Pour la travée tournée, utiliser l’export de maillage natif. Les exports BIM SVG et IFC de ce mur tourné sont désactivés.
- Modifier l’ouverture dans Préconception ou dans **BIM → Openings**. La suppression, la transformation directe du mur piloté et l’ajout d’une deuxième ouverture sont refusés pour préserver le lien.

## Reproduire les essais

À la racine du dépôt, après compilation des cibles `meshshade-cli`, `meshshade` et `meshshade-app` dans `build-plan`, utiliser Python 3 sans optimisation. Le dernier test utilise Pillow et le rendu Vulkan.

```powershell
python -B examples/build_transit.py build-plan/bin/meshshade-cli.exe build-plan/examples
python -B tests/plan.py build-plan/bin/meshshade-cli.exe
python -B tests/desktop_regressions.py build-plan/bin/meshshade.exe freight
```

Le générateur lit `transit.plan.json`, extrait du cas V7 de la passation. Pour reconstruire les quatre exemples, choisir un dossier de sortie distinct des brouillons. Le fichier `manifest.json` associe chaque projet à son contrôle et à son STL statique. Les coordonnées du STL sont en mètres, avec Z vertical. Le format STL ne stocke pas l’unité.

Dans l’archive Windows, le test autonome se lance depuis la racine avec `python -B tests/plan.py bin/meshshade-cli.exe`. Seuls ce test et le générateur nécessitent Python. La manipulation de la porte et sa coupe fonctionnent directement dans l’éditeur.

## SDK

Dans une scène neuve, transmettre la définition JSON à `plan.apply` avec `expected_revision` lu par `plan.inspect`. Le résultat contient l’ID du mur BIM, l’ouverture et le rapport de passage. Pour une modification, fournir une liste `changes` ciblant l’ID de l’ouverture, avec les cotes à changer parmi `width`, `center_from_start`, `sill` et `height`.

```python
state = c.invoke("plan.inspect", id="o17")
edit = dict(expected_revision=state["revision"], changes=[dict(id="o17", width=6)])
preview = c.invoke("plan.preview", request_id=1, **edit)
assert not preview["clear"] and not preview["stale"]
c.invoke("plan.apply", **edit)
assert c.invoke("plan.validate")["state"] == "conflict"
```

`plan.preview` renvoie une géométrie locale provisoire, sans modifier la scène. Un client asynchrone doit ignorer les réponses périmées, les révisions différentes et les numéros de requête antérieurs au dernier demandé. L’éditeur utilise le même calcul de façon synchrone. `plan.apply` refuse une révision dépassée. `plan.validate` renvoie `not_run` sans plan, `clear` ou `conflict` pour ce seuil.
