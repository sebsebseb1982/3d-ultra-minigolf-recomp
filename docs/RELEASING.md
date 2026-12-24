# CI et publication

## Intégration continue

[`ci.yml`](../.github/workflows/ci.yml) s'exécute à chaque push de branche et sur
chaque pull request. Il lance les tests et construit les livrables, à télécharger
dans la section *Artifacts* de l'exécution :

| Artifact | Contenu |
|---|---|
| `package-windows-x64` | `.zip` : `minigolf.exe` et `minigolf-data.exe`, SDL2 statique |
| `package-linux-x64` | `.tar.gz` : `minigolf` et `minigolf-data`, SDL2 du système |
| `package-portmaster-aarch64` | `.zip` PortMaster, WIP : non essayé sur console |
| `portmaster-elf-reports` | rapports d'inspection ELF |

Hors publication, la version est `dev-<commit>`. Le binaire Windows nécessite le
*Visual C++ Redistributable* 2015-2022 x64. Le binaire Linux est compilé sur
Ubuntu 22.04 et nécessite `libsdl2-2.0-0`.

Les données originales du jeu sont absentes de la CI : les tests qui en dépendent
doivent être ignorés quand elles manquent (`unittest.skipUnless`).

## Publication

[`release.yml`](../.github/workflows/release.yml) analyse chaque push sur `master`
avec [semantic-release](https://semantic-release.gitbook.io)
([`.releaserc.json`](../.releaserc.json)), à partir des
[Conventional Commits](https://www.conventionalcommits.org) :

| Type de commit | Version |
|---|---|
| `fix:`, `perf:`, `revert:` | patch |
| `feat:`, ou rupture (`!`, `BREAKING CHANGE`) | mineure |
| `docs:`, `chore:`, `ci:`, `test:`…, ou message sans type | aucune |

Quand une version est due, `ci.yml` est relancé avec son numéro, puis une release
GitHub `vX.Y.Z` est créée avec les trois archives et `SHA256SUMS`.

## Numérotation

Le calcul part du tag `v0.0.0`, posé à la main sur le premier commit : le premier
`feat:` publie `v0.1.0`, le premier `fix:` publie `v0.0.1`. Ce tag doit rester sur
GitHub : sans lui, semantic-release commencerait à `1.0.0`, et le workflow ne peut pas
le créer, car `GITHUB_TOKEN` n'a pas le droit de pousser un tag sur un commit dont les
workflows diffèrent de ceux de `master`. Aucun commit ne fait passer automatiquement à la
`1.0.0`, réservée à la première version jouable.

Pour franchir ce cap, pousser le tag `v1.0.0` et créer sa release à la main ; les
versions suivantes repartent de là. Remplacer aussi `"release": "minor"` par
`"major"` pour les ruptures dans `.releaserc.json`.
