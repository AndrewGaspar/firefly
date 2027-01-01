# Jackson lab notes

## Part II startup on RTX 5090

The failure was on Part II Remastered 1.6.10721.0105, NVIDIA 620.85.02
and Steam's Proton Experimental 11.0 build 20261221. The symptom was
`DXGI_ERROR_DEVICE_REMOVED` shortly after renderer initialization. The
kernel logged NVIDIA Xid 109 (context switch timeout) for `tlou-ii.exe`
and later Xid 31 (GPU memory fault). The game still reported over 20 GB
of video memory available.

For this configuration, test the descriptor buffer path with
`VKD3D_CONFIG=no_descriptor_heap`. This takes effect when the D3D12 device
is created. Restart the game after changing it. In a lab run with
`VKD3D_DEBUG=info`, check `vkd3d.log` for `VK_EXT_descriptor_buffer`
and the absence of `VK_EXT_descriptor_heap enabled`.

If Steam starts the game through `quiver steam-run`, use Quiver on the
gaming machine. Check for existing flags first and preserve them in a
comma-separated list. When the variable was previously unset, these
commands set the workaround and undo it, respectively.

```sh
quiver set steam:2531310 env.VKD3D_CONFIG=no_descriptor_heap
quiver set steam:2531310 env.VKD3D_CONFIG=
```

### Verification

The unmodded lab game ran at 3840×2160, 165 Hz with the desktop graphics
settings, including dynamic DLSS, Reflex and VSync. NVAPI reported the
existing preset M override (`0xd`). That confirms delivery of the override,
not which model the stock DLSS 310.1.0 runtime actually selected.
The game played the startup videos, opened chapter selection, loaded
Patrol, and responded to pause and movement on horseback. No new Xid
appeared during the run.

Both the failing Steam launch and the successful lab run used
vkd3d-proton build `f5210c14b390d2d`. Their pipeline cache headers had
different shader interface keys, consistent with switching descriptor
paths. The original failure had no vkd3d debug log. This is a tested lab
workaround for that configuration. The lab also has a fresh prefix,
gamescope and a separate shader cache, so it doesn't isolate the cause
or verify the desktop launch.

## Stereo validation

Jackson commit `5c67e2e` with the optional NVIDIA 310.9.16 runtimes
started in half side-by-side mode and reached horseback gameplay in
**Jackson → Patrol**. This test used the same 4K lab configuration with
the descriptor buffer workaround. The game still showed dynamic DLSS,
with frame generation off. Jackson had `enabled=1`, `dlaa=1`, `model=13`,
and otherwise default settings. The only NVIDIA DRS override in the lab
was `DXVK_NVAPI_DRS_NGX_DLSS_SR_OVERRIDE=off`.

NGX reported a 3840×2160 input and output, DLAA, and application preset M.
The game supplied a 3840×2160 depth texture. The compositor reported
fresh depth in all 600 frames of one continuous gameplay sample. Two
captures at different points on horseback gave the following results
with [the disparity test](../tests/disparity.py). Horizontal values are
percentages of one packed eye's width.

| Capture | Matches | 5th | Median | 95th | 95th absolute vertical offset |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stream crossing | 415 | −1.812% | −1.422% | −0.254% | 0 px |
| Farther along the trail | 342 | −1.758% | −1.412% | −0.315% | 1 px |

The images show some stretching at the outer edges. This test covers
the packed game image in the lab. A physical stereo display still needs
an eye-order and comfort check.

In a separate run on the same scene, switching eye order changed median
disparity from −1.193% to +1.208%. With the driver override absent,
changing the INI preset from M to K and back to M changed the corresponding
NGX creation log entries during the same process.

## DLSS frame generation

For mono gameplay, enable **Options → Display → Frame Generation →
DLSS Frame Generation** and apply the change. The game disables dynamic
resolution scaling in this mode. Leave **Max Generated Frames** at 1 to
use 2× as the game's default. Jackson's `mfg` values specify the total
output multiplier, including the rendered frame.

At 4K with DLAA, preset M and the 310.9.16 NVIDIA runtimes, the game's
Streamline 2.7.2 reported a limit of three generated frames. During
Patrol, two rounds of live changes gave these median ratios of displayed
to rendered frames in Quiver's Vulkan layer (`fg.ratio`). Each round
sampled each setting ten times at 250 ms intervals after settling for
two seconds.

| `mfg` | Request | Measured ratio |
| ---: | --- | ---: |
| 1 | Off | 1.001× |
| 2 | 2× | 2.000× |
| 3 | 3× | 3.006× |
| 4 | 4× | 4.015× |
| 0 | Restore game setting | 2.012× |

Keep frame generation **off** for stereo. With both features active
at 2× in a development build, only 296 of the first 600 displayed frames
had fresh depth. Two captures had median disparity of 0% and −1.209%.
That alternation between identical views and stereo pairs can be
uncomfortable.

## Chapter checks

On a completed original playthrough, **Story → Original → Chapters** offers
the whole campaign, including the separate Seattle days. For an outdoor
scene use **Jackson → Patrol**. Select a difficulty and confirm Start.
Chapter select writes a new autosave. Use a lab fixture and restore the
completed save between tests.

The Steam lab starts from a fresh prefix. With the game stopped, import
the corresponding Steam prefix's
`drive_c/users/steamuser/Documents/The Last of Us Part II/<SteamID>/savedata`
folder via `quiver lab fixture import`. Specify the same prefix-relative
path with `--into` and use `quiver lab fixture install`. Keep the fixture
private. The lab can display a PlayStation PC SDK missing-runtime dialog
on startup. Confirm it with Return to continue to the offline story.
