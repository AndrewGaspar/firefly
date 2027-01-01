# Firefly and Jackson

Two experimental [Quiver](https://github.com/AndrewGaspar/quiver) mods for the Steam games on Linux under Proton.

| Mod | Game | Steam app |
| --- | --- | --- |
| Firefly | The Last of Us Part I | 1888930 |
| Jackson | The Last of Us Part II Remastered | 2531310 |

## Trying the mods

[Build and check the packages](docs/build.md) with `scripts/build` and `scripts/check-package`. The optional `--latest-dlss` build uses pinned NVIDIA runtimes. Use a licensed installation of each game. Keep game binaries, screenshots, private save fixtures and crash logs outside source control.

For the first stereo test, enable DLSS Quality in the game and leave frame generation off. In Quiver, enable **Half side-by-side 3D** and set the display or viewer to expand each eye to full width. Start with low separation and use **Swap eyes** if depth looks reversed. Set separation to zero for mono.

## What works so far

- **Part I** rendered the Hometown prologue in the lab at 1920×1080, with measurable differences in the positions of near and distant objects between the eyes. [Depth stereo](docs/stereo.md) uses a single rendered frame. Details behind foreground objects are missing, some edges stretch, and text can move with the scene. Scenes without depth appear flat.
- **Part II** reached playable Patrol at 3840×2160 on an RTX 5090 with a [per-game startup workaround](docs/jackson.md). That test used the game without Jackson.
- **DLSS controls** are experimental. The available presets and frame generation settings depend on the game, build and GPU. A successful build or an accepted option does not demonstrate that a model or multiplier took effect.

The shared code targets consistent live controls across both games. Separate camera rendering, broader native game settings and DLSS 5 integration are still under investigation.

## Tests

`tests/stereo` exercises the projection shader's geometry on the CPU. `tests/dlss` checks the Streamline wrappers against simulated game and driver calls. Both run with a native C++20 compiler. For actual gameplay, use private Quiver lab instances and copies of your own saves. Chapter select can replace an autosave.
