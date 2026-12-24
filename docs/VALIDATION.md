# Rapport de validation local — 2026-12-24

## Périmètre

Validation effectuée sur Windows x64 avec Visual Studio 2022, CMake 4.1,
Python 3.12, Ghidra 12.1.4 et Zig 0.16.0. Aucun exécutable original du jeu n'a
été lancé. L'ISO est restée démontée et ses hashes sont inchangés.

**Le jeu n'est pas jouable.** Les résultats ci-dessous valent pour les outils,
les formats, le premier module moteur et les smoke tests de plateforme.

## Sources et décompilation

- `tools/verify_release.py` : tous les contrôles ISO/EXE/RBX 1.0 et 1.1 sont `ok`.
- ISO : 738 fichiers inventoriés ; extraction de `/MINIGOLF` : 54 fichiers,
  282 617 086 octets, hashes 1.0 confirmés. Publication no-replace, `lexists`
  sur lien cassé, collision de manifeste et suffixe Joliet `;1` testés.
- Ghidra : deux exports complets de **1 622 fonctions, 0 échec**.
- Projet annotable : `analysis/ghidra-minigolf-v1.1/project/Minigolf.gpr`.
- Index des assertions : 47 fonctions, 54 références, 19 sources, 52 lignes
  littérales ; rapport `analysis/source-module-functions.json`.

## Formats

- RBX : 20 archives, 3 725 entrées, mode strict OK ; directories triées.
- Ressources : 1 180 WAX, 2 461 BMX-like, 16 762 sprites, zéro erreur de
  structure dans `analysis/resource-inventory.json`.
- WAX : les 89 valeurs ADPCM correspondent exactement à l'EXE. Les 45 WAX de
  `main.rbx` correspondent à un décodeur indépendant sur 2 886 894 échantillons ;
  `77 74` produit `(13, 43, 81, 157)`. SoX externe et le multicanal restent ouverts.
- DLX : 31 dialogues, 30 blocs de strings, 147 DIB. Lecture `fstat` par blocs,
  détection de croissance et budget cumulatif de 256 Mio. Les 147 BMP produits
  ont été rouverts avec Pillow sans erreur, dont six images 640×480.
- BMX : les 16 762 entrées sont décodées, soit 15 446 images, 252 sprites vides
  et 1 064 entrées de profondeur (dont six vides). Les 545 « images » de 1280×480
  sont en fait les cartes de profondeur des fonds, que `verify` ne distingue pas.
  Chaque flux LZO produit exactement sa taille déclarée, chaque RLE compressé est consommé jusqu'au dernier octet et chaque
  carte de profondeur a la taille imposée par les pixels opaques de sa compagne.
  Les décodeurs Python et C++ donnent les mêmes CRC32 sur les 20 archives. Ils
  suivent la même lecture du désassemblage : ce n'est pas une comparaison avec
  l'exécutable original.
- Palettes : fond de *Big Shoe* et sprites de *Dinosaur* exportés en PNG et
  contrôlés visuellement ; aucune comparaison avec une capture du jeu.
- Scènes : `minigolf-data scene-verify` dessine les 19 parcours depuis leurs 545
  caméras, dans tous les états de leurs 388 modèles (17 988 images), sans
  référence manquante ni sprite hors écran. Huit captures de la visionneuse ont
  été contrôlées visuellement ; la fenêtre a été ouverte avec Direct3D.
- Aucun pixel n'utilise les couleurs réservées à Windows (1–9 et 246–255).

## Builds et tests

| Cible | Résultat | Limite |
|---|---|---|
| Windows x64, `build` | Compilation SDL2/core/engine réussie ; **8/8 CTest** | Pas de gameplay |
| Python | **185 tests, 0 échec**, deux skips symlink Windows | Tests DLX réels ignorés si assets absents |
| Linux x86_64, Zig | `minigolf-data`, `minigolf-core-tests`, `minigolf-resource-tests` compilés ; ELF x86-64, PT_INTERP et tous les namespaces lus, GLIBC 2.17 max | **Aucun binaire Linux exécuté** |
| Linux AArch64, Zig | `minigolf` et `minigolf-data` compilés et strippés (432 472 / 497 552 octets) ; inspection par segments, PT_INTERP présent, RUNPATH vide, zéro section debug, GLIBC 2.17 max | **Aucun test sur RG40XX H** |

Dépendances AArch64 de `minigolf` : `libSDL2-2.0.so.0`, `libc.so.6`,
`libpthread.so.0`, `libdl.so.2`. Pas de `libstdc++`. Le stub SDL de link n'est
pas inclus dans le package.

Le premier module C++ `ResourceManager` passe ses tests synthétiques et lit le
vrai `MAIN.RBX` avec les trois sources originales `""`, `Data\`, `MAIN.RBX` :
`PUTTERS.TXT` = 76 octets, `BALLS.RAW` = 179 712 octets. Le format pixel
`ABGR8888` est vérifié par `SDL_GetRGBA`.

## Package PortMaster

`dist/3d-ultra-minigolf-wip.zip` contient 20 entrées, passe `testzip()`, ne
contient aucun asset original et est marqué WIP/`rtr: false`. Deux générations
consécutives avec les mêmes binaires ont produit le même SHA-256 :

```text
3af1434c21e8c261289ad5860459ebc4e475057436739beb6f96f783c35bd4b7
```

Le package lance seulement un smoke test SDL de 300 frames. Il ne doit pas être
soumis comme un port terminé. `BUILD-INFO.json` et les licences Zig/libc++/
libc++abi/libunwind sont inclus ; les hashes du manifeste correspondent aux
binaires du ZIP.

## Reproductibilité et chemins de build

Un premier build avait réutilisé le cache Zig global et contenait des chemins
d'anciens projets dans ses informations de debug. Les builds utilisent maintenant
un cache global limité à ce projet, un cache local par build et le flag linker
`-Wl,--strip-all`. Les binaires
finaux ne contiennent plus les chaînes `build-portmaster`, `_work`, les chemins
du projet ou ceux du projet de référence. `package.py` refuse ces marqueurs et
exige zéro section debug / table des symboles, sauf option debug explicite.

Deux builds strippés indépendants (`build-portmaster/` et
`build-portmaster-review-2/`) ont produit des binaires strictement identiques :
`minigolf` SHA-256 `e33c5c020231b06627ec071bc46c1ea87d964c510d4450dc962cbada455ca3d5`
et `minigolf-data` SHA-256 `4af5eced224c7237753349b65d6bd2c00c879af5a02fb9135e1f5e325cf7f4e4`.
Ces builds précèdent le décodage des sprites et la visionneuse : leurs hashes ne
correspondent plus au code actuel, et le package n'a pas été régénéré. Le code
actuel compile pour AArch64 et passe les mêmes contrôles ELF.
Les ZIP produits depuis ces deux builds indépendants sont également identiques,
avec le SHA-256 `3af1434c21e8c261289ad5860459ebc4e475057436739beb6f96f783c35bd4b7`.

## Limites explicites

- Pas de runtime Linux natif disponible sur la machine (ni WSL ni Docker) ;
  seul le job CI Linux pourra confirmer l'exécution.
- Pas de firmware/RG40XX H testé : SDL système, manette, GPU, audio,
  performances et stockage restent à valider sur l'appareil.
- Moteur de jeu, formats MOD/FNX, VM CS, physique, MIDI/AVI et multijoueur
  non reconstruits.
- REA 7.1.0 est bloqué par Node 24.14.0, Ghidra 12.1.4 et l'absence de `javac` ;
  Java 21 est accepté par ce Ghidra et l'architecture AMD64 est valide. Le CLI
  `run` refuse désormais toute exécution tant que le diagnostic global est bloqué.
  L'export Ghidra direct reste fonctionnel.
- Le timestamp COFF inhabituel de `SIGSINST.EXE` signalé pendant l'analyse
  n'a pas été expliqué ; ne pas exécuter cet installateur sans vérification
  supplémentaire de provenance.

## Commandes principales

```sh
python tools/verify_release.py
python -m unittest discover -s tests -v
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
python tools/bmx.py verify patched-game-1.1/MINIGOLF/DATA/*.RBX
build/Release/minigolf-data.exe bmx-verify patched-game-1.1/MINIGOLF/DATA/*.RBX
build/Release/minigolf-data.exe scene-verify patched-game-1.1/MINIGOLF
python tools/linux/build.py
python tools/portmaster/build.py
python tools/portmaster/inspect_elf.py build-portmaster/minigolf --require-sdl --require-stripped
python tools/portmaster/package.py --allow-wip --overwrite
```
