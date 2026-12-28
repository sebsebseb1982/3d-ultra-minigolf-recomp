# Développement

Détails techniques du projet : sources vérifiées, avancement, commandes et
organisation du code. Pour jouer, voir le [README](../README.md) ; pour
contribuer, [CONTRIBUTING.md](../CONTRIBUTING.md). Les commandes se lancent
depuis la racine du dépôt.

## Sources vérifiées

Les empreintes sont épinglées dans `tools/minigolf/release.py` :

| Entrée | SHA-256 |
|---|---|
| ISO 1.0 | `6ed424c875f35761c50e58b2f187626d328b19d6054e8e302c9345d20a21d1df` |
| EXE 1.0 | `d287abcbaea97a4d425319c18c5e312fbbbb40cc5d38bd0c35813c22bb161bc2` |
| EXE 1.1 | `d2a40f730ebe1b7b76d5dbbedd9cf10b5df52d22149451162ecd568421fc876c` |
| `MAIN.RBX` 1.0 | `a0a0ee6c83a03d077a1706721ecf44961da9f1c4e01da23984a11bce1646083b` |
| `MAIN.RBX` 1.1 | `66dc24937c410840887786452b9683f8e347688998dd5999716cd43b5f106755` |
| EXE 1.0 français | `611ecf32815818b7f46f2c0807f9abb840dfae3279ebdbfae3206ddb4b686666` |
| `MAIN.RBX` 1.0 français | `5a203992d2e99a76fd9bbdf3d74d8a1c00976f6ad0d5d271ddedbfe1b60104a4` |
| `MGPAT11.EXE` | `9ac281f75c949e108a9fd8258ee9bd60d9b2b10a604cc8962934cbc87bb745c0` |

L'EXE patché à analyser est `patched-game-1.1/MINIGOLF/MINIGOLF.exe` (ou la
copie `MINIGOLF-v1.1.EXE`). Celui à la racine du dossier patché est encore un
EXE 1.0.

Le CD français est vérifié s'il existe dans `iso/3D Ultra MiniGolf (FR).iso`, ou
avec `--french-iso`. Son image n'est pas épinglée : c'est un CD mixte, avec des
pistes audio, dont la piste de données n'est pas coupée partout au même secteur.

## Éditions du jeu

Le portage joue l'anglais 1.1 et le français 1.0. `inspectGameData`
(`src/core/data_locator.cpp`) les reconnaît à la taille de leurs fichiers.
Presque tout ce qui change est lu dans ces fichiers ; le reste, écrit dans le code
de chaque programme, est réuni dans `src/ui/edition.cpp` :

- noms des DLX et de la ressource du menu (`APPMENU`, `APPMENUFRE`) ;
- nom par défaut des joueurs, format des dates et dates des rangs libres ;
- adresses des textes du programme (options du joueur, messages du générique) ;
- places des boutons redessinés ;
- « Partie rapide », que la 1.1 a remplacée par le jeu en réseau.

Pour essayer l'édition française sans l'installer :

```sh
python tools/extract_iso.py "iso/3D Ultra MiniGolf (FR).iso" analysis/game-fr-1.0
./build/Release/minigolf.exe --play analysis/game-fr-1.0
```

## Ce qui est déjà implémenté et testé

- Inventaire et hash d'un dossier ou d'une ISO9660 sans montage :
  `tools/inventory.py` ; vérification des versions : `tools/verify_release.py`.
- Extraction atomique no-replace de `/MINIGOLF` depuis l'ISO avec manifeste
  SHA-256 : `tools/extract_iso.py`. Collision de manifeste, liens cassés,
  collisions de noms et suffixe Joliet `;1` sont couverts par les tests. Les
  54 fichiers extraits correspondent à la v1.0 ; le patch n'est jamais exécuté.
- Inventaire PE/COFF statique et extraction de strings avec offsets :
  `tools/pe_info.py`, `tools/strings.py`.
- Export Ghidra headless reproductible : `tools/decompile.py` et
  `tools/ghidra/DecompileAll.java`. **1 622 fonctions ont été exportées sans
  échec** dans `analysis/decompilation/minigolf-v1.1-full/`. Ce pseudocode est
  local, ignoré par Git, et **n'est pas du C recompilable**. Un second export et
  le projet annotable sont conservés dans `analysis/ghidra-minigolf-v1.1/`.
- Index `tools/map_source_modules.py` : **47 fonctions / 54 références / 19
  sources**, avec lignes d'assertion dans `analysis/source-module-functions.json`.
- Lecteur/extracteur RBX borné, CP1252, anti-traversal, anti-chevauchement,
  hashes streaming et mode strict. Les **20 archives / 3 725 ressources**
  passent le mode strict.
- Parseur WAX et décodeur ADPCM Sierra vers WAV PCM16. Les 89 valeurs de la table
  correspondent à l'EXE et les 45 WAX de `main.rbx` correspondent à un décodeur
  indépendant sur 2 886 894 échantillons ; SoX externe et multicanal restent à valider.
- Inspection DLX et conversion DIB→BMP : 31 dialogues, 30 blocs de strings et
  147 bitmaps validés et rouverts avec Pillow sans erreur.
- Sprites BMX : les **16 762 entrées** des 20 archives se décodent en Python et
  en C++ avec des CRC32 identiques (LZO1X, RLE, sprites vides et cartes de
  profondeur). Export PNG avec la palette de chaque parcours : `tools/bmx.py`.
- Bibliothèque native `minigolf_core`, premier module `minigolf_engine`
  (`ResourceManager`) et outil `minigolf-data`. L'ordre original `""`, `Data\`,
  `MAIN.RBX` est reproduit (3 sources), avec initialisation transactionnelle,
  refus des collisions de casse et lecture des vrais `PUTTERS.TXT`/`BALLS.RAW`.
- **Le jeu** : 18 trous, entraînement et parcours supplémentaires, physique de la
  balle, interpréteur des scripts, caméras, *Easy Putt* et *True Putt*, un à
  quatre joueurs, les trois règles (*Normal*, *Hole-by-Hole*, *Race*), tous les
  menus, tableaux de scores, meilleurs scores, réglages, barre de menus,
  « À propos » et générique, sons, musique et films.
- Visionneuse `minigolf --view`, qui montre un parcours sans en jouer les scripts.
- Couche SDL2 et smoke test framebuffer 640×480, avec format `ABGR8888` validé
  par relecture `SDL_GetRGBA`. Build Windows/Visual Studio réussi ; **13/13 CTest**.
- Cross-build Linux x86_64 des cibles non graphiques réussi avec
  `tools/linux/build.py` ; ELF x86-64 et GLIBC 2.17 maximum, mais **aucun
  exécutable Linux n'a été lancé sur cette machine Windows**.
- Cross-build Zig `aarch64-linux-gnu.2.28` du jeu complet réussi : SDL2 du
  système (2.0.12 ou plus), GLIBC 2.27 au maximum, binaires strippés sans chemin
  de build. Un build local a été essayé sur une console sous muOS
  (voir `VALIDATION.md`).
- Générateur de package PortMaster (`rtr: false`, car il faut y copier les fichiers
  du jeu) ; il lance le jeu et ne contient aucun fichier original.
- Diagnostic des prérequis REA avec `tools/rea.py doctor` ; le provider REA
  7.1.0 est bloqué par Node/Ghidra et l'absence de `javac`. `run` refuse toute
  commande tant que le diagnostic global n'est pas vert, sans affecter l'export
  Ghidra direct.

## Ajouts du portage

Tout ce que l'original n'a pas est désactivé dans la version « originale »
(`Enhancements::inUse`, `src/game/enhancements.cpp`) : ses images y sont identiques.

- **Joueurs de l'ordinateur** (`src/game/computer_player.cpp`). L'ordinateur essaie
  ses coups dans une copie du parcours (`Rehearsal`), pour un instant à venir, puis
  joue exactement à cet instant : moulins et ascenseurs sont donc pris en compte. Un
  coup qui n'entre pas est jugé avec une carte des coups restants (`CourseMap`). Le
  niveau règle le nombre d'essais et les erreurs de direction et de force.
- **Cartes des parcours** (`src/game/known_course_maps.cpp`), faites à l'avance en
  jouant au hasard depuis chaque endroit atteignable. À refaire si la physique
  change ; un parcours inconnu est exploré pendant la partie.
- **Rotation fluide du club** (`Settings::preciseAim`, `Simulation::aimDirection`).
  L'original vise un point à 25 pixels de la balle, arrondi au pixel : le club et le
  coup tournent par crans, jusqu'à 3,3°. L'ajout garde les décimales, y compris celles
  de la souris dans une fenêtre agrandie (`Mouse::offsetX`) et du stick de la manette.
- **Balle retenue par des objets mobiles** (`Settings::freeHeldBalls`, `Simulation::bounce`).
  L'original dégage une balle prise dans un objet mobile en ignorant cet objet, un seul à
  la fois. Entre les deux battants de la porte de *Jungle*, qui s'arrête après le premier
  coup, la balle ne peut donc plus partir. L'ajout les ignore tous, mais seulement quand
  les essais de l'original ont échoué. Il n'a pas d'interrupteur.
- **Musique du CD** (`src/engine/cd_music.cpp`). L'original demande au lecteur la piste
  de sa table (`0x4578d8`, `0x44c6c0` en français), et ne joue le MIDI que si elle manque.
  Le portage lit la piste dans une image `.cue`/`.bin` du dossier des données et la garde
  en mémoire. Le choix entre CD et MIDI est un ajout (`Enhancements::cdMusic`).
- **Panneau des améliorations** (`src/ui/signs.cpp`). Il est peint à l'exécution avec
  les images des préférences (panneau, interrupteurs, ampoule) et la police
  `MGFONT1.TTF` du jeu : le dépôt ne contient donc aucune de ses images, et les textes
  suivent la langue. Un texte trop long est resserré, puis réduit.
- **Enseigne du joueur** (`paintSkillSign`, même fichier), plantée dans le trou de la
  fenêtre des noms : turquoise pour une personne, orange pour l'ordinateur, avec autant
  d'ampoules allumées que son niveau.
- **Fenêtres du portage** (`Lawn`) : choix de la version, recherche des mises à jour et
  installation. Elles sont faites du ciel et de la pelouse de la fenêtre des noms, avec
  plus de rangées si le texte est long ; leurs boutons sont des enseignes. Pendant un
  téléchargement, une balle roule vers le trou.
- **Annonce d'une mise à jour** (`paintUpdateSign`) : une enseigne sur le titre du menu
  principal.
- **Jeu en réseau** (`src/network/`, fenêtres dans `src/ui/network_menus.cpp`), sans
  rapport avec le protocole d'origine.
  - Chaque ordinateur joue toute la partie. Celui du joueur dont c'est le tour envoie
    ses images (`Frame` : entrées, ticks, réglages utiles), que les autres rejouent
    environ 90 ms plus tard. Les règles désignent le joueur suivant : rien n'est négocié.
  - Une somme de contrôle de l'état est comparée à chaque image ; si elle diffère, la
    partie s'arrête avec un message.
  - Le jeu doit donc rester **déterministe**. Ce qui dépend de l'ordinateur ne doit pas
    changer la simulation, sauf à passer par `Frame` : `SceneLog` pour ce que voit la
    caméra, `Settings::sameSounds` pour les scripts qui attendent la fin d'un son.
  - `Room` : l'hôte relaie tout en TCP (port 19970, quatre membres), dans un fil séparé.
    `Browser` : recherche des parties en UDP sur le réseau local. Même version du
    portage, même édition et mêmes fichiers de parcours exigés.
  - Changer un message ou la simulation demande une nouvelle version du portage : c'est
    elle qui garantit que tous jouent la même chose.
- **Mises à jour** : `src/core/release.cpp`, `update_checker.cpp` et
  `self_update.cpp`, repris de crusader-no-remorse-decomp. Sur console, l'archive est
  celle de PortMaster ; le lanceur, hors du dossier du jeu, n'est pas remplacé.
- **Langues** : `src/core/translation.cpp` ; voir [TRANSLATING.md](TRANSLATING.md).

```powershell
# Coups moyens de chaque niveau, sur tous les parcours ou sur ceux qui sont nommés
.\build\Release\minigolf-data.exe computer-verify .\patched-game-1.1\MINIGOLF 2
.\build\Release\minigolf-data.exe computer-maps .\patched-game-1.1\MINIGOLF src\game\known_course_maps.cpp
python tools/update_languages.py
# Trois ordinateurs imités, reliés par de vraies connexions, sur tous les parcours ou certains
.\build\Release\minigolf-data.exe network-verify .\patched-game-1.1\MINIGOLF WINDMILL
```

Pour essayer le vrai jeu en réseau sur un seul PC, lancer deux instances avec des
`--user-directory` différents, puis rejoindre `127.0.0.1`. Dans un fichier `--script`,
l'action `pace` garde la cadence réelle, sans quoi les deux instances n'avancent pas
ensemble.

## Commandes

### Préparer Python et vérifier les sources

Windows PowerShell :

```powershell
python -m venv .venv
.venv\Scripts\python -m pip install -r tools/requirements-analysis.txt -r tools/requirements-portmaster.txt
.venv\Scripts\python tools/verify_release.py
.venv\Scripts\python -m unittest discover -s tests -v
```

Linux/macOS :

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r tools/requirements-analysis.txt -r tools/requirements-portmaster.txt
python tools/verify_release.py
python -m unittest discover -s tests -v
```

CMake respecte `Python3_EXECUTABLE` et utilise le `.venv` seulement si aucun
interpréteur n'est trouvé. Pour imposer celui du projet sous PowerShell, quoter
l'argument complet :

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DMINIGOLF_PYTHON_EXECUTABLE=$PWD\.venv\Scripts\python.exe"
```

Le test `python-deps` échoue si les versions épinglées sont absentes ; les tests
ne sont plus silencieusement ignorés. Sous Linux, le chemin équivalent est
`-DMINIGOLF_PYTHON_EXECUTABLE=$PWD/.venv/bin/python`.

### Compiler et tester sur Windows

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\minigolf-data.exe check-data .\patched-game-1.1
.\build\Release\minigolf-data.exe resource-smoke .\patched-game-1.1\MINIGOLF
.\build\Release\minigolf.exe --smoke-test --frames 60
```

### Icône des programmes

La balle verte de `src/platform/icon.ico` est un dessin du projet, pas une image
du jeu ; elle peut donc être publiée. `minigolf.exe` et `minigolf-data.exe` la
contiennent, de 16 à 256 pixels. Pour la redessiner, modifier puis lancer :

```powershell
python tools/make_icon.py
```

Sous Linux, un programme n'a pas d'icône : la fenêtre du jeu prend celle du
`MINIGOLF.EXE` du joueur.

### Voir un parcours

```powershell
.\build\Release\minigolf.exe --view .\patched-game-1.1 BIGSHOE
```

Flèches gauche/droite : caméra ; M : modèles ; Espace : pause ; Échap : quitter.
À la manette : croix directionnelle, A, B et Start. Autres parcours : `BUGS`,
`DINOSAUR`, `FAIRYLND`, `FORT`, `HAUNTEDH`, `JUNGLE`, `LITEHOUS`, `LOSTMINE`,
`MOONBASE`, `MOONCRAT`, `NEPTUNES`, `PRACTICE`, `ROCKET`, `SAWMILL`, `SNOWMAN`,
`VOLCANO`, `WACKYTIM`, `WINDMILL`. `--screenshot` écrit la dernière image dans un
nouveau fichier BMP.

### Exporter des sprites en PNG

```powershell
$jeu = ".\patched-game-1.1\MINIGOLF"
.venv\Scripts\python tools/bmx.py export $jeu\DATA\BIGSHOE.RBX analysis\bigshoe --resource BIGSHOE.062 --exe $jeu\MINIGOLF.exe
```

La palette du parcours est lue dans le RMP de l'archive. Aucun fichier existant
n'est remplacé. Ces images restent des assets du jeu : ne pas les committer.

### Compiler et tester sur Linux

Installer un compilateur C++20, CMake, Ninja et, si possible, `libsdl2-dev`.
À défaut, CMake télécharge et compile SDL 2.32.10 avec un hash épinglé.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/minigolf-data check-data ./patched-game-1.1
./build/minigolf-data resource-smoke ./patched-game-1.1/MINIGOLF
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy ./build/minigolf --smoke-test --frames 2
```

### Vérification cross Linux x86_64 (compilation seule)

```sh
python tools/linux/build.py
python tools/portmaster/inspect_elf.py build-linux-x64-zig/minigolf-data --expected-machine x86_64
```

Cette commande ne lance pas les binaires produits. Pour les tests d'exécution,
utiliser un vrai host Linux ou le job `linux-x64` de `.github/workflows/ci.yml`.

### Relancer l'export Ghidra

Le répertoire de sortie doit être nouveau :

```sh
python tools/decompile.py --output analysis/decompilation/run2
# Ou conserver un projet annotable dans l'interface Ghidra :
python tools/decompile.py --output analysis/decompilation/run3 --keep-project analysis/ghidra-run3
```

Ajouter `--parameter-id` pour retrouver les arguments passés dans les registres
(`__fastcall`, `__thiscall`) : l'export est plus lent, mais les appels deviennent
lisibles.

`GHIDRA_INSTALL_DIR` ou `--ghidra` permet de sélectionner l'installation. Le
script vérifie le SHA-256 avant/après et ne lance jamais le jeu. Les deux
répertoires de sortie doivent être nouveaux.

### Cross-compiler et packager pour PortMaster

```sh
python tools/portmaster/build.py
python tools/portmaster/inspect_elf.py build-portmaster/minigolf --require-sdl --require-stripped
python tools/portmaster/inspect_elf.py build-portmaster/minigolf-data --require-stripped
python tools/portmaster/package.py
```

Le packaging exige le `build-info.json` généré par `build.py` et vérifie ses
hashes, le strip, les chemins et les licences du runtime statique. Le ZIP produit
dans `dist/` lance le jeu avec les fichiers copiés dans
`ports/3d-ultra-minigolf/data/`. Ses images sont provisoires : les remplacer par
de vraies captures avant de le soumettre à PortMaster. Le stub SDL utilisé
pour l'édition de liens n'est jamais inclus. Les entrées sont triées, datées à
l'epoch ZIP et dotées de permissions explicites : deux packages des mêmes
binaires sont identiques. Les builds PortMaster strippent
les exécutables au link, partagent le cache global uniquement dans `.tools/` et
garder un cache local par build ; `--keep-symbols` et `--allow-symbols` sont
réservés à un usage debug explicite.

## Organisation

- `src/core/` : formats et données, sans SDL ;
- `src/engine/` : moteur indépendant de la plateforme, ressources, scènes et rendu ;
- `src/game/` : règles, physique, scripts, scores et réglages ;
- `src/network/` : parties en réseau, sans SDL ;
- `src/ui/` : menus, dialogues et tableaux, sans SDL ;
- `src/platform/` : SDL2, présentation, entrées et audio ;
- `tools/` : inventaire, analyse, extracteurs et builds ;
- `tools/portmaster/` : toolchain Zig, inspection ELF, lanceur et package ;
- `tests/` : tests synthétiques, plus des tests réels optionnels ignorés si les assets sont absents ;
- `analysis/`, `decompilation/`, `iso/`, `patched-game-1.1/` : locaux et exclus
  de Git.

Voir [RECONSTRUCTION.md](RECONSTRUCTION.md) pour la méthode,
[FORMATS.md](FORMATS.md) pour les formats déjà établis et
[VALIDATION.md](VALIDATION.md) pour le rapport de tests complet.
