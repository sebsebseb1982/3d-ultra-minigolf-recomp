# 3D Ultra Minigolf — reconstruction native SDL2

**État : fondations techniques fonctionnelles, pas un port jouable.** Le projet
vise une réimplémentation C++20/SDL2 de la version **1.1** pour Windows, Linux,
puis un package AArch64 PortMaster pour RG40XX H. Le moteur de jeu, la physique,
le rendu des formats propriétaires, la VM de scripts et le multijoueur restent à
reconstruire.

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
- **Affichage des 19 parcours** dans une fenêtre SDL2 : fond, sprites animés,
  palette et tampon de profondeur, depuis chaque caméra. C'est une visionneuse :
  les scripts qui animent réellement le jeu ne sont pas encore interprétés.
- Couche SDL2 et smoke test framebuffer 640×480, avec format `ABGR8888` validé
  par relecture `SDL_GetRGBA`. Build Windows/Visual Studio réussi ;
  **8/8 CTest** et **185 tests Python**
  passent (deux skips symlink).
- Cross-build Linux x86_64 des cibles non graphiques réussi avec
  `tools/linux/build.py` ; ELF x86-64 et GLIBC 2.17 maximum, mais **aucun
  exécutable Linux n'a été lancé sur cette machine Windows**.
- Cross-build Zig `aarch64-linux-gnu.2.28` réussi. Binaires strippés de
  432 472 / 497 552 octets : inspection ELF par segments avec `PT_INTERP`,
  `RUNPATH` vide, zéro section debug,
  SDL2 système, pas de `libstdc++`, symboles **GLIBC 2.17** uniquement et aucun
  chemin de build résiduel. Deux builds indépendants ont produit les mêmes hashes
  (`e33c5c02…ca3d5` et `4af5eced…f4e4`). **Aucun test sur RG40XX H n'a encore été effectué.**
- Générateur de package PortMaster explicitement **WIP smoke test**
  (`rtr: false`, `exp: true`), sans assets originaux.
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
dans `dist/` lance uniquement un test SDL de 300 frames. Il ne
faut pas le soumettre à PortMaster comme un jeu terminé. Le stub SDL utilisé
pour l'édition de liens n'est jamais inclus. Les entrées sont triées, datées à
l'epoch ZIP et dotées de permissions explicites : deux packages consécutifs avec
les mêmes binaires ont produit le même SHA-256 : `3af1434c21e8c261289ad5860459ebc4e475057436739beb6f96f783c35bd4b7`
pour les 20 entrées actuelles. Les builds PortMaster strippent
les exécutables au link, partagent le cache global uniquement dans `.tools/` et
garder un cache local par build ; `--keep-symbols` et `--allow-symbols` sont
réservés à un usage debug explicite.

## Organisation

- `src/core/` : formats et données, sans SDL ;
- `src/engine/` : moteur indépendant de la plateforme, ressources, scènes et rendu ;
- `src/platform/` : SDL2, présentation, entrées et audio ;
- `tools/` : inventaire, analyse, extracteurs et builds ;
- `tools/portmaster/` : toolchain Zig, inspection ELF, lanceur et package ;
- `tests/` : tests synthétiques, plus des tests réels optionnels ignorés si les assets sont absents ;
- `analysis/`, `decompilation/`, `iso/`, `patched-game-1.1/` : locaux et exclus
  de Git.

Voir `docs/RECONSTRUCTION.md` pour la méthode, `docs/FORMATS.md` pour les
formats déjà établis et `docs/VALIDATION.md` pour le rapport de tests complet.

## Limites et suite prioritaire

1. Décoder MOD et FNX et donner un sens aux dialogues/strings DLX extraits en
   octets bruts ;
2. Étendre `ResourceManager` à `Resblock`/`Unpack`, puis reconstruire `App`,
   `Bmp` et `Dirty` avec tests différentiels bornés ;
3. Reconstituer la VM CS (95 opcodes dans la plage observée), les scripts et la
   physique `Ball`/`Hole`/`Putter` ;
4. Brancher rendu, WAX, MIDI/AVI, entrées et manette sur SDL2 ;
5. Identifier le firmware exact de la RG40XX H et tester SDL2, contrôles,
   performances, stockage et sauvegardes sur l'appareil.

Le multijoueur SIGS historique dépend de services et DLL anciennes ; il ne sera
pas considéré comme fonctionnel sans une reconstruction et des tests séparés.

## Licence et données

Le code et la documentation du projet sont sous GPL-3.0-or-later ; voir
`LICENSE` et `THIRD_PARTY_NOTICES.md`. Cette licence ne couvre ni ne relativise
les droits de Sierra/Dynamix sur le jeu. Vous devez fournir vos propres fichiers.
Ne commitez ni ne redistribuez l'ISO, les exécutables originaux, les RBX/DLX,
les assets extraits ou le pseudocode généré.
