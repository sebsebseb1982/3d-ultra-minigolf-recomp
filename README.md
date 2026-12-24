# 3D Ultra Minigolf — reconstruction native SDL2

**État : jouable du début à la fin sous Windows.** Le projet réécrit en
C++20/SDL2 le moteur de la version **1.1**, à partir de l'étude de l'exécutable
d'origine, qui n'est jamais lancé. Il compile aussi pour Linux et pour la
console RG40XX H (PortMaster), où il **n'a pas encore été essayé**. Les fichiers
du jeu ne sont pas fournis.

## Jouer

```powershell
.\build\Release\minigolf.exe --play .\patched-game-1.1\MINIGOLF
```

Sans `--play`, le jeu est cherché dans le dossier courant puis dans celui du
programme. Les réglages (`MINIGOLF.INI`) et les meilleurs scores (`SCORES.BST`)
sont gardés dans le dossier de l'utilisateur, ou dans celui donné par
`--user-directory`.

| Option | Effet |
|---|---|
| `--fullscreen` | Plein écran ; Alt+Entrée pour changer en cours de jeu |
| `--no-intro` | Ni logo, ni films |
| `--synthesizer` | Synthétiseur intégré au lieu de la musique MIDI de Windows |
| `--seed N` | Mêmes tirages au hasard à chaque partie |
| `--script FICHIER` | Rejoue des actions pour les tests (voir `game_window.hpp`) |

Souris : comme l'original. En laissant le pointeur une seconde en haut de
l'écran, la barre de menus apparaît. Manette : sticks pour le pointeur, croix
pour les boutons des menus ou un réglage fin, A pour cliquer, X pour le clic
droit, B ou Start pour les options.

## Sources vérifiées

Les empreintes sont épinglées dans `tools/minigolf/release.py` :

| Entrée | SHA-256 |
|---|---|
| ISO 1.0 | `6ed424c875f35761c50e58b2f187626d328b19d6054e8e302c9345d20a21d1df` |
| EXE 1.0 | `d287abcbaea97a4d425319c18c5e312fbbbb40cc5d38bd0c35813c22bb161bc2` |
| EXE 1.1 | `d2a40f730ebe1b7b76d5dbbedd9cf10b5df52d22149451162ecd568421fc876c` |
| `MAIN.RBX` 1.0 | `a0a0ee6c83a03d077a1706721ecf44961da9f1c4e01da23984a11bce1646083b` |
| `MAIN.RBX` 1.1 | `66dc24937c410840887786452b9683f8e347688998dd5999716cd43b5f106755` |
| `MGPAT11.EXE` | `9ac281f75c949e108a9fd8258ee9bd60d9b2b10a604cc8962934cbc87bb745c0` |

L'EXE patché à analyser est `patched-game-1.1/MINIGOLF/MINIGOLF.exe` (ou la
copie `MINIGOLF-v1.1.EXE`). Celui à la racine du dossier patché est encore un
EXE 1.0.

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
  par relecture `SDL_GetRGBA`. Build Windows/Visual Studio réussi ; **11/11 CTest**.
- Cross-build Linux x86_64 des cibles non graphiques réussi avec
  `tools/linux/build.py` ; ELF x86-64 et GLIBC 2.17 maximum, mais **aucun
  exécutable Linux n'a été lancé sur cette machine Windows**.
- Cross-build Zig `aarch64-linux-gnu.2.28` du jeu complet réussi : SDL2 du
  système (2.0.12 ou plus), GLIBC 2.27 au maximum, binaires strippés sans chemin
  de build. **Aucun test sur RG40XX H n'a encore été effectué.**
- Générateur de package PortMaster marqué **WIP** (`rtr: false`,
  `exp: true`) tant qu'il n'a pas été essayé sur une console ; il lance le jeu et
  ne contient aucun fichier original.
- Diagnostic des prérequis REA avec `tools/rea.py doctor` ; le provider REA
  7.1.0 est bloqué par Node/Ghidra et l'absence de `javac`. `run` refuse toute
  commande tant que le diagnostic global n'est pas vert, sans affecter l'export
  Ghidra direct.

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
python tools/portmaster/package.py --allow-wip
```

Le packaging exige le `build-info.json` généré par `build.py` et vérifie ses
hashes, le strip, les chemins et les licences du runtime statique. Le ZIP produit
dans `dist/` lance le jeu avec les fichiers copiés dans
`ports/3d-ultra-minigolf/data/`. Ne pas le soumettre à PortMaster avant un essai
sur console. Le stub SDL utilisé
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
- `src/ui/` : menus, dialogues et tableaux, sans SDL ;
- `src/platform/` : SDL2, présentation, entrées et audio ;
- `tools/` : inventaire, analyse, extracteurs et builds ;
- `tools/portmaster/` : toolchain Zig, inspection ELF, lanceur et package ;
- `tests/` : tests synthétiques, plus des tests réels optionnels ignorés si les assets sont absents ;
- `analysis/`, `decompilation/`, `iso/`, `patched-game-1.1/` : locaux et exclus
  de Git.

Voir `docs/RECONSTRUCTION.md` pour la méthode, `docs/FORMATS.md` pour les
formats déjà établis et `docs/VALIDATION.md` pour le rapport de tests complet.

## Différences connues avec l'original

- **Jeu en réseau** (SIGS, DirectPlay) : absent, le bouton est grisé.
- **Aide** (`MGHELP.HLP`, « On-Line Manual ») : le format n'est pas affiché ; les
  boutons d'aide ne font rien.
- **Musique** : sous Linux et sur console, un synthétiseur simple remplace la
  carte son. La musique éventuelle du CD n'est pas lue.
- **Texte** : mêmes polices, mais les lettres sont dessinées et lissées par le
  projet et non par Windows. La barre de menus et « À propos » utilisent la police
  du jeu au lieu de celle du système.
- **Chargement** : la barre de progression du tableau est simulée, le chargement
  étant presque instantané.
- **The Incredible Machine** : dans nos simulations, la balle peut rester bloquée
  sur un tapis roulant. Le code relu semble faire de même, sans preuve.

L'original n'a jamais été exécuté pour ce projet. La fidélité repose sur la
lecture de son code et sur la comparaison avec le film `PUTTING.AVI`, qui montre
le vrai jeu : panneau d'options, putters, barre de puissance, ligne de visée, barre
de menus, *Lighthouse* et *Sawmill*. Le reste n'a pas de référence visuelle.

À faire : essai sur RG40XX H (manette, son, vitesse, sauvegardes), essai sous
Linux, écoute attentive de la musique.

## Licence et données

Le code et la documentation du projet sont sous GPL-3.0-or-later ; voir
`LICENSE` et `THIRD_PARTY_NOTICES.md`. Cette licence ne couvre ni ne relativise
les droits de Sierra/Dynamix sur le jeu. Vous devez fournir vos propres fichiers.
Ne commitez ni ne redistribuez l'ISO, les exécutables originaux, les RBX/DLX,
les assets extraits ou le pseudocode généré.
