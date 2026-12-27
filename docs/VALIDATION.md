# Rapport de validation local — 2026-12-24

## Périmètre

Validation effectuée sur Windows x64 avec Visual Studio 2022, CMake 4.1,
Python 3.12, Ghidra 12.1.4 et Zig 0.16.0. Aucun exécutable original du jeu n'a
été lancé. L'ISO est restée démontée et ses hashes sont inchangés.

Le jeu est jouable du début à la fin sous Windows. L'original n'ayant pas été
lancé, « conforme » veut dire ici : conforme à son code relu ou au film
`PUTTING.AVI`, tourné dans le vrai jeu.

## Jeu

Parties jouées par des scripts d'actions (`--script`), sans écran ni carte son,
dont les images ont été regardées :

| Vérifié | Comment |
|---|---|
| Menus, réglages, inscription, meilleurs scores | Captures de chaque écran |
| Neuf premiers trous enchaînés, scores enregistrés | Partie complète par abandons |
| Tableaux des 18 trous, neuf derniers, *Race*, *Hole-by-Hole* | Images, quatre joueurs à égalité |
| Barre de menus, « À propos », générique | Captures ; la barre est comparée au film |
| *Lighthouse* et *Sawmill* : caméras, putters, barre, ligne, cible | Comparées au film |
| Entraînement : fin, question « Keep practicing? », reprise | Trois parties simulées de suite |
| Films | Toutes les images décodées, durée du son égale à celle de l'image |
| `char` non signé, comme sur ARM | Images identiques pour une même partie |

Écart constaté avec le film : dans *Sawmill*, le panneau « Click to Start » est en
bas à droite et non en haut à gauche. Il n'a qu'une image dans les fichiers de la
version 1.1 : le film semble avoir été tourné avec d'autres données.

Non vérifié : partie jouée par une personne d'un bout à l'autre, musique et sons à
l'oreille, manette et Linux. Pour la console, voir « Package PortMaster ».

## Version française 1.0

Le CD français est bien une version 1.0 : `MINIGOLF.EXE` porte la version 1.0.0.11
et la boîte « À propos » affiche « Version 1.0 ». Son programme a été décompilé et
comparé à celui de la 1.1 : dans les 195 fonctions citées par le portage, aucune
constante du jeu ne diffère. Ce n'est pas une preuve pour le reste du programme.

| Vérifié | Comment |
|---|---|
| Archives, sprites, sons et 19 parcours | Tout est décodé sans erreur par `minigolf-data` |
| Deux parties simulées par parcours | Aucune balle bloquée |
| Menus, réglages, inscription, options, « À propos » | Captures regardées |
| Premier neuf classé, partie rapide de 18 trous | Parties complètes par abandons |
| Générique : 22 messages cachés | Textes lus aux adresses du programme français |
| Anglais 1.1 inchangé | 23 captures et les simulations identiques à celles d'avant |

Non vérifié : partie jouée par une personne, voix et musiques à l'oreille, Linux.

### Musique du CD

Vérifiée avec l'image `.bin`/`.cue` du CD français (17 pistes audio), en enregistrant
le son du jeu avec le pilote `disk` de SDL : au menu, la piste 2 est identique à celle
du CD, au volume réglé ; passer au MIDI puis revenir au CD la relance du début ;
*Windmill* joue la piste 3. La table des pistes est la même dans les programmes
français 1.0 et anglais 1.1. Le CD anglais n'a pas été essayé, faute d'image avec ses
pistes audio.

## Ajouts du portage

- Version « originale » : sur une même partie écrite dans un script, les huit
  captures de chaque édition (menus, tableau, visée, coups) sont identiques, au
  pixel près, à celles du programme d'avant ces ajouts.
- Joueurs de l'ordinateur, 3 parties par niveau sur les 19 parcours (par 55) : 140
  coups pour le débutant, 83 pour l'amateur, 57 pour le professionnel et 46 pour le
  champion en anglais ; 145, 83, 57 et 45 avec l'édition française. Sur un parcours
  pris seul, 3 parties ne suffisent pas toujours à départager deux niveaux voisins.
  Point faible connu : les Cratères, où même le champion a besoin de 7 à 8 coups
  pour un par 3. Avec la rotation fluide du club, en anglais : 142, 87, 61 et 52
  coups, dont 12 pour le champion aux Cratères ; l'écart peut venir du hasard de
  3 parties, ou des petites erreurs de visée que les crans cachaient. L'édition
  française n'a pas été mesurée de nouveau.
- Rotation fluide du club : sur l'entraînement, le pointeur parcourt 150 pixels sous la
  balle ; le club bouge 150 fois, contre 38 sans l'ajout. Les 155 captures de la même
  partie, coup compris, sont identiques à celles d'avant dans la version « originale »
  et dans la version améliorée sans cet ajout. Pas essayée à la main, ni à la manette.
- Balle retenue par la porte de *Jungle* : 9 000 tirs simulés vers la porte, à tous les
  moments de son mouvement. 95 balles ne pouvaient plus partir (24 directions essayées) ;
  avec l'ajout, aucune. Sur 100 parties au hasard par parcours, l'ajout ne change rien
  ailleurs. Pas essayé à la main.
- Linux x64 et ARM64 (PortMaster) : compilés sans avertissement depuis Windows. Le
  build Linux x64 n'a pas été exécuté ; pour ARM64, voir « Package PortMaster ».
- Mise à jour : essayée contre le vrai GitHub, de « 0.1.0 » vers 0.2.0, dans un
  dossier jetable : téléchargement, somme de contrôle, remplacement, ancien programme
  gardé en `.old`, `data/` intact ; de même par ses fenêtres, avec un faux affichage. Le
  redémarrage du jeu et Linux n'ont pas encore été essayés.
- Panneau des améliorations : captures regardées dans les cinq langues ; souris, clavier,
  changement de langue, annulation des préférences et ouverture pendant une partie
  essayés par des scripts. Dans la version « originale », menu principal, préférences et
  début de l'entraînement sont identiques au pixel près à ceux d'avant, dans les deux
  éditions. Pas essayés : la manette et la recherche de mise à jour depuis ce panneau.
- Enseigne du joueur : les cinq niveaux regardés dans les cinq langues ; souris, clavier
  et début d'une partie avec l'ordinateur essayés par des scripts. Elle est absente de la
  version « originale ». Pas essayée à la manette.
- Annonce d'une mise à jour : enseigne et fenêtres regardées dans les cinq langues, avec un
  faux affichage et un faux GitHub ; installation, annulation, archive abîmée, page web et
  report essayés. Sans mise à jour, le menu principal est identique au pixel près. Pas
  essayé avec cette présentation : le vrai GitHub et la manette.
- Questions du premier lancement (version, mises à jour) : regardées dans les cinq langues ;
  souris et clavier essayés par des scripts, mais pas la manette.
- Jeu en réseau : `network-verify` fait jouer trois ordinateurs imités, reliés par de
  vraies connexions, avec des sons, des images et des vitesses différents. Sur les 19
  parcours des deux éditions, leur état reste identique à chaque image, départ d'un
  joueur compris (un parcours sur deux). Ce contrôle échoue bien si l'on retire l'une des
  protections : sons, caméra ou visée partagée.
  - Avec le vrai programme, deux à quatre instances sur un même PC, pilotées par des
    scripts : création, recherche, adresse, neuf trous jusqu'aux résultats, retour au
    salon et seconde partie, départs, partie déjà commencée, adresse sans réponse.
    Fenêtres regardées dans les cinq langues ; rien n'entre dans les meilleurs scores.
  - Dans la version « originale », dix captures (menu, entraînement, options) sont
    identiques au pixel près à celles d'avant, dans les deux éditions, comme les
    simulations de `play-verify`.
  - **Pas essayés** : deux ordinateurs séparés, le pare-feu de Windows, Internet et ses
    délais, Linux (compilé seulement, x64 et ARM64) et la manette.
- Langues : menus relus en français et en allemand sur des captures. L'allemand,
  l'espagnol et l'italien n'ont pas été relus par des personnes dont c'est la langue.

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
| Windows x64, `build` | Compilation réussie ; **14/14 CTest** | Pas d'essai sur d'autres PC |
| Python | **187 tests, 0 échec**, deux skips symlink Windows | Tests DLX réels ignorés si assets absents |
| Linux x86_64, Zig | `minigolf-data`, `minigolf-core-tests`, `minigolf-resource-tests` compilés ; ELF x86-64, PT_INTERP et tous les namespaces lus, GLIBC 2.17 max | **Aucun binaire Linux exécuté** |
| Linux AArch64, Zig | Jeu complet et `minigolf-data` compilés et strippés ; inspection par segments, PT_INTERP présent, RUNPATH vide, zéro section debug, GLIBC 2.27 max | Essayé sur une seule console, sous muOS |

Dépendances AArch64 de `minigolf` : `libSDL2-2.0.so.0`, `libm.so.6`, `libc.so.6`,
`libpthread.so.0`, `libdl.so.2`. Pas de `libstdc++`. Le stub SDL de link n'est
pas inclus dans le package.

Le premier module C++ `ResourceManager` passe ses tests synthétiques et lit le
vrai `MAIN.RBX` avec les trois sources originales `""`, `Data\`, `MAIN.RBX` :
`PUTTERS.TXT` = 76 octets, `BALLS.RAW` = 179 712 octets. Le format pixel
`ABGR8888` est vérifié par `SDL_GetRGBA`.

## Package PortMaster

`dist/3d-ultra-minigolf.zip` contient 25 entrées, passe `testzip()`, ne
contient aucun asset original et est marqué `rtr: false`. Il lance le jeu ; si
les fichiers du jeu manquent, il l'annonce et s'arrête. `BUILD-INFO.json` et les licences Zig/libc++/
libc++abi/libunwind sont inclus ; les hashes du manifeste correspondent aux
binaires du ZIP.

Essai sur console, rapporté le 27 décembre 2026 : un build local fonctionne sous muOS,
lors d'un essai global du jeu. Le modèle de la console et le commit du build n'ont pas
été relevés ; son, réglages gardés, vitesse, jeu en réseau et musique du CD n'ont pas
fait l'objet de vérifications séparées.

## Reproductibilité et chemins de build

Un premier build avait réutilisé le cache Zig global et contenait des chemins
d'anciens projets dans ses informations de debug. Les builds utilisent maintenant
un cache global limité à ce projet, un cache local par build et le flag linker
`-Wl,--strip-all`. Les binaires
finaux ne contiennent plus les chaînes `build-portmaster`, `_work`, les chemins
du projet ou ceux du projet de référence. `package.py` refuse ces marqueurs et
exige zéro section debug / table des symboles, sauf option debug explicite.

Deux builds strippés indépendants d'une version antérieure étaient strictement
identiques, ainsi que leurs ZIP. L'essai n'a pas été refait avec le jeu complet.

## Limites explicites

- Pas de runtime Linux natif disponible sur la machine (ni WSL ni Docker) ;
  seul le job CI Linux pourra confirmer l'exécution.
- PortMaster : essayé sous muOS seulement ; les autres firmwares et consoles restent à
  valider.
- Jeu en réseau d'origine (DirectPlay, SIGS) et fichier d'aide non reconstruits ; voir les différences connues
  dans `README.md`.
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
python tools/portmaster/package.py --overwrite
```
