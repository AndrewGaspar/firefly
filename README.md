# Firefly and Jackson

Two experimental [Quiver](https://github.com/AndrewGaspar/quiver) mods for the Steam games on Linux under Proton.

| Mod | Game | Steam app |
| --- | --- | --- |
| Firefly | The Last of Us Part I | 1888930 |
| Jackson | The Last of Us Part II Remastered | 2531310 |

## Trying the mods

**0.9.0** adds [Odyssey 3D head tracking](docs/head-tracking.md) to both games. Choose **Window view → Miniature world** with independent cameras. When Quiver reports **Tracking eyes**, sit normally and press **F8** to center the view.

**0.8.2** improves right-eye detail on moving surfaces, including the motorboat in Part II. Super Resolution and DLAA use the previous stereo pair’s depth to account for movement toward or away from the camera. See the [moving and idle comparisons](docs/motion-depth.md) and [upgrade instructions](docs/install.md).

Both mods also correct missing right-eye motion on characters and objects during Multi Frame Generation. The [combat and traversal checks](docs/motion-checks.md) cover the original 0.8.1 fix and remaining artifacts.

In Quiver **Options**, use the live [Stereo 3D](docs/settings.md#stereo-3d) selector. Leave **Auto** on to follow the display, choose **Enable** for half side-by-side output, or choose **Disable** for mono. You can switch during play without changing eye separation. On **0.7.0** use the live **Half side-by-side 3D** toggle.

**Stereo uses two independently rendered cameras.** The game draws a left and a right view of the same simulation step. The mod packs those views into one half side-by-side frame. Select **Independent cameras** under [Stereo method](docs/settings.md#stereo-method). The older 0.3 and 0.4 releases use depth reprojection only.

**For DLSS 5**, use a [separate private profile](docs/install.md#add-a-private-dlss-5-profile) with 0.7.0 or later and your own compatible neural rendering library. The ordinary packages omit the library and its controls. Use SDR and turn off the game’s frame generation. Both mods apply neural rendering to each camera before generating intermediate frames.

For the [closest match to the original character shading](docs/dlss.md#choosing-a-look-for-faces), start with **Subtle**, neural model **B** and the default blend. In Quiver, switch on **DLSS 5 → Show original** for a live comparison. The [4K stereo profiles](docs/dlss.md#4k-stereo-gameplay-with-dlss-5) use 4× generation and DLSS Quality preset K for upscaling. This preset is independent of the neural model.

**For 4K half-SBS with DLAA and Multi Frame Generation**, follow the [Stereo MFG profile instructions](docs/install.md#add-a-separate-stereo-mfg-profile) for [0.6.1](https://github.com/AndrewGaspar/firefly/tree/v0.6.1) or later. Use the updated NVIDIA libraries, select DLSS in the game and turn off the game's own frame generation. In Quiver, enable independent cameras and frame generation preparation, then relaunch. Check **Eye pair** for split DLSS history and **Presents per frame/pair** for the measured multiplier.

Jackson also corrects the [previous animation time for materials](docs/native-stereo.md#part-ii-material-animation) such as flowing water.

For a 165 Hz display, try these settings with DLAA preset K, separation 0.006 and convergence 3. These are sample averages from an RTX 5090 under Proton. Each generated frame is a complete stereo pair. The game samples new input at the lower, rendered rate.

| Profile | Scene | Multiplier | Rendered pairs/s | Presented pairs/s |
| --- | --- | ---: | ---: | ---: |
| Firefly Stereo MFG | Hometown | 4× | 31.8 | 127.1 |
| Firefly Stereo MFG | Bill's Town | 4× | 32.2 | 128.7 |
| Jackson Stereo MFG | Patrol | 3× | 36.7 | 110.1 |

In [Patrol](docs/jackson.md), 4× produced 111.3 presentations per second but only 27.8 rendered pairs per second. At 3×, we got nearly the same displayed rate and more frequent game updates.

For stereo without generation, [version 0.5.0](https://github.com/AndrewGaspar/firefly/tree/v0.5.0) also supports DLAA and DLSS Super Resolution with independent cameras. We measured about 54 rendered pairs per second on Quality M in [Hometown](docs/firefly.md#4k-gameplay-on-050) and 36 on DLAA M in [Patrol](docs/jackson.md#4k-camera-performance) on a 4K RTX 5090 setup.

[Build and check the packages](docs/build.md) with `scripts/build` and `scripts/check-package`. The optional `--latest-dlss` build uses pinned NVIDIA runtimes. [Create a Quiver stereo profile](docs/install.md) to switch between the mod and vanilla. Use a licensed installation of each game. Keep game binaries, screenshots, private save fixtures and crash logs outside source control.

For the tested runtime combinations, build Firefly with `scripts/build --latest-dlss firefly` or Jackson with `scripts/build --latest-dlss --streamline jackson`. The [custom DLSS resolution](docs/settings.md#quiver-tweaks-and-dlss) control supports one third or 50–100% of each output dimension. Turn off dynamic resolution and the game's own frame generation to use a custom percentage.

For the first stereo test, select DLSS Quality in the game and turn off frame generation. In Quiver, choose **Stereo 3D → Enable**, start with separation `0.006` and convergence `3`, and check **Eye pair** for split DLSS history. Set the display or viewer to expand each eye to full width. Use **Swap eyes** if the viewer expects the right eye first.

If Part II exits with `DXGI_ERROR_DEVICE_REMOVED` on an RTX 5090 under Proton, see the [startup workaround and test configuration](docs/jackson.md#part-ii-startup-on-rtx-5090).

Try **Film grain** and **Motion blur quality** at zero for better agreement between moving views. Choose the game setting in Quiver to undo each override.

In Part I, change models at the title screen or in ordinary gameplay. The first model switch can take several seconds. We measured a [9.7-second pause](docs/motion-checks.md#firefly--pittsburgh) when switching from M to K. During a paused cinematic, rebuilding the render buffers can leave text at scene depth until the next scene begins.

## Features and lab checks

Both games ran with 3840×2160 half side-by-side output on an RTX 5090 under Proton. Each eye receives 1920×2160 pixels. We tested [Hometown in Part I](docs/firefly.md) and [Patrol in Part II](docs/jackson.md), including a live eye swap. The Part II notes also cover a per-game workaround for an NVIDIA device removal error at startup.

| Feature | Firefly | Jackson |
| --- | --- | --- |
| [Independent cameras](docs/stereo.md#independent-cameras) | Live | Live |
| [Legacy depth reprojection](docs/stereo.md) | Live | Live |
| DLAA and DLSS render resolution | Live. DLAA needs the updated runtime | Live with the game's frame generation off |
| [DLSS model selection](docs/dlss.md) | Live with the updated runtime | Live |
| [DLSS 5 looks and live comparison](docs/settings.md#compare-dlss-5-with-the-original-image) | Private build only | Private build only |
| [Multi Frame Generation](docs/dlss.md#setting-up-frame-generation) | Live 2–6× with preparation | Live 2–6× with preparation. The native mono path also supports 2–4×, up to 6× with updated Streamline |
| [11 graphics settings, camera shake, field of view and five audio controls](docs/settings.md) | Live | Live |

For **0.5.0**, use a mono profile for frame generation. Both mods suspend NVIDIA frame generation in stereo on that version. In Part I, turn off VSync and the game's own frame generation before using the mod's multiplier.

With preparation, each mod runs DLSS-G separately for each eye and packs the matching generated views. The generated images include the interface, so check text and reticles during fast pans. [Motion correction](docs/native-stereo.md#right-eye-motion-correction) needs a reliable match between the eyes. Fine edges and surfaces visible to only one eye can still show ghosting. See the [validation plan](docs/stereo-test-plan.md).

Quiver Tweaks can supply the DLSS model, quality mode and frame multiplier on supported builds. To change the quality mode, turn off **Force DLAA** first. The 5× and 6× multipliers are experimental. At a 165 Hz output cap, 6× leaves the game about 27.5 real frames per second for input and simulation.

Each [camera pair](docs/native-stereo.md) requires two game renders. Without preparation the previous pair stays on screen while the game draws the left eye. A counter showing 100 presentations per second then means 50 new pairs per second. With 4× generation, 100 presentations per second means 25 rendered pairs and 75 generated pairs. Use DLSS or DLAA for separate temporal histories. The game's built-in TAA can mix the eyes. Viewing comfort on physical stereo hardware still needs testing.

The [stereo test plan](docs/stereo-test-plan.md) covers timing, disparity, eye order and HUD placement. See the game-specific notes for additional native settings in [Part I](docs/options-part1.md) and [Part II](docs/options-part2.md).

## Tests

Run `scripts/test` for package checks and native stereo and DLSS tests. Add `--wine` for Quiver SDK and configuration tests. For actual gameplay, use private Quiver lab instances and copies of your own saves. Chapter select can replace an autosave.

On main, use `tests/settings --package build-latest/firefly/package --package build-sl214/jackson/package` to exercise the packaged DLLs with a test Quiver connection under Wine. Use your own unstripped builds. This checks option registration, accepted and rejected changes, stereo layout and metrics without launching either game.
