# Live controls in Quiver

Open **Options** for the [profile](install.md) that launched the game. Both mods use the same pages for stereoscopic 3D, NVIDIA DLSS and graphics. Quiver saves edits to that profile and sends live changes to the running game. Options marked **Restart** take effect the next time the game starts.

To try a change for one session, use the CLI with `--live-only`. This example turns off film grain and motion blur in Part I and then returns both to the current in-game settings.

```sh
quiver mods steam:1888930 options set firefly graphics.film_grain=0 graphics.motion_blur=0 --profile "Firefly Stereo" --live-only
quiver mods steam:1888930 options set firefly graphics.film_grain=-1 graphics.motion_blur=-1 --profile "Firefly Stereo" --live-only
```

For Part II, substitute `steam:2531310`, `jackson` and `"Jackson Stereo"`. Omit `--live-only` to save the change.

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
| `output` | **Half SBS, depth** indicates recent valid depth. **Half SBS, flat** keeps the display in 3D mode with a flat image. Depth detection lags by a few frames. **Waiting for stereo output** means the requested packing hasn't started. |
| `graphics` | **Render snapshot active** means the mod has seen a compatible render settings copy. |
| `dlss` | Reports the DLSS or DLAA request and preset hint submitted to the runtime. **Waiting for DLSS** means the game hasn't evaluated DLSS recently. Driver overrides may change the final model. |
| `generation` (Jackson) | Reports the frame generation request and the runtime limit. Enable DLSS Frame Generation in the game first. Quiver rejects live requests above the reported limit. |
| `presented` (Jackson) | Streamline's last count of presents between two game queries. The game can vary the query interval, so this count cannot establish the actual multiplier. |

For stereo, select a fixed DLSS quality level in the game and start with frame generation off. See [stereo tuning](stereo.md) and [DLSS controls](dlss.md) for runtime differences between games and builds.

## Lab diagnostics

The mod reads `firefly.ini` or `jackson.ini` beside the executable at startup, then checks for edits every 250 ms while presenting. Only changed live keys replace session values. An invalid value for a recognized option leaves the previous settings in place. Use the Quiver profile controls for normal play, since Quiver manages the INI.

In Quiver Lab, inspect `firefly.log` or `jackson.log` in the run directory. A `settings reloaded` line confirms that the file was parsed. The next `Graphics snapshot` entries show the original and overridden values. Outside the lab the mod writes its log next to the executable.
