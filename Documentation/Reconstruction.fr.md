# Reconstruction dans MeshShade

Ouvrir **File → AI Reconstruction**. Les traitements écrivent dans un dossier de travail choisi par l’utilisateur. Privilégier un dossier local par pièce. Les contrôles et les outils de scène sont aussi accessibles par la CLI, le SDK Python et MCP.

Pour les phases 9 à 15, consulter le [guide du contrôle de production](Qualite.fr.md). Il décrit le parcours de reprise d’un GLB existant dans les onglets **Exchange**, **Regions** et **Quality**.

Pour les phases 16 à 25, consulter le [guide de sculpture et de production](Production.fr.md). Il couvre les onglets **Organic**, **Production** et **Workflow**, ainsi que le calcul local ou distribué.

## Installer seulement les composants utiles

Dans **Components**, utiliser **Inspect hardware** puis **Installed components**. Sélectionner un composant, vérifier ses conditions et l’espace disponible, cocher la confirmation et cliquer sur **Install / verify**. **Verify files** relit les fichiers et compare leurs empreintes au reçu local. Un échec laisse un journal `install.log` dans le dossier du composant. Relancer l’installation après correction.

| Composant | Usage | Espace libre demandé avant installation |
|---|---|---:|
| geometry | Lecture de surfaces, simplification triangulaire, xatlas et finition GLB | 500 Mio |
| segmentation | Détourage U²-NetP sur CPU et découpe avec canal alpha | 600 Mio |
| qwen | Qwen3-VL-8B-Instruct Q4_K_M et projecteur Q8, llama.cpp Vulkan ou CPU | 6 500 Mio |
| trellis | LocalMesh Engine, TRELLIS.2, DINOv3, PyTorch CUDA et extensions | 30 000 Mio |

Ce sont des seuils de départ. Le cache des téléchargements, les compilations et les projets occupent de la place supplémentaire. L’application distribue les scripts. Les modèles et environnements IA facultatifs restent dans le stockage utilisateur. MeshStudio n’est nécessaire à aucune étape.

- Sous Windows le chemin par défaut est `%LOCALAPPDATA%\MeshShade\ai`. Sous Linux il se trouve dans `$XDG_DATA_HOME/MeshShade/ai` ou `~/.local/share/MeshShade/ai`.
- Définir `MESHSHADE_AI_HOME` avant le démarrage pour choisir un autre disque. Utiliser des dossiers distincts pour Windows et Linux. Ne pas déplacer un environnement Python déjà créé.
- L’hôte des scripts utilise Python 3.11 ou plus récent, fourni par la distribution ou désigné par `MESHSHADE_PYTHON`. Si nécessaire, MeshShade récupère uv sur x64 et prépare Python 3.12 dans les environnements privés.
- TRELLIS requiert Git, NVIDIA et un accès Hugging Face autorisé au [modèle DINOv3](https://huggingface.co/facebook/dinov3-vitl16-pretrain-lvd1689m). Configurer cet accès sur la machine de calcul avant l’installation. Ne jamais mettre de secret dans une recette. Sous Linux, fournir le compilateur CUDA 12.8 (`nvcc`), un compilateur C++ compatible et les outils de compilation. Prévoir du temps pour FlexGEMM, CuMesh et o-voxel. Les distributions des composants ont leurs propres conditions.

## Choisir une stratégie mémoire

**Inspect hardware** interroge la RAM disponible, les limites Linux cgroup v2, le disque et les GPU visibles par `nvidia-smi`. **GPU** est l’index NVIDIA. **Reserve MiB** permet de laisser une marge supplémentaire. La réserve effective est au moins égale au maximum de 1 024 Mio, 10 % de la VRAM et la valeur demandée (2 048 Mio par défaut). Le calcul se base sur la mémoire libre juste avant chaque étape.

Pour un premier essai T4 ou L4, utiliser une grille de 512, une texture de 512 ou 1 024 et un seul traitement à la fois. Les minima après réserve sont de 7 500, 11 500 et 20 500 Mio pour les grilles 512, 1 024 et 1 536. Une texture 4 096 impose au moins 12 000 Mio. Les textures utilisent au plus une grille 1 024. Ces seuils sont des heuristiques. Une forme dense peut dépasser le budget. Les essais de profils T4 et L4 sont simulés.

MeshShade active le mode économe sous 22 000 Mio, limite les allocations PyTorch et traite la convolution explicite par blocs de lignes avec leur voisinage complet. Le verrou par GPU concerne les processus partageant le même stockage. Chaque moteur se termine à la fin de son étape. Les mesures de mémoire libre de la machine, quand elles sont disponibles, incluent les autres processus. Le pic PyTorch ne mesure que les allocations suivies par PyTorch. Pour Qwen, le mode CPU est retenu si le budget GPU est trop faible ou si plusieurs GPU NVIDIA sont visibles.

## De la référence au fichier livré

1. Renseigner **Workspace**, **Input** et **Reference** avec des chemins absolus. Conserver l’original. Dans **References**, demander une analyse ou une comparaison. **Render selection and compare** utilise la caméra active et un rendu Vulkan du maillage sélectionné. Les propositions de découpe sont à vérifier. Les coordonnées gauche, haut, droite, bas vont de 0 à 1. **Crop only** conserve l’alpha. **Isolate subject** produit une image détourée et son masque. Le texte de Qwen n’exécute aucune commande.
2. **Use result as input**, puis **Surface → Decode image** produit `dual.npz` avec les tableaux `v` et `f` et une copie de travail `surface.msf` en mètres, Z vers le haut. L’échelle correspond au grand axe. **Add to scene** ouvre la copie sans cuisson des textures. **Recover dual.npz locally** relit une ancienne surface compatible, y compris les archives du pilote AL03. Le NPZ contient des triangles décodés. Les latents et les matériaux ne sont pas inclus.
3. Vérifier la topologie. Dans **Regions**, définir une boîte locale en mètres. **Protect** fixe la crête via le masque de sculpture. **Keep box clear** mémorise le volume de passage pour l’objet courant. Déplacer ensuite la boîte d’édition sur un appui et essayer **Move**, **Relax** ou **Rebuild region**. Une intersection détectée empêche l’application. Le test détecte les contacts triangle-boîte et ne déduit pas si une boîte entièrement enfermée dans un solide est vide. La reconstruction locale est un lissage itératif à connectivité constante. Utiliser la reconstruction volumique pour changer la topologie. Contrôler à nouveau les ouvertures après chaque opération volumique.
4. Si la simplification reste très au-dessus du budget, examiner les composantes et reconstruire une copie volumique avec des zones protégées si nécessaire. **Selected high to UV mesh + bake** garde la source et crée un maillage triangulé avec UV0 et cartes reprojetées. Le rattachement s’arrête au-delà de 5 % de rayons manqués. Vérifier `miss_mask.png` et les coutures. Pour une correction ponctuelle, `uv.repair` demande l’UV d’origine, la résolution et un déplacement en texels. Refaire la cuisson après modification.
5. Avec une référence détourée et une source haute sélectionnée, **Selected high + reference to finished PBR GLB** enchaîne simplification, UV, reprojection, texturage et finition. La géométrie et les UV du maillage de travail sont conservés. Une texture seule reste une étape intermédiaire. La finition écrit les tangentes, convertit la normale DirectX si nécessaire et groupe occlusion, rugosité et métal. Elle cible un maillage statique à un matériau et un atlas UV0.
6. Dans **Exchange**, valider le GLB puis préparer le lot Paint 3D. Le contrôle porte sur les liaisons par primitive, les attributs, les tampons et les en-têtes des images intégrées. Vérifier séparément le rendu, les coutures, les épaisseurs et le dégagement. La recette `paint3d.json` s’utilise avec le pilote batch de Shaderixel sur la même machine. Le fichier `channels.json` accompagne les masques. Pour le retour dans MeshShade, utiliser `material.shaderixel_textures` avec les cartes exportées. Shaderixel reste une application indépendante.

**Open finished PBR mesh** charge la surface et les trois cartes PNG dans MeshShade sans Blender. Le bouton apparaît à la fin du traitement ou après **Last workspace job** si la finition est la dernière étape du dossier. Pour les autres fichiers GLB, la commande d’import générale conserve ses prérequis habituels.

Si une cuisson refuse des îlots UV superposés, reprendre la simplification avec un autre budget ou corriger les UV avant de relancer la cuisson. Le seuil de rayons manqués ne dispense pas de contrôler les chevauchements.

## Reprise et exécution distante

Dans le dossier de travail, `.meshshade-ai` contient les recettes, les journaux, les statistiques et les résultats. **Last workspace job** ou `ai.job.status` affiche le dernier état. Pour reprendre, relancer les mêmes étapes avec les mêmes entrées. Seuls les résultats de fichiers terminés dont les empreintes correspondent sont réutilisés. Un calcul interrompu en cours de diffusion recommence son étape. Si un `dual.npz` complet existe, il peut être récupéré directement. Les modifications de scène doivent être enregistrées dans le projet pour survivre à la fermeture de l’éditeur.

Pour un serveur Linux, installer MeshShade avec CMake et rendre le répertoire `bin` accessible dans le PATH de la session SSH non interactive. Installer sur le serveur les composants des étapes distantes. Configurer un alias SSH fiable et sa clé d’hôte, puis définir `MESHSHADE_AI_SSH` sur le poste client. Vérifier que la connexion fonctionne en mode non interactif. Cocher **SSH peer** uniquement si le transfert des fichiers d’entrée vers cette machine est voulu.

Le client invoque `meshshade-reconstruction-peer` sur l’alias configuré. Le protocole utilise des flux binaires avec contrôle SHA-256, limités à 1 Gio par fichier. Les résultats restent dans le dossier local et dans `remote` du stockage du serveur. Aucun serveur HTTP n’est ouvert. La reprise locale, les éditions, la cuisson native, la finition et Shaderixel restent sur le poste. Un notebook Colab sans accès SSH peut continuer à échanger des fichiers NPZ manuellement.

## Exemple Python

```python
from meshshade_sdk import Client

with Client("meshshade-cli") as app:
    print(app.invoke("ai.hardware.inspect"))
    print(app.invoke("ai.components.list"))
    # Utiliser les composants installés depuis le panneau.
    result = app.decode("arche.png", "work/arche", seed=42, resolution=512, size_m=6)
    high = result["steps"][-1]["result"]["id"]
    print(app.invoke("mesh.analyze_topology", id=high))
    app.invoke("mesh.surface.save", id=high, path="work/arche/revision-01.msf")
```

`Client.reconstruction` accepte jusqu’à 32 étapes. Une valeur d’argument peut référencer `$previous.id`, `$previous.output`, `$previous.surface` ou un résultat antérieur comme `$steps/3/result/maps/normal`. Chaque édition validée a son propre historique. Un contrôle négatif arrête la suite et conserve les étapes déjà réalisées.

Pour finir un maillage déjà inspecté, utiliser `app.project_low(high, "work/arche", faces=30000, resolution=1024, reference="detourage.png", seed=42)`. Sans le paramètre `reference`, cette fonction s’arrête après la reprojection. Lire le champ `ok` avant d’utiliser `output`. La comparaison accepte un angle de vue en radians, par exemple `app.compare_reference(high, "arche.png", "work/arche", view={"yaw": 0.1, "pitch": 0.12})`. Le cadrage automatique conserve la direction de la caméra en l’absence de ces options.

## Vérification

Les tests CTest s’exécutent hors ligne. Pour exercer le pilote AL03, la transmission entre processus, le lot FA16 et la reprojection sur les données locales, exécuter `python -B tests/reconstruction_integration.py CHEMIN_CLI DOSSIER_ALIEN_TRELLIS DOSSIER_TRAVAIL --bake`. Ajouter `--generate` uniquement sur un hôte équipé de TRELLIS et du détourage. Le test ne lance pas Shaderixel et n’installe aucun modèle.

Avec `--bake --generate --passage`, le test de l’arche FA13 mesure un passage centré de 3,80 m sur 2,25 m dans le repère du décodeur. Si des triangles le traversent, le scénario protège la crête et décale chaque appui de 0,63 m vers l’extérieur. Il vérifie le passage avant la cuisson et après réouverture de la version à 8 000 triangles. Cette modification augmente la largeur totale. Les dimensions et les déplacements appartiennent au scénario de test et ne s’appliquent pas aux autres pièces.

Le dépliage contrôle la somme des angles autour de chaque sommet UV. Si elle dépasse un tour complet ou si un triangle est aplati, MeshShade réessaie avec des îlots plus petits. Le nombre d’essais figure dans `unwrap_attempts`. La cuisson conserve son propre contrôle des recouvrements.
