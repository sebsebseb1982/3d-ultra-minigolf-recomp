# Formats établis sur les fichiers v1.1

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
corruptions automatiques. `WINDMILL.014` déclare deux canaux et nécessite une
revue spécifique ; l'entrelacement multicanal et la comparaison SoX externe ne
sont pas validés.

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

La cible est `adresse_du_champ_offset + offset_relatif`. Les compressions
observées sont 0, 6, 13 et 109. Seule la directory est comprise à ce stade ;
les algorithmes 6/13/109 restent à reconstruire. Des cibles dupliquées ou égales
à la fin existent pour des sprites vides.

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

Le chargeur utilise des offsets relatifs à `cs + 0x18`. L'interpréteur lit des
opcodes 16 bits ; la plage observée `0x13–0x71` contient 95 valeurs et une table
les mappe vers huit handlers. La sémantique de chaque opcode reste à établir.
Cinq scripts loose ajoutés par le patch diffèrent des copies dans les RBX ; la
priorité loose/archive doit être confirmée avant de choisir les données.

## INF / RMP / MOD / FNX

- Les 19 INF de parcours font 52 octets : `char id[12]`, `char nom[32]`, deux
  uint32 dont la sémantique n'est pas encore prouvée. `HOLE.INF` = 19 × 52.
- Les RMP font 2 304 octets, compatibles avec 256 triplets RVB, mais leur
  organisation exacte reste à documenter.
- Les MOD commencent empiriquement par `aa ba aa ba`.
- Les FNX commencent par `FNX:` ; leur structure complète reste à décoder.

## Outils de validation

- `tools/rbx.py` : list/verify/extract, mode `--strict` ;
- `tools/wax.py` : inspection et conversion WAV explicite, jamais destructive ;
- `tools/bmx.py` : métadonnées de directory, sans décodage des payloads ;
- `tools/dlx.py` : inspection PE et extraction uniquement sur `--extract` ;
- `tools/scan_resources.py` : inventaire JSON en lecture seule de tous les RBX ;
- `tools/extract_iso.py` : extraction atomique de `/MINIGOLF` avec manifeste.

Le rapport réel est dans `analysis/resource-inventory.json` : 3 725 entrées,
1 180 WAX, 2 461 BMX-like, 16 762 sprites et zéro erreur de structure.
