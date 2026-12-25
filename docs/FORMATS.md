# Formats établis sur les fichiers v1.1

Ceux de la version française 1.0 ont les mêmes formats, à une exception près :
`OPPICK`, dans `MFREDIBS.DLX`, est un DIB de 24 bits par pixel, sans palette.

## RBX

Entiers little-endian :

```text
0x00  byte[4]   9e 9a a9 0b
0x04  uint32    nombre N
0x08  N * 16    directory

directory entry:
  byte[12]      nom CP1252, NUL/padding possible
  uint32        offset absolu O du champ de taille

à O:
  uint32        taille S
  byte[S]       payload
```

Les entrées ne sont pas triées par offset. Les 20 RBX réels contiennent 3 725
ressources et sont strictement contigus, sans chevauchement ni queue. Le mode
strict de `tools/rbx.py` vérifie ces propriétés sans les imposer aux autres
jeux Sierra.

Inventaire : 1 180 WAX, 2 461 ressources avec directory BMX-like, 20 MOD,
19 CS archivés, 3 FNX, 20 INF, 20 RMP, et quelques RAW/TXT/BMX.

## WAX / ADPCM

Header de 30 octets, format Python `<4sIIHHIIHH2s>` :

| Offset | Champ |
|---|---|
| 0 | magic `WAX:` |
| 4 | type : 1 PCM, 4 ADPCM |
| 8 | `datasize` |
| 12 | `wFormatTag` |
| 14 | canaux |
| 16 | fréquence |
| 20 | octets/seconde |
| 24 | alignement de bloc |
| 26 | bits par échantillon |
| 28 | `ckID`, généralement `da` |
| 30 | payload |

Tous les WAX rencontrés sont de type 4. Pour l'ADPCM, `datasize` décrit une
taille décompressée et ne doit pas être comparé directement à la taille stockée.
DIGI_001 déclare ainsi 31 558 octets pour 31 556 produits par le décodeur
actuel : ce delta reste à expliquer par une comparaison SoX.

Le décodeur utilise nibble bas puis haut, prédicteur/index initiaux zéro et la
formule d'arrondi documentée dans `tools/minigolf/wax.py`. Les 89 valeurs de la
table de pas ont été comparées aux uint16 de l'EXE à `0x58708` et correspondent
exactement (SHA-256 de la table : `98d29d10eef87b44f37e4e6a0410e9f3db98eaf56579d1189c7e3317e63bc3f3`).
Les 45 WAX de `main.rbx` correspondent à un décodeur indépendant sur 2 886 894
échantillons. Les 10 `ckID` inhabituels sont des avertissements, pas des
corruptions automatiques. `WINDMILL.014` (la porte du moulin) est le seul à
déclarer deux canaux : `FUN_004313d0` le décode comme un flux unique, dont les
échantillons vont tour à tour à gauche et à droite. La comparaison SoX externe
n'est pas faite.

## BMX-like

Structure empirique validée sur 2 461 ressources :

```text
uint32 N
repeat N:
  uint32 offset_relatif
  uint16 x       # extension à zéro dans le code original
  uint16 y       # extension à zéro dans le code original
  uint16 largeur
  uint16 hauteur
  uint16 inconnu
  uint16 compression
```

La cible est `adresse_du_champ_offset + offset_relatif`. Le champ inconnu vaut 0
dans toutes les ressources v1.1. Les 258 entrées vides (0×0, placées en
640,480 sauf six en 0,0) n'ont pas de payload : leur cible est celle de l'entrée
suivante ou la fin du fichier.

### Compression

`FUN_004098d0` découpe le champ `compression` : si le quartet bas vaut `0xD`, les
pixels sont en RLE et les bits restants donnent l'empaquetage externe ; sinon la
valeur entière est cet empaquetage (0 = aucun, 6 = LZO1X).

| Valeur | Contenu | Entrées |
|---|---|---|
| 0 | octets bruts | 260 : 258 vides, 2 cartes de profondeur |
| 6 | LZO1X(octets bruts) | 2 146 |
| 13 (`0x0D`) | RLE | 457 |
| 109 (`0x6D`) | LZO1X(RLE) | 13 899 |

**LZO1X** (`FUN_00425d80`, `FUN_00444270`) : `uint32 taille_compressée`,
`uint32 taille_décompressée`, puis un flux LZO1X terminé par `11 00 00`. Seule
différence avec les versions récentes de LZO : 1 à 3 littéraux initiaux (premier
octet 18–20) sont traités comme une vraie suite de littéraux.

**RLE** (`FUN_0040a5b0`), ligne par ligne :

```text
octet c, n = c & 0x7f
  n == 0       fin de ligne ; le reste de la ligne est transparent
  c & 0x80     répéter n fois l'octet suivant
  sinon        copier les n octets suivants
```

Les pixels sont des index de palette ; l'index 0 est transparent.

### Cartes de profondeur

Certaines ressources contiennent, au lieu d'images, un `uint16` par pixel
**opaque** du sprite de même index dans une ressource compagne : celle
d'identifiant précédent pour 119 des 125 ressources concernées, une autre pour
six ressources de `MOONCRAT.RBX`. `FUN_0040a310` ne lit que les dimensions de
l'image ; `x` et `largeur` de la carte y sont doublés. Un pixel est dessiné si sa
profondeur est inférieure ou égale à celle du tampon. Les fonds plein écran ont
une carte de 1280×480 octets (`FUN_0040a6d0`). Rien dans l'entrée ne distingue
une carte d'une image : c'est l'appelant qui le sait.

## DLX

Ce sont des DLL PE32 de ressources, pas des archives :

- `MENGLISH.DLX` : 31 dialogues et 30 blocs de strings ;
- `MENGDIBS.DLX` : 147 ressources BITMAP, toutes DIB 8 bits avec palette de
  1 024 octets et stride aligné sur 4 ; six images font 640×480.

Il faut donc utiliser un extracteur de ressources PE, puis convertir les DIB en
format SDL, et non chercher un header d'archive propriétaire.

## CS

Scripts binaires interprétés, pas du C# :

```text
uint32 magic   = 0xacacacac
uint32 version = 0x11
```

Le chargeur utilise des offsets relatifs à `cs + 0x18`. Les scripts sont faits de
mots de 16 bits dont le dernier chiffre donne le nombre d'opérandes : `0x13` si,
`0x22` choix multiple, `0x32` tant que, `0x40` sortie, `0x50` fin, `0x61` saut et
`0x71` calcul. Les expressions sont en notation postfixée ; opérateurs et appels
sont décrits par `src/game/script.cpp`, les tables par `src/game/course_data.cpp`.
Cinq scripts loose ajoutés par le patch diffèrent des copies dans les RBX : ils
ont priorité, car `FUN_00426d10` cherche d'abord dans les sources communes
(`""`, `Data\`, `MAIN.RBX`) avant l'archive du parcours.

### Scène

Le CS contient aussi les tables qui relient images, profondeurs et caméras. Le
header donne, à `cs + 0x18 + champ`, l'offset d'une table ou de son compteur
(`FUN_00410f20`) :

| Champ | Contenu |
|---|---|
| `0x0c`, compteur `0x30` | caméras, 108 octets : `+4` = vue du fond |
| `0x18`, compteur `0x3c` | modèles, 52 octets |
| `0x5c` | vues, 20 octets : caméra, image, profondeur, deux pointeurs |

L'entrée 0 de chaque table est inutilisée. Une vue désigne les ressources
`PARCOURS.nnn` par leur numéro, 0 signifiant « aucune » ; la caméra 0 vaut pour
toutes. Un modèle commence par : première vue, nombre de vues, nombre d'états,
priorité. L'état est à `+0x1c` : 0 et 1 sont invisibles, l'état *n* montre le
sprite *n* − 2. Dans les 19 parcours, le nombre d'états vaut toujours celui des
sprites plus un, et tous les modèles sont invisibles au chargement : seuls les
scripts les affichent.

Les modèles sont dessinés par priorité croissante. `FUN_00422390` les trie avec un
tri à peigne (rapport 197/256) qui n'est pas stable ; les égalités étant
fréquentes, il est reproduit tel quel. Un sprite sans carte de profondeur ignore
le tampon de profondeur (`FUN_00431278`).

## INF / RMP / MOD / FNX

- Les 19 INF de parcours font 52 octets : `char id[12]`, `char nom[32]`, deux
  uint32 dont la sémantique n'est pas encore prouvée. `HOLE.INF` = 19 × 52.
- Les RMP font 2 304 octets : cinq tables de recoloration de 256 index
  (`FUN_00426f60`), puis à `0x500` une palette de 256 `PALETTEENTRY` (R, V, B,
  drapeaux). `FUN_004274c0` n'installe que les entrées 45 à 245. Le rôle de
  chaque table reste à établir.
- Les autres couleurs viennent des ressources `PALETTE` de l'EXE (13 fichiers
  RIFF PAL ; `MINIGOLF` par défaut), dont `FUN_0041a550` installe les entrées
  10 à 245. Les entrées 0–9 et 246–255 y sont noires : Windows y place ses
  couleurs système.
- Les MOD (`aa ba aa ba`, version 100) contiennent la géométrie des collisions :
  objets, triangles, sommets et mouvements ; voir `src/game/geometry.cpp`.
- Les FNX (`FNX:`) sont des polices d'images ; voir `src/engine/font.cpp`.

## Outils de validation

- `tools/rbx.py` : list/verify/extract, mode `--strict` ;
- `tools/wax.py` : inspection et conversion WAV explicite, jamais destructive ;
- `tools/bmx.py` : métadonnées (`info`, `json`), décodage complet d'archives
  (`verify`) et export PNG avec la palette du parcours (`export`) ;
- `minigolf-data bmx-verify` : même contrôle avec le décodeur C++ ; sa sortie doit
  être identique à celle de `tools/bmx.py verify` ;
- `tools/dlx.py` : inspection PE et extraction uniquement sur `--extract` ;
- `tools/scan_resources.py` : inventaire JSON en lecture seule de tous les RBX ;
- `tools/extract_iso.py` : extraction atomique de `/MINIGOLF` avec manifeste.

Le rapport réel est dans `analysis/resource-inventory.json` : 3 725 entrées,
1 180 WAX, 2 461 BMX-like, 16 762 sprites et zéro erreur de structure.
