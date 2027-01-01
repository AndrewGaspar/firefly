# Firefly and Jackson

Two experimental [Quiver](https://github.com/AndrewGaspar/quiver) mods for the Steam games on Linux under Proton.

| Mod | Game | Steam app |
| --- | --- | --- |
| Firefly | The Last of Us Part I | 1888930 |
| Jackson | The Last of Us Part II Remastered | 2531310 |

## Trying the mods

**Development builds on main** use [independent cameras](docs/settings.md#stereo-method) when you enable stereo. Each pair takes two game renders. Camera timing during movement is still being tested. The tagged 0.3 and 0.4 builds use depth reprojection only.

[Build and check the packages](docs/build.md) with `scripts/build` and `scripts/check-package`. The optional `--latest-dlss` build uses pinned NVIDIA runtimes. [Create a Quiver stereo profile](docs/install.md) to switch between the mod and vanilla. Use a licensed installation of each game. Keep game binaries, screenshots, private save fixtures and crash logs outside source control.

To reproduce the **4K gameplay checks**, use [v0.3.0](https://github.com/AndrewGaspar/firefly/tree/v0.3.0) and build Firefly with `scripts/build --latest-dlss firefly` or Jackson with `scripts/build --latest-dlss --streamline jackson`. Select DLAA and preset M through Quiver Tweaks.

The [0.4.0 preview](https://github.com/AndrewGaspar/firefly/tree/v0.4.0-preview) adds [custom DLSS render resolutions](docs/settings.md#quiver-tweaks-and-dlss) at one third or 50–100% of each output dimension. Turn off dynamic resolution and frame generation to use a custom percentage. The preview also hides the DLAA control on Part I's original DLSS runtime.

If Part II exits with `DXGI_ERROR_DEVICE_REMOVED` on an RTX 5090 under Proton, see the [startup workaround and test configuration](docs/jackson.md#part-ii-startup-on-rtx-5090).

For the first stereo test, enable DLSS Quality in the game and leave frame generation off. In Quiver, enable **Half side-by-side 3D** and set the display or viewer to expand each eye to full width. Start with low separation and use **Swap eyes** if depth looks reversed. Set separation to zero for mono.

In Part I, change models at the title screen or in ordinary gameplay. The first model switch can take several seconds. During a paused cinematic, rebuilding the render buffers can leave text at scene depth until the next scene begins.

## Lab results for 0.3.0

Both games ran with 3840×2160 half side-by-side output on an RTX 5090 under Proton. Each eye receives 1920×2160 pixels. We tested [Hometown in Part I](docs/firefly.md) and [Patrol in Part II](docs/jackson.md), including a live eye swap. The Part II notes also cover a per-game workaround for an NVIDIA device removal error at startup.

| Feature | Firefly | Jackson |
| --- | --- | --- |
| [Depth stereo](docs/stereo.md) | Live | Live |
| DLAA and DLSS render resolution | Live with frame generation off. DLAA needs the updated runtime | Live with frame generation off |
| [DLSS model selection](docs/dlss.md) | Live with updated runtime and frame generation off | Live |
| [Multi Frame Generation](docs/dlss.md#setting-up-frame-generation) | Live 2–6× after enabling preparation and restarting | Live 2–4× with native DLSS Frame Generation, up to 6× with optional Streamline 2.14 |
| [11 graphics settings, camera shake, field of view and five audio controls](docs/settings.md) | Live | Live |

Use a **mono profile for frame generation**. Both mods suspend NVIDIA frame generation in stereo. In Part I, turn off VSync and the game's own frame generation before using the mod's multiplier.

Quiver Tweaks can supply the DLSS model, quality mode and frame multiplier on supported builds. To change the quality mode, turn off **Force DLAA** first. The 5× and 6× multipliers are experimental. At a 165 Hz output cap, 6× leaves the game about 27.5 real frames per second for input and simulation.

Version 0.3.0 reconstructs both views from a single rendered frame. Details behind foreground objects are missing, some edges stretch, and text can move with the scene. Scenes without depth appear flat. See the [stereo test plan](docs/stereo-test-plan.md) for how to check these effects. Viewing comfort on physical stereo hardware still needs testing.

[Independent camera rendering](docs/native-stereo.md) and additional native settings for [Part I](docs/options-part1.md) and [Part II](docs/options-part2.md) are under investigation. The [DLSS 5 lab experiment](docs/dlss.md#dlss-5-lab-experiment) requires a separate, privately supplied library.

## Tests

Run `scripts/test` for package checks and native stereo and DLSS tests. Add `--wine` for Quiver SDK and configuration tests. For actual gameplay, use private Quiver lab instances and copies of your own saves. Chapter select can replace an autosave.

On main, use `tests/settings --package build-latest/firefly/package --package build-sl214/jackson/package` to exercise the packaged DLLs with a test Quiver connection under Wine. Use your own unstripped builds. This checks option registration, accepted and rejected changes, stereo layout and metrics without launching either game.
