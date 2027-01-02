# Live controls in Quiver

Open **Options** for the [profile](install.md) that launched the game. Both mods use the same pages for stereoscopic 3D, NVIDIA DLSS and graphics. Quiver saves edits to that profile and sends live changes to the running game. Options marked **Restart** take effect the next time the game starts.

To try a change for one session, use the CLI with `--live-only`. This example turns off film grain and motion blur in Part I and then returns both to the current in-game settings.

```sh
quiver mods steam:1888930 options set firefly graphics.film_grain=0 graphics.motion_blur=0 --profile "Firefly Stereo" --live-only
quiver mods steam:1888930 options set firefly graphics.film_grain=-1 graphics.motion_blur=-1 --profile "Firefly Stereo" --live-only
```

For Part II, substitute `steam:2531310`, `jackson` and `"Jackson Stereo"`. Omit `--live-only` to save the change.

## Stereo 3D

With **0.9.0** builds of Firefly or Jackson, open **Options → Stereo 3D**. Turn off frame generation in the game before switching to stereo. You can change this option during play while keeping your stereo method, separation and convergence.

| Selection | `stereo.enabled` | Output |
| --- | --- | --- |
| **Auto** (default) | `auto` | Follow the display. Use half side-by-side for a 3D target and mono for a 2D target. |
| **Enable** | `true` | Request half side-by-side, including on a viewer that Quiver cannot identify. |
| **Disable** | `false` | Return to mono. |

**On an Odyssey 3D**, choose the monitor's **3D** entry under [Play on](install.md#choose-the-3d-monitor) or choose **Enable**. HypXRland identifies this panel as `sr`. That alone leaves Auto in mono.

Auto checks Quiver's launch hints first. `QUIVER_DISPLAY_STEREO` selects mono for `mono` and stereo for `hsbs` or `sbs`. Next, `QUIVER_DISPLAY_MODE` selects mono for `2d` and stereo for `3d` or `xr`. A recognized hint applies for the whole session. Both mods pack stereo at half width per eye.

Without a recognized hint, Auto checks the game window's HypXRland monitor about once a second. A monitor reporting `stereo=sbs` enables stereo. Other values or an unavailable monitor report leave the game in mono. If Auto stays flat, check for a nonzero **Eye separation** and try **Enable**. Check **Stereo output** to see what the mod is actually sending.

For a live comparison, run one line at a time in the active profile. The last line returns to Auto for this session.

```sh
quiver mods steam:1888930 options set firefly stereo.enabled=true --profile "Firefly Stereo" --live-only
quiver mods steam:1888930 options set firefly stereo.enabled=false --profile "Firefly Stereo" --live-only
quiver mods steam:1888930 options set firefly stereo.enabled=auto --profile "Firefly Stereo" --live-only
```

For Part II use `steam:2531310`, `jackson` and `"Jackson Stereo"`. To keep a selection, omit `--live-only`. Leave **Stereo 3D frames** in Quiver Tweaks on **Auto**. That separate setting lets Quiver follow the layout the mod reports.

**Upgrading from 0.7.0.** The previous **Half side-by-side 3D** toggle still works live on that version. Use the first two commands above for on and off. From 0.8.0 onward, saved on and off values select **Enable** and **Disable** respectively. A profile without a saved choice starts on **Auto**. Choose **Auto** explicitly to switch an existing profile to display detection.

## Window view

Use **Miniature world** with independent cameras for [Odyssey 3D head tracking](head-tracking.md). Press **F8** when **Window view follows** shows **Tracking eyes**. Choose **Off** to stop head movement while retaining stereo. Calibration follows the display.

## Stereo method

**Independent cameras** is the default method, including when an older profile has no method saved. It renders each eye separately and needs two scene renders per pair. Check **Stereo output** and **Eye pair** in Quiver for a completed camera pair. An unavailable camera stays flat or mono and shows the reason. The mod never switches to depth reprojection automatically.

Start with **Eye separation** at 0.006 and **Convergence distance** at 3. Objects three game units away then appear on the screen plane. Distant objects differ in horizontal position by 0.6% of one eye's width. This starting point suits close scenes such as the bedroom in Part I. Increase separation gradually in open spaces, lower it if nearby objects are uncomfortable, or set it to zero for mono. Both methods share this setting. Older profiles keep any explicitly saved value.

**Swap eyes** places the right eye on the left half of the display. With independent cameras, a new eye order takes effect on a complete pair.

To compare the methods during play, run one command at a time. **Legacy depth reprojection** generates both views from a single image and its depth buffer. **Near depth limit** and **Keep HUD at screen depth** apply only to this method.

```sh
quiver mods steam:1888930 options set firefly stereo.enabled=true stereo.method=cameras --profile "Firefly Stereo" --live-only
quiver mods steam:1888930 options set firefly stereo.method=depth --profile "Firefly Stereo" --live-only
```

### Return to version 0.3.0

To keep the current build and use its old stereo path, select **Legacy depth reprojection**. For a full rollback, exit the game and select an existing profile pinned to `0.3.0`. If you need to create one, [check the installed versions](install.md) for the label `0.3.0` first. Run the corresponding command once for your game. These examples use a single mod and share your in-game settings and saves.

```sh
quiver profiles steam:1888930 create "Firefly 0.3.0" --from "Firefly Stereo" --shared-settings --mods firefly@0.3.0
quiver profiles steam:2531310 create "Jackson 0.3.0" --from "Jackson Stereo" --shared-settings --mods jackson@0.3.0
```

[Select the copied profile in Steam](install.md#select-the-profile) and relaunch. Version 0.3.0 uses depth reprojection. Quiver keeps a custom render percentage saved in Options dormant on this version. Choose a named DLSS mode in the copy if needed. Select the original profile again to return to the camera build.

## Quiver Tweaks and DLSS

Quiver can route its standard Tweaks controls to the active mod. In a compatible profile, **Tweaks** and **Options** use the same controls during play. Quiver omits the matching driver override for that profile. A setting you chose explicitly in **Options** takes priority over Tweaks. Reset the option to let Tweaks control it again.

| Quiver Tweak | Mod option | Available values |
| --- | --- | --- |
| `dlss.sr.scale` and `dlss.sr.ratio` | `dlss.scale` | Game, DLAA, Quality, Balanced, Performance, Ultra Performance, Custom |
| `dlss.sr.model` | `dlss.model` | J and K in stock Jackson, Recommended and J through M with updated runtimes |
| `dlss.fg.frames` | `dlss.mfg` | 2× through 6× with preparation, subject to GPU support. Jackson also supports the game's generator in mono. |

Turn off **Force DLAA** where available to change the render resolution. This switch preserves the native-resolution lock in older profiles. Firefly requires the [updated DLSS runtime](build.md) for DLAA. With Part I's original library, 100% requests DLSS Quality at native resolution. Turn off in-game frame generation before changing resolution. Both games rebuild rendering resources during play. Dynamic frame generation remains unsupported.

For a custom size, choose a fixed DLSS quality in the game, turn off dynamic resolution and enter **50–100** under **DLSS render resolution**. In Tweaks, choose **Custom** and set the percentage. It applies to width and height. At 4K, 75% requests about 2880×1620, with small adjustments for buffer alignment. Wait a moment after moving the slider for the renderer to resize.

**33%** uses Ultra Performance at one third of each dimension. DLSS reports no supported size from 34% to 49%. Choosing a percentage in that gap blocks just the resolution override and leaves your other Tweaks in effect. Turn off the game's own frame generation before selecting a custom size.

With updated runtimes, **Recommended (latest)** follows [NVIDIA’s DLSS 4.5 recommendations](https://www.nvidia.com/en-us/geforce/news/nvidia-app-dlss-4-5-dynamic-multi-frame-generation-available-now/). It selects M for Performance, L for Ultra Performance and K for the other modes, including DLAA. Choose a letter to use that preset at every resolution, or **Game setting** to keep the game's own choice.

For example, after installing Firefly with updated runtimes, select Balanced with preset K for all displays in the stereo profile. Then check the launch plan.

```sh
quiver tweaks set steam:1888930 dlss.sr.scale=balanced dlss.sr.model=K --profile "Firefly Stereo" --all-displays
quiver tweaks plan steam:1888930 --profile "Firefly Stereo"
```

Check that the plan names Firefly or Jackson as the provider. An explicit environment variable in the launch profile or Steam can still affect the driver's final choice. Updating runtime libraries and changing the launch environment require a restart.

### Which Tweaks need a restart?

Use `quiver tweaks plan` to check which settings your profile and hardware support. A launch-only change takes effect the next time you start the game.

| Quiver Tweak | Why it waits |
| --- | --- |
| DLSS version and indicator, Frame Generation model | The NVIDIA runtime reads these settings during startup. **DLSS version** also requires the NVIDIA updater. |
| Smooth Motion | The driver loads its frame generation layer at launch. Leave it off when using DLSS Frame Generation. |
| Vertical sync, Max frames in flight and HDR output | Quiver configures the graphics and presentation settings before the game starts. |
| Variable refresh | Quiver applies your display preference when the game starts and restores it when you exit. |

**Max frame rate** can change live through Quiver Sight. Without Sight, it uses the launch-time limiter. Leave **Stereo 3D frames** on **Auto** to follow the [mod's stereo selection](#stereo-3d).

Quiver’s texture filtering and LOD bias overrides target older Direct3D games. Neither game uses them. Use the game's own low-latency settings where available.

## Frame generation with independent cameras

The experimental controls in 0.6 require [updated NVIDIA runtimes](build.md). Use a [separate profile for generation](install.md#add-a-separate-stereo-mfg-profile) so you can return to ordinary stereo without changing its settings.

1. In the game, turn off frame generation and HDR. Choose fixed-quality DLSS. In Part II, Dynamic 60 can stay on with [a named DLSS mode](dlss.md#live-model-and-resolution-changes) in Quiver from 0.7.0. On 0.6.1 use DLAA for that combination. Turn off VSync in the game or use the profile override below.
2. In Quiver, set [Stereo 3D](#stereo-3d) to **Auto** on a recognized 3D display or **Enable** to request stereo directly. On 0.6 and 0.7 turn on **Half side-by-side 3D**. Choose **Independent cameras** and select **DLAA (native)** or another named DLSS mode.
3. Turn on **Prepare DLSS frame generation** and restart the game. This startup choice reserves extra buffers. Turn it off and restart to release them.
4. Start at **2×**. Check **Eye pair** and **Presents per frame/pair** during gameplay. A steady reading near 2 means the mod is presenting about two frames per rendered stereo pair. A request alone does not confirm generation.

Adjust the multiplier or output cap while playing. The cap includes generated frames. **No fixed cap** (`dlss.mfg_hz=0`) keeps mono uncapped and spaces generated stereo frames according to the measured time between pairs. At a 165 Hz cap, 6× allows just 27.5 newly rendered pairs per second, which can make input feel less responsive. Choose a lower multiplier if that happens.

Legacy depth reprojection pauses generation. Custom sizes require fixed-quality DLSS and the prepared path pauses generation until the new image and guide sizes match. In Jackson, leave preparation off to use the game's own DLSS frame generation in mono. Enable that mode in the game first. The original Streamline runtime supports up to 4× this way, and the updated runtime supports up to 6×.

### Turn off VSync in just one profile

Set **Tweaks → Vertical sync** to **Off** in your prepared profile before launch. The following Part I example applies to every display for that profile.

```sh
quiver tweaks set steam:1888930 sync.vsync=off --profile "Firefly Stereo MFG" --all-displays
quiver tweaks plan steam:1888930 --profile "Firefly Stereo MFG"
```

Check the plan for `dxgi.syncInterval = 0` or `VKD3D_SWAPCHAIN_PRESENT_MODE=IMMEDIATE`. On a prepared SDR swapchain, the mod applies that launch override to both generated and real frames when the game requests a regular one-refresh interval. Look for **VSync off** in the generation metric. The mod leaves the game's preferences and presentation flags alone. **Off, without tearing** is a separate mode and does not activate this override.

To restore the game's choice, replace `sync.vsync=off` with `sync.vsync=app` and relaunch. A conflicting custom launch setting can still take priority.

If **Frame generation request** says **Turn off VSync** even though the profile says Off, turn VSync off in the game's Display menu. Keep in-game frame generation off. On desktop Steam launches with Quiver `9efd6ab`, we saw the mod receive the right settings while Steam received the game-level environment. The launch log lacked the profile's VSync override and NVIDIA applied a different driver preset. Check `steam-run.log` if the profile preview and runtime disagree. The in-game VSync switch also affects other profiles that share the game's settings.

If **Neural rendering** still says **Off** after the blocker clears, toggle it off and back on. A saved selection can survive a rejected live request. Check for **Active** before comparing looks.

## Compare DLSS 5 with the original image

Only [private neural rendering builds](build.md#private-neural-rendering-builds) include the **DLSS 5** page. Use a separate profile with your own compatible runtime. Turn on DLSS or DLAA and turn off HDR and in-game frame generation. Use mono or **Independent cameras**. To use the mod's frame generation too, follow the [preparation steps](#frame-generation-with-independent-cameras) before launching.

Start with a close face in steady light. Enable **DLSS 5 neural rendering** and try **Subtle**, model **B**, with **Blend** at 1. Turn **Show original** on and off to compare without losing your adjustments. Check **Neural rendering** for the current look, model and blend. If skin or facial contours change too much, reduce **Blend**. Zero shows the original.

| Look | Maximum blend | Tone | Structure | Skin detail |
| --- | ---: | ---: | ---: | ---: |
| Subtle | 68% | 0 | 1.2 | 0 |
| Balanced | 85% | 0.1 | 1.6 | 0.15 |
| Full | 100% | 0.5 | 2 | 0.5 |

**Blend** scales the selected look. At 0.5, Subtle mixes in up to 34% of the processed image. **Neural model** selects A, B or C independently from the DLSS upscaling preset. **Tone** controls brightness and color changes. **Structure** controls surface detail. **Skin detail** adjusts structure on automatically detected skin. The mask can miss facial features, so a value of zero cannot guarantee an unchanged face. Manual values persist across looks. Choose **Follow look** to use the table again.

For a comparison without saving any edits, run these commands one at a time while DLSS 5 is active. The first shows the original and the second restores the selected look.

```sh
quiver mods steam:1888930 options set firefly dlss.neural_original=1 --profile "Firefly Stereo DLSS 5" --live-only
quiver mods steam:1888930 options set firefly dlss.neural_original=0 --profile "Firefly Stereo DLSS 5" --live-only
```

For Part II use `steam:2531310`, `jackson` and `"Jackson Stereo DLSS 5"`. Substitute your own profile name if different.

## Camera comfort

Both controls apply during play. Use `comfort.camera_shake=0` to suppress shake, or choose a fraction such as 0.5 for half the strength. Adjust `comfort.fov_scale` from 0.90 to 1.15 to narrow or widen the field of view. The game can still override the view for a specific camera. Return either control to 1 for the game's normal behavior.

## Audio

Lower all sound with `audio.master`, or adjust `audio.sfx`, `audio.music`, `audio.dialog` and `audio.movie` individually. A multiplier of 0 mutes a channel and 1 restores the current in-game setting. These controls affect the game's mixer during play and leave the volume sliders in the game menu alone.

## Graphics

The mod changes the renderer's copy of the display settings each frame. The in-game menu still shows your original values. Select **Game setting** (`-1`) to use the current value from the game, even if you changed it after applying the override.

| Option under `graphics.` | Override |
| --- | --- |
| `film_grain`, `chromatic_aberration`, `lens_dirt` | Intensity from 0 to 1 |
| `depth_of_field` | 0 off, 1 cinematics only, 2 always |
| `motion_blur`, `contact_shadows` | 0 off through 4 ultra |
| `lens_flares` | 0 off, 1 low, 2 high |
| `dynamic_shadows`, `reflections`, `cloud_reflections` | 0 off, 1 on |
| `half_res_bloom` | 0 full resolution, 1 half resolution |

These controls are experimental. The renderer can skip an effect in a given scene or lack the resources for a higher quality level. Both games have passed live tests changing the eleven values to zero and restoring their defaults in gameplay. The tests checked the values the renderer received. They did not compare images at every quality level.

The mod checks the executable and the instructions that copy display settings. If these change in a game update, graphics overrides stay disabled. Look for `Graphics snapshot unavailable` in the mod log.

## Check what took effect

An accepted change can still depend on a game setting or a frame with valid depth. Look for these values in Quiver's metrics. Metric IDs start with `firefly.` or `jackson.`.

| Metric | Meaning |
| --- | --- |
| `output` | **Half SBS, cameras** shows a complete camera pair. **Half SBS, depth** indicates recent valid depth for legacy reprojection. **Half SBS, flat** keeps the display in 3D mode with a flat image. **Mono** means the display is receiving a single view. |
| `eyes` | Shows the last complete pair number or the reason a pair is unavailable. A pair can repeat while the next left eye renders. **Split DLSS history** means the eyes use separate histories. **Reset requested** means the mod asked DLSS to discard history. **No DLSS history** means DLSS is inactive. If TAA leaves trails between the eyes, try fixed-quality DLSS. |
| `graphics` | **Render snapshot active** means the mod has seen a compatible render settings copy. |
| `dlss` | Reports the DLSS or DLAA request and preset hint submitted to the runtime. **Waiting for DLSS** means the game hasn't evaluated DLSS recently. Driver overrides may change the final model. |
| `generation` | Reports the requested multiplier, generation mode and runtime limit, or the reason generation is waiting. Quiver rejects live requests above the supported limit. |
| `presented` | Average DXGI presents per rendered mono frame or complete stereo pair. Zero means no recent measurement. |
| `neural` (private builds only) | Shows the active look, model and relative blend. **Original** means comparison is on or blend is zero. A blocker explains why processing is unavailable. |

The generation metrics appear in Jackson and the optional NVIDIA runtime build of Firefly. See [frame generation with independent cameras](#frame-generation-with-independent-cameras) for setup.

### Base FPS and the performance overlay

From 0.7.1, the updated-runtime builds of both mods supply Quiver's HUD with measured rates when its own frame counters have no samples. In independent stereo, one new pair counts as one real frame. A held left eye or a repeat of an old pair adds no new gameplay frame. At a steady 4×, for example, 31 new pairs and 93 generated pairs per second produce 124 displayed pairs per second.

Updated-runtime builds from 0.8.0 report `base_views` with the Quiver role `frame.base.views`. A complete independent camera pair reports 2. Switching live to mono or depth reprojection returns it to 1. This also happens when native frame generation takes over.

Quiver versions that ignore this role may count a Reflex marker for each eye. The HUD can then show 2× while the mod presents 4×. In a custom HUD layout, select the mod's own `base_fps`, `generated_fps` and `fg_ratio` metrics with the `firefly.` or `jackson.` prefix. To compare them with Quiver's counters during play, run the matching command.

```sh
quiver perf watch steam:1888930 --metrics 'fps,fps.base,fps.generated,fg.ratio,firefly.base_views,firefly.base_fps,firefly.generated_fps,firefly.fg_ratio,firefly.presented' --count 5
quiver perf watch steam:2531310 --metrics 'fps,fps.base,fps.generated,fg.ratio,jackson.base_views,jackson.base_fps,jackson.generated_fps,jackson.fg_ratio,jackson.presented' --count 5
```

**Frame generation request** shows what the mod is trying to do. The mod's multiplier follows successful presentations. Give it a moment to settle after a change. Keep the game's own frame generation off for the mod's stereo path.

For stereo, select a fixed DLSS quality level in the game and start with frame generation off. See [stereo tuning](stereo.md) and [DLSS controls](dlss.md) for runtime differences between games and builds.

## Lab diagnostics

The mod reads `firefly.ini` or `jackson.ini` beside the executable at startup, then checks for edits every 250 ms while presenting. Only changed live keys replace session values. An invalid value for a recognized option leaves the previous settings in place. Use the Quiver profile controls for normal play, since Quiver manages the INI.

In Quiver Lab, inspect `firefly.log` or `jackson.log` in the run directory. A `settings reloaded` line confirms that the file was parsed. The next `Graphics snapshot` entries show the original and overridden values. Outside the lab the mod writes its log next to the executable.
