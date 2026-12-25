# Méthode de reconstruction

## Principe

REA et Ghidra fournissent des observations et du pseudocode, pas le projet
source original. Chaque module reconstruit doit être relu contre l'assembleur,
ses appelants/appelés, ses xrefs et les octets, puis testé séparément. Les
fichiers `.c` produits dans `analysis/decompilation/` sont des notes de travail,
pas des sources à ajouter au build.

## Preuves disponibles

- PE32 x86 natif, image base `0x00400000`, entrée `0x00447120`, linker 3.10
  (très probablement Visual C++ 4.1), CRT statique, pas de PDB ni symbols COFF.
- 1 622 fonctions dans `analysis/decompilation/minigolf-v1.1-full/functions.json`.
- 19 chemins de sources dans les assertions. Les offsets ci-dessous sont des
  **offsets fichier**, pas des adresses virtuelles :

| Offset | Source |
|---|---|
| `0x00055770` | `Io/Resource.cpp` |
| `0x00055978` | `Multi/packet.cpp` |
| `0x00055b8c` | `Graph/Bmp.cpp` |
| `0x00055bb4` | `Io/Resblock.cpp` |
| `0x00055c80` | `Sim/player.cpp` |
| `0x00055cbc` | `Sim/Camera.cpp` |
| `0x00055cf0` | `Sim/Anim.cpp` |
| `0x00055d9c` | `Sim/script.cpp` |
| `0x00055de8` | `Sim/Model.cpp` |
| `0x00055fbc` | `Noise/cdrb.cpp` |
| `0x00056950` | `Multi/NET_DPlay.cpp` |
| `0x00056a74` | `Noise/midi.cpp` |
| `0x00056c60` | `Main/App.cpp` |
| `0x00056d8c` | `Sim/Ball.cpp` |
| `0x00056dc8` | `Misc/Input.cpp` |
| `0x00057d38` | `Pack/Unpack.cpp` |
| `0x00057efc` | `Sim/Hole.cpp` |
| `0x00057fc8` | `Graph/Dirty.cpp` |
| `0x000585fc` | `Sim/Putter.cpp` |

- Chargement dynamique prouvé de `DDRAW.DLL`, `DSOUND.DLL`, `DPLAYX.DLL`,
  `WING32.DLL`, `SierraNW.dll` et `SNWValid.dll`. Pas de preuve de Direct3D ou
  DirectInput dans l'EXE principal.
- RTTI ancien MSVC pour `GFXDDSurface`, `GFXSurface`, `GFXMemSurface`,
  `GFXSubSurface`, `GFXCDSSurface` et `AssertException`.

## Cycle de travail par module

1. **Choisir un périmètre petit** : par exemple l'ouverture d'un RBX dans
   `Resource.cpp`, pas « tout le renderer ».
2. Dans `functions.json`, repérer les fonctions qui référencent les strings,
   constantes magiques et imports concernés. Conserver adresses VA et offsets
   fichier distincts.
3. Lire le pseudocode **et** les instructions. Reconstituer prototypes,
   conventions d'appel, structures globales et effets de bord.
4. Écrire du C++ maintenable dans `src/engine/`, sans copier aveuglement les
   noms `FUN_...` ni les artefacts du décompilateur.
5. Ajouter des tests synthétiques dans `tests/`. Pour les fonctions pures,
   comparer un vecteur d'entrées/sorties avec l'original dans un environnement
   Windows 95 isolé et autorisé. Un échantillon ne prouve pas l'équivalence
   générale.
6. Documenter les inconnues et ne pas avoir le module comme « terminé » tant
   que son appelant réel ne l'utilise pas.

## Ordre recommandé

1. `Resource` / `Resblock` / `Unpack` : chargement RBX/DLX et décompression.
2. `Bmp` / `Dirty` puis formats BMX/FNX/RMP : afficher une ressource simple.
3. `App` et `Input` : boucle, états et entrée SDL2.
4. `Model`, `Ball`, `Hole`, `Putter`, `Camera`, `Anim` : scène et physique.
5. `script` : VM CS et scripts de parcours.
6. `cdrb`, `midi`, AVI : audio et cinématiques.
7. `packet`, `NET_DPlay` : non reconstruits, car liés à DirectPlay et au défunt SIGS. Le
   jeu en réseau du portage (`src/network/`) est un ajout, avec son propre protocole.

## Premier module C++ reconstruit

`src/engine/resource.cpp` réécrit le principe de recherche documenté par
`FUN_00401920`, `FUN_00401a30`, `FUN_0040c5c0` et `FUN_0040c6e0` :

- dix sources d'entrée au maximum, évaluées dans l'ordre ;
- sources sans point = préfixes de fichiers libres ;
- sources avec point = archives RBX recherchées dans les préfixes fournis ;
- directory triée et recherche binaire ASCII insensible à la casse ;
- premier résultat trouvé gagnant, erreur explicite si tout est absent.

Les tables originales à `0x457be0`/`0x457c08` confirment l'ordre `""`, `"Data\"`,
`"MAIN.RBX"`, puis la recherche dans `"Data\"` et enfin
`"C:\SIERRA\MINIGOLF\DATA\"`. Le smoke test portable utilise ces trois sources ;
le second préfixe absolu historique désigne le même répertoire une fois rattaché
à la racine de données. L'initialisation est transactionnelle et les collisions
de chemins insensibles à la casse sont refusées au lieu d'écraser une entrée.

Le code utilise des `vector` RAII et une racine de données relative au lieu des
mappings Win32 et chemins absolus. Il ne prétend pas encore reproduire les
allocations globales, les assertions ou tous les appelants originaux. Les tests
`resource_tests.cpp` et la commande `minigolf-data resource-smoke` vérifient le
comportement sur données synthétiques et sur le vrai `MAIN.RBX`.

L'index utilisé pour choisir ce périmètre est régénérable avec :

```sh
python tools/map_source_modules.py \
  --decompilation analysis/decompilation/minigolf-v1.1-full \
  --output analysis/source-module-functions.json
```

## Décodage des sprites

`src/core/lzo.cpp` et `src/core/bmx.cpp` réécrivent `FUN_00425d80`,
`FUN_00444270` et la lecture RLE de `FUN_0040a5b0` ; voir `docs/FORMATS.md`. Le
code original ne vérifie aucune borne : la version C++ rejette les flux
tronqués, les tailles incohérentes et les lignes trop longues.

## Affichage d'une scène

- `src/engine/scene.cpp` : tables de caméras, modèles et vues du CS ;
- `src/engine/screen.cpp` : image 640×480 en 8 bits et profondeur 16 bits
  (`FUN_00421dc0`, `FUN_00431278`, `FUN_0040a5b0`) ;
- `src/engine/course.cpp` : ressources et palette d'un parcours, puis rendu
  (`FUN_004224e0`, `FUN_00421ea0`) ;
- `src/platform/course_viewer.cpp` : visionneuse `minigolf --view`.

La visionneuse n'est pas le jeu. Sans les scripts, elle ne sait pas quels modèles sont
visibles : elle montre tous ceux qui ont une vue pour la caméra courante et fait
défiler leurs états à un rythme arbitraire (environ 10 par seconde). Les modèles
communs à toutes les caméras sont masqués, leur position dépendant du jeu.

## Le jeu

Les commentaires du code citent les fonctions d'origine (`FUN_…`) dont chaque
partie est tirée.

- `src/game/course_data.cpp`, `script.cpp` : contenu d'un CS et ses scripts ;
- `src/game/simulation.cpp`, `ball.cpp`, `collision.cpp`, `geometry.cpp`,
  `putter.cpp`, `course_view.cpp` : balle, collisions, frappe et caméras ;
- `src/game/match.cpp` : tours, règles et scores ;
- `src/game/course_renderer.cpp` : image d'un parcours en cours de jeu ;
- `src/ui/` : dialogues, tableaux, barre de menus et générique. Les textes,
  images, menus et dédicaces cachées sont lus dans les fichiers du jeu ;
- `src/platform/application.cpp` : enchaînement des écrans et boucle de jeu.

L'original calcule sur la pile x87. Les arrondis au format `float` sont placés
comme dans son code, et la fusion des multiplications et additions est interdite
(`-ffp-contract=off`) pour que les trajectoires soient les mêmes partout.

## Format de pixel SDL

Le framebuffer empaquette chaque entier comme `0xAABBGGRR` (A, B, G, R du bit de
poids fort au bit de poids faible). La texture utilise donc
`SDL_PIXELFORMAT_ABGR8888`, et non `RGBA8888`. `tests/sdl_pixel_tests.cpp`
vérifie `(R,G,B,A) = (12,34,56,78)` → `0x78563412`, puis relit les quatre canaux
avec `SDL_GetRGBA`.

## REA sur cette machine

L'export Ghidra direct a été utilisé avec succès. Le provider REA 7.1.0
documente des prérequis plus récents que ceux actuellement détectés :

- Node.js 24.14.0, alors que REA demande 24.22.1+ dans la branche 24 ;
- Ghidra 12.1.4, alors que le provider Windows courant demande 12.2+ ;
- Java 21 convient à ce Ghidra 12.1.4, mais `javac` est absent : le JDK complet
  est donc bloqué. Les bornes Java sont comparées par version majeure et `run`
  refuse toute commande tant que le diagnostic global n'est pas vert. Il faudra
  revérifier la plage Java de la future installation 12.2.

Le rapport actuel est généré par `python tools/rea.py doctor --output
analysis/rea-doctor.json`. Il ne faut pas contourner ces vérifications. Pour
utiliser REA ensuite, installer des versions compatibles dans `.tools/`, configurer
`GHIDRA_INSTALL_DIR`, `JAVA_HOME`, `REA_ANALYSIS_PROVIDER=ghidra`, puis lancer
`rea doctor --provider ghidra --json` avant une petite requête `decompile`.
Sous Windows, le provider P0 est expérimental et en lecture seule ; une session
MCP unique évite de répéter les imports à froid.
