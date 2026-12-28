# CI and releases

## Continuous integration

[`ci.yml`](../.github/workflows/ci.yml) runs on every branch push and pull request. It runs the tests and builds the deliverables, which can be downloaded from the *Artifacts* section of the run:

| Artifact | Contents |
| --- | --- |
| `package-windows-x64` | `.zip`: `minigolf.exe`, `minigolf-data.exe` and `languages/`, static SDL2 |
| `package-linux-x64` | `.tar.gz`: `minigolf`, `minigolf-data` and `languages/`, system SDL2 |
| `package-portmaster-aarch64` | PortMaster `.zip`: `minigolf`, `minigolf-data`, launcher and `languages/`, system SDL2 |
| `portmaster-elf-reports` | ELF inspection reports |

Outside releases, the version is `dev-<commit>`. The Windows binary requires the *Visual C++ Redistributable* 2015-2022 x64. The Linux binary is built on Ubuntu 22.04 and requires `libsdl2-2.0-0`.

The original game data is not available in CI: the tests that need it must be skipped when it is missing (`unittest.skipUnless`).

[`commits.yml`](../.github/workflows/commits.yml) checks the commit messages of pull requests and of pushes to `master` with commitlint ([`.commitlintrc.json`](../.commitlintrc.json)). It does not block a release: a badly named commit is only left out of the version calculation.

[`stale.yml`](../.github/workflows/stale.yml) closes issues left without activity: a warning after 30 days, closed 7 days later. The labels `pinned` and `keep-open` prevent it.

## Releases

Releases are fully automated by [`release.yml`](../.github/workflows/release.yml) with [semantic-release](https://semantic-release.gitbook.io) (configuration in [`.releaserc.json`](../.releaserc.json)). On every push to `master`, the commits since the last `vX.Y.Z` tag are analysed:

| Commit type | Release |
| --- | --- |
| `fix:`, `perf:`, `revert:` | patch |
| `feat:`, or a breaking change (`!`, `BREAKING CHANGE`) | minor |
| `docs:`, `chore:`, `ci:`, `test:`…, or a message without a type | none |

When a release is due, `ci.yml` is run again with its number, then a GitHub release `vX.Y.Z` is created with generated notes, the three archives and `SHA256SUMS`.

The game updates itself from these files: keep the ends of their names (`-windows-x64.zip`, `-linux-x64.tar.gz`, `-portmaster-aarch64.zip`), the single folder inside them (`3d-ultra-minigolf` for PortMaster) and `SHA256SUMS` (see `src/core/self_update.hpp`). An archive installs everything its folder holds except `data/` and `conf/`. The PortMaster launcher is outside that folder, so handhelds keep the one they have: a new version must still run with an older launcher.

There is nothing to do by hand: to publish a version, merge or push a `fix:` or `feat:` commit.

## Numbering

Versions are counted from the `v0.0.0` tag, pushed by hand on the first commit. This tag must stay on GitHub: it was the starting point of `v0.1.0`, and without any tag semantic-release would start at `1.0.0`. The workflow cannot create it, because `GITHUB_TOKEN` may not push a tag on a commit whose workflow files differ from those of `master`.

No commit moves the version to `1.0.0` automatically. To do so, push the `v1.0.0` tag and create its release by hand; later versions continue from there. Also replace `"release": "minor"` with `"major"` for breaking changes in `.releaserc.json`.
