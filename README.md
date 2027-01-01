# Firefly and Jackson

Two experimental [Quiver](https://github.com/AndrewGaspar/quiver) mods for the Steam games on Linux under Proton.

| Mod | Game | Steam app |
| --- | --- | --- |
| Firefly | The Last of Us Part I | 1888930 |
| Jackson | The Last of Us Part II Remastered | 2531310 |

## Trying the mods

**Stereo uses two independently rendered cameras.** The game draws a left and a right view of the same simulation step. The mod packs those views into one half side-by-side frame. Select **Independent cameras** under [Stereo method](docs/settings.md#stereo-method). The older 0.3 and 0.4 releases use depth reprojection only.

[Version 0.5.0](https://github.com/AndrewGaspar/firefly/tree/v0.5.0) supports DLAA or DLSS Super Resolution with independent cameras. Frame generation in this release requires mono. For the 4K lab scenes on an RTX 5090, we recommend starting with Quality M in [Hometown](docs/firefly.md#4k-gameplay-on-050) and DLAA M in [Patrol](docs/jackson.md#4k-camera-performance). We measured about 54 and 36 new stereo pairs per second respectively.

[Build and check the packages](docs/build.md) with `scripts/build` and `scripts/check-package`. The optional `--latest-dlss` build uses pinned NVIDIA runtimes. [Create a Quiver stereo profile](docs/install.md) to switch between the mod and vanilla. Use a licensed installation of each game. Keep game binaries, screenshots, private save fixtures and crash logs outside source control.

For the tested runtime combinations, build Firefly with `scripts/build --latest-dlss firefly` or Jackson with `scripts/build --latest-dlss --streamline jackson`. The [custom DLSS resolution](docs/settings.md#quiver-tweaks-and-dlss) control supports one third or 50–100% of each output dimension. Turn off dynamic resolution and frame generation to use a custom percentage.

For the first stereo test, select DLSS Quality in the game and turn off frame generation. In Quiver, enable **Half side-by-side 3D**, start with separation `0.006` and convergence `3`, and check **Eye pair** for split DLSS history. Set the display or viewer to expand each eye to full width. Use **Swap eyes** if the viewer expects the right eye first. Set separation to zero for mono.

If Part II exits with `DXGI_ERROR_DEVICE_REMOVED` on an RTX 5090 under Proton, see the [startup workaround and test configuration](docs/jackson.md#part-ii-startup-on-rtx-5090).

In Part I, try **Film grain** and **Motion blur quality** at zero for better agreement between moving views. Choose the game setting in Quiver to undo each override.

In Part I, change models at the title screen or in ordinary gameplay. The first model switch can take several seconds. During a paused cinematic, rebuilding the render buffers can leave text at scene depth until the next scene begins.

## Features and lab checks

Both games ran with 3840×2160 half side-by-side output on an RTX 5090 under Proton. Each eye receives 1920×2160 pixels. We tested [Hometown in Part I](docs/firefly.md) and [Patrol in Part II](docs/jackson.md), including a live eye swap. The Part II notes also cover a per-game workaround for an NVIDIA device removal error at startup.

| Feature | Firefly | Jackson |
| --- | --- | --- |
| [Independent cameras](docs/stereo.md#independent-cameras) | Live | Live |
| [Legacy depth reprojection](docs/stereo.md) | Live | Live |
| DLAA and DLSS render resolution | Live with frame generation off. DLAA needs the updated runtime | Live with frame generation off |
| [DLSS model selection](docs/dlss.md) | Live with updated runtime and frame generation off | Live |
| [Multi Frame Generation](docs/dlss.md#setting-up-frame-generation) | Live 2–6× after enabling preparation and restarting | Live 2–4× with native DLSS Frame Generation, up to 6× with optional Streamline 2.14 |
| [11 graphics settings, camera shake, field of view and five audio controls](docs/settings.md) | Live | Live |

For **0.5.0**, use a mono profile for frame generation. Both mods suspend NVIDIA frame generation in stereo on that version. In Part I, turn off VSync and the game's own frame generation before using the mod's multiplier.

**Development builds on main** add a separate experimental path for frame generation with independent cameras. It runs DLSS-G separately for each eye and packs the corresponding generated views. See the [live controls](docs/settings.md) and [validation plan](docs/stereo-test-plan.md) before testing.

Quiver Tweaks can supply the DLSS model, quality mode and frame multiplier on supported builds. To change the quality mode, turn off **Force DLAA** first. The 5× and 6× multipliers are experimental. At a 165 Hz output cap, 6× leaves the game about 27.5 real frames per second for input and simulation.

Each [camera pair](docs/native-stereo.md) requires two game renders. The previous completed pair stays on screen while the next left view is drawn, so a counter showing 100 presentations per second normally means 50 new pairs per second. Use DLSS or DLAA for separate temporal histories. The game's built-in TAA can mix the eyes. Viewing comfort on physical stereo hardware still needs testing.

The [stereo test plan](docs/stereo-test-plan.md) covers timing, disparity, eye order and HUD placement. See the game-specific notes for additional native settings in [Part I](docs/options-part1.md) and [Part II](docs/options-part2.md). The [DLSS 5 lab experiment](docs/dlss.md#dlss-5-lab-experiment) requires a separate, privately supplied library.

## Tests

Run `scripts/test` for package checks and native stereo and DLSS tests. Add `--wine` for Quiver SDK and configuration tests. For actual gameplay, use private Quiver lab instances and copies of your own saves. Chapter select can replace an autosave.

On main, use `tests/settings --package build-latest/firefly/package --package build-sl214/jackson/package` to exercise the packaged DLLs with a test Quiver connection under Wine. Use your own unstripped builds. This checks option registration, accepted and rejected changes, stereo layout and metrics without launching either game.
