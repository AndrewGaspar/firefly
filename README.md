# Firefly and Jackson

Two experimental [Quiver](https://github.com/AndrewGaspar/quiver) mods for the Steam games on Linux under Proton.

| Mod | Game | Steam app |
| --- | --- | --- |
| Firefly | The Last of Us Part I | 1888930 |
| Jackson | The Last of Us Part II Remastered | 2531310 |

## Trying the mods

[Build and check the packages](docs/build.md) with `scripts/build` and `scripts/check-package`. The optional `--latest-dlss` build uses pinned NVIDIA runtimes. [Create a Quiver stereo profile](docs/install.md) to switch between the mod and vanilla. Use a licensed installation of each game. Keep game binaries, screenshots, private save fixtures and crash logs outside source control.

The [4K lab checkpoint](https://github.com/AndrewGaspar/firefly/tree/5c67e2e) used the optional runtime build, DLAA and preset M. Main includes newer experimental features.

For the first stereo test, enable DLSS Quality in the game and leave frame generation off. In Quiver, enable **Half side-by-side 3D** and set the display or viewer to expand each eye to full width. Start with low separation and use **Swap eyes** if depth looks reversed. Set separation to zero for mono.

## Lab results

Both games ran with 3840×2160 half side-by-side output on an RTX 5090 under Proton. Each eye receives 1920×2160 pixels. We tested [Hometown in Part I](docs/firefly.md) and [Patrol in Part II](docs/jackson.md), including a live eye swap. The Part II notes also cover a per-game workaround for an NVIDIA device removal error at startup.

| Feature | Firefly | Jackson |
| --- | --- | --- |
| [Depth stereo](docs/stereo.md) | Live | Live |
| DLAA | Verified at 4K, restart to change | Verified at 4K, restart to change |
| [DLSS model selection](docs/dlss.md) | At launch with updated runtime | Live M to K switch verified |
| Film grain, chromatic aberration and lens dirt | Live renderer overrides | Live renderer overrides |
| Multi Frame Generation | Lab experiment | Requires native DLSS Frame Generation, multiplier testing in progress |

Stereo currently reconstructs both views from a single rendered frame. Details behind foreground objects are missing, some edges stretch, and text can move with the scene. Scenes without depth appear flat. We have checked screenshots and frame logs. Viewing comfort on physical stereo hardware still needs testing.

[Independent camera rendering](docs/native-stereo.md), broader native game settings and DLSS 5 integration remain under investigation.

## Tests

Run `scripts/test` for package checks and native stereo and DLSS tests. Add `--wine` for Quiver SDK and configuration tests. For actual gameplay, use private Quiver lab instances and copies of your own saves. Chapter select can replace an autosave.
