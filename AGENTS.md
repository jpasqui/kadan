# Working on Kadan

Kadan is an Unreal Engine 4.26 editor plugin for making Pikmin 4 mods. If `private/LOCAL.md` exists,
read it for this computer's setup. Start new branches from `origin/main`.

## Rules

- Never commit game code, assets, saves, private inputs or local paths. Keep them in `private/`,
  which Git ignores.
- Change portable code in `core/`, not the copy the build puts in the plugin. If the plugin includes
  a new file, add it to `tools/native_core_files.txt`.
- Run `python tools/check.py` before a commit, and add new host tests to it.
- Host tests, editor automation and checks in the game prove different things. Say which you ran.
- If you can't identify some game data, refuse it. Don't guess.
- Files in `own_shaders/source/` have pinned hashes, so even a comment change needs new ones in
  `own_shaders/PROVENANCE.json`.

## Read first

| Area | Read |
| --- | --- |
| Setup and tests | [CONTRIBUTING](CONTRIBUTING.md), [CI](docs/CI.md) |
| Desktop builds and editor tests | [README](README.md), [Remote Unreal](docs/REMOTE_UNREAL.md) |
| Releases and retoc | [Releases](docs/RELEASING.md), [retoc](tools/retoc/README.md) |
| Areas, caves, Dandori stages and New level | [Game levels](docs/internals/game-levels.md) |
| Cave screens and exploration counts | [Game data](docs/internals/game-data.md) |
| Navigation | [Navigation](docs/internals/navigation.md) |
| Materials | [Shader maps](docs/OWN_SHADER_MAPS.md), [Material research](docs/internals/materials.md), [Coverage](docs/MATERIAL_COVERAGE.md) |
| Switch 2 shaders | [Switch 2 shaders](docs/SWITCH2_SHADERS.md), [Vertex notes](docs/SWITCH2_VERTEX_NOTES.md) |
| Shipped shader source | [Own shaders](own_shaders/README.md) |
| Package, Blueprint, mesh and lighting readers | [Package formats](docs/internals/formats.md) |

`docs/MATERIAL_COVERAGE.md` is generated. Edit `docs/material-coverage.json`, then run
`tools/material_coverage.py`.

## Documentation

Most code changes don't need a change to the internal docs.

- `docs/internals/` is for decisions and their reasons, limits that affect several parts, hidden
  traps, and facts about the game that were hard to find. Before adding something, ask what a
  maintainer would get wrong without it. If the code answers that, leave it out.
- Give the game version for each fact about the game and say how it's known. Mark what's unknown.
- When something changes, rewrite or remove the old text. Don't add a dated update below it.
- Don't add lists of functions or fields, walkthroughs, test logs, status updates, plans or PR
  summaries. Track open work in GitHub issues.
- If a reason affects only one place, put it in a short comment there.
