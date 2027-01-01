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

### Separate game cameras

On the build above, the engine advances a ten-clock array at the
start of each frame. Jackson pairs consecutive frames, applies a
parallel camera offset and lens shift to each, and defers the second
frame's clock deltas to the next pair. The scene record contains both
the game and secondary clock snapshots. A failed clock check cancels
the pair. Two NGX handles retain separate DLSS histories.

In a 4K development run of **Jackson → Patrol** with the game's
Streamline, DLAA preset K and DLSS 310.9.16, the
[trace check](../tests/pair_trace.py) passed for 1,138 consecutive
gameplay pairs including movement on horseback. All 2,276 GPU markers
matched the expected eye. Both clocks agreed within each pair, the
right-eye deltas were zero, and the simulation counter advanced only
after the left-eye step. There were no DLSS resets in that interval.

At separation 0.020 and convergence 3, the median disparity near
Ellie was −8 packed pixels and distant trees measured −34 pixels.
Farther down the trail, changing separation live from 0.006 to 0.012
changed the scene's median disparity from −8.05 to −16.39 pixels.
Both captures had 1 pixel of 95th-percentile absolute vertical error.
The Photo Mode control glyph stayed aligned at both separations.
A [locked Photo Mode comparison](stereo-test-plan.md#background-detail-at-a-wider-baseline)
also found background detail in one eye that was hidden in the center
view. A physical display still needs a comfort check.

A second 4K run forced zero separation in the camera test build while
keeping both renders active. The [image check](../tests/pair_views.py)
returned 0 pixels of 95th-percentile horizontal and vertical disparity
in Patrol. The zero-baseline trace passed for 341 consecutive gameplay
pairs with 682 matching GPU markers.

### 4K camera performance

Commit `a65dcef` with Streamline 2.14.16 and the updated DLSS libraries
ran alone on the RTX 5090 at 3840×2160, 165 Hz, VSync on and frame
generation off. The lab continued into Patrol and held the camera on
horseback. Live eye swapping and a separation change from 0.006 to
0.012 changed median horizontal disparity from −7 to +15 packed
pixels. The benchmark restored normal eye order and 0.006.

Quiver measured two interleaved 12-second rounds per mode with four
seconds to settle after each change. The table reports medians.
Each new stereo pair takes two presentations. The p99 column measures
one presentation interval.

| DLSS | Input | Presents/s | Pairs/s | p99 |
| --- | --- | ---: | ---: | ---: |
| DLAA M | 3840×2160 | 72.0 | 36.0 | 15.1 ms |
| Quality M | 2560×1440 | 71.6 | 35.8 | 15.1 ms |
| Quality K | 2560×1440 | 81.6 | 40.8 | 13.4 ms |

The Quiver SDK pair counter independently measured 36.0 and 36.1 pairs/s
for DLAA M. The first switch to Quality K needed 9.31 s to recreate the
DLSS features, overlapping its measurement window. The second switch
took 64 ms. Expect variation at first use and in other chapters.

### Earlier depth-based path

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

Those captures showed horizontal stretching at the image boundaries.
With the edge taper introduced in `6cef017`, the disparity test's
`--edges` check found zero and one repeated rows in the two ten-pixel
strips along the center seam at the stream crossing. The earlier capture
had 1,718 and 1,187 repeated rows. Farther along the trail, the new shader
had zero repeated rows on all four eye boundaries. The new median
disparities were −1.443% and −1.428% respectively. A physical stereo
display still needs an eye-order and comfort check.

In three consecutive 600-frame gameplay samples, all frames had fresh
depth. Mean GPU time for the stereo composite was 0.387, 0.621 and
0.561 ms per frame on the shared RTX 5090. These timings cover the
composite alone. In the same run, live `fov_scale` changes widened
the camera from 73° to 83.95° and back, and `camera_shake` changed from
1 to 0 and back to 1.

In a separate run on the same scene, switching eye order changed median
disparity from −1.193% to +1.208%. With the driver override absent,
changing the INI preset from M to K and back to M changed the corresponding
NGX creation log entries during the same process.

## Live DLAA and sound checks

The release build at `119e7fe` passed a separate Patrol check with
`--latest-dlss --streamline`, the descriptor buffer workaround, 4K at
165 Hz, dynamic DLSS targeting 60 fps, VSync on and frame generation
off. The lab's installed `dxgi.dll` matched the clean build. Only
`enabled=1`, `dlaa=1` and `model=13` differed from the packaged INI.

The table follows one continuous ride. Jackson logged the optimal DLSS
input size and NGX confirmed the selected mode. Dynamic scaling can
vary the actual input size. The compositor recorded fresh depth for
all 600 frames in each of the two intervals containing a live change.

| State | NGX mode | Optimal input | Matches | Median horizontal disparity |
| --- | --- | --- | ---: | ---: |
| On launch | DLAA | 3840×2160 | 424 | −1.195% |
| Live `dlaa=0` | Balanced | 2227×1253 | 420 | −1.193% |
| Live `dlaa=1` | DLAA | 3840×2160 | 421 | −1.201% |

All four eye edges had zero repeated rows in these three captures.
The title menu text aligned at zero horizontal offset against the
stereo boat scene. The pause menu uses a different render path.
With the [alternate HUD capture](stereo.md#hud-and-menu-depth) in
the 0.3.0 development build, its Options text aligned within 0.1 px
in a 4K Patrol test using Streamline 2.7.2. Earlier captures had
about 34 px of horizontal offset.

During Patrol, the experimental live display hook switched from DLAA to
the game's fixed DLSS Quality setting and back without leaving the scene.
NGX recorded the input width changing from 3840 to 2560 to 3840 pixels
and the performance mode changing from DLAA to MaxQuality and back.
Output stayed at 3840×2160. Stereo median disparity was −1.411% in
Quality and −1.412% after returning to DLAA. The test used Streamline
2.14.16, preset M, SDR, VSync off and native frame generation off.

The audio mixer also accepted independent live changes to master,
effects, music, dialogue and movies. The game's master level of 0.92257
became 0.69193 at a multiplier of 0.75. Restoring all five multipliers
to 1 restored the original levels in the mixer log. This checks the
values passed to the mixer. Listening quality was outside this test.

### Resolution choices in 0.3.0

The clean `8548c82` build passed a 4K Patrol test with the optional
310.9.16 runtimes and Streamline 2.14.16. The game was set to dynamic
DLSS targeting 60 fps, VSync on and frame generation off. The game's
environment contained `VKD3D_CONFIG=no_descriptor_heap` and no
`DXVK_NVAPI_DRS_*` variables. Jackson used `stereo.enabled=1`,
`dlss.scale=6`, `dlss.dlaa=0` and `dlss.model=13`.

NGX started in DLAA at 3840×2160 with preset M. Switching the model
to Recommended during gameplay produced preset K, and switching back
produced M. All 600 frames in the sample containing the changes had
fresh depth and a HUD scene copy. The Patrol capture gave 407 matches,
−1.394% median horizontal disparity, zero vertical offset at the 95th
percentile and zero repeated rows at the eye edges. Pause menu text
aligned at zero horizontal offset. [The SDK check](../tests/lab-sdk)
verified 28 live controls, five metrics, left-eye-first output and
half side-by-side stereo with depth.

With 4K output, half side-by-side stereo, fixed DLSS Quality selected
in the game, frame generation off and Streamline 2.14.16, we changed
`dlss.scale` in this order during a single Patrol session. Each change
completed successfully. NGX confirmed the new mode each time.

| `scale` | Mode | Optimal input |
| ---: | --- | --- |
| 1 | Performance | 1920×1080 |
| 2 | Balanced | 2227×1253 |
| 3 | Quality | 2560×1440 |
| 4 | Ultra Performance | 1280×720 |
| 6 | DLAA | 3840×2160 |
| 0 | Restore game setting (Quality) | 2560×1440 |

### Custom percentages after 0.3.0

In a separate development build, the lab recorded depth dimensions
at DLSS evaluation in 4K Patrol gameplay. Those dimensions can differ
from the sizes in the NGX feature creation log. This run used the
Recommended model setting, Streamline 2.14.16, stereo on, VSync off,
frame generation off and fixed DLSS Quality in the game.

| Percentage requested | Depth at evaluation | DLSS mode |
| --- | --- | --- |
| 75% | 2880×1624 | Quality |
| 55% | 2112×1192 | Balanced |
| 33% | 1280×720 | Ultra Performance |
| 100% | 3840×2160 | DLAA |
| Game setting | 2560×1440 | Quality |

At 75%, enabling the game's dynamic resolution setting with a 60 fps
target suspended the override. The engine used Balanced and varied
the evaluated size, including 3328×1872 and 3392×1912. Returning to
fixed Quality automatically restored 2880×1624 without editing the
percentage again. The restored stereo capture had 410 matches,
−1.396% median horizontal disparity and zero vertical offset at the
95th percentile.

## DLSS frame generation

### Separate generation for each camera

For stereo, leave **Frame Generation** off in the game's Display menu.
Use [Quiver's generation controls](dlss.md) with the optional updated
DLSS libraries. The test below used the game's Streamline 2.7.2, fixed
DLSS Quality, VSync off and SDR. Jackson requested DLAA K and generated
each eye separately at 3840×2160 before packing the result.

In Patrol, three 16-frame captures from the final Vulkan layer covered
2×, 3× and 4× during camera motion. The [sequence tags](../research/pairs/README.md#check-the-physical-output-with-frame-generation)
matched the correct pair, eye and interpolation phase. Tracking image
features in both eyes confirmed motion through the intermediate frames.

With synchronous presentation at 4×, a 29.981-second sample included
592 new stereo pairs and 1,776 generated pairs. This gave 19.75 new
pairs/s and 78.98 presentations/s. The 99th-percentile presentation
interval was 15.80 ms. Increasing the multiplier can reduce the rate
of new game frames and make input feel less responsive.

### 4K with the game's dynamic resolution setting

A later development build overlapped presentation and rendering.
We repeated the Patrol test with Streamline 2.14.16, 4× generation,
the game's dynamic resolution setting at 60 fps, VSync on in the
game menu, native generation off and SDR. Quiver's explicit VSync
override (`dxgi.syncInterval = 0`) changed the submitted interval
from 1 to 0. Jackson locked the DLAA minimum and maximum to the
3840×2160 output. This combination let us leave both the VSync
and dynamic resolution menu settings alone.

| DLAA preset | Sample | New pairs/s | Output frames/s | p99 interval |
| --- | ---: | ---: | ---: | ---: |
| M | 30 s | 24.13 | 96.52 | 12.02 ms |
| K | 24 s | 26.71 | 106.83 | 10.86 ms |

These are consecutive Vulkan presentations in the same view at the
stream crossing. The simulation clock advanced within 1.4 ms of the
measured duration in both samples. With preset K, a separate panning
capture showed the three intermediate views progressing in order
in both eyes. A live switch to mono and back restored paired 4× output.

### 0.6.0 release candidate

We used commit `dc2a363` with the updated DLSS and Streamline libraries.
The tested Jackson `dxgi.dll` SHA-256 was
`2cb6b9e0876410e4984c4f0fd8fdec681b6139874491a994e77909b2dabd85ed`.
The game used its 60 fps dynamic target and VSync with the same Quiver
override as above. We used DLAA K and disabled motion blur and film
grain in the mod.

At 4K in Patrol, we held the same view at the stream and changed
generation from 4× to 3×. Each sample covered 14 seconds of Vulkan
presentations with a 165 Hz cap. The SDK confirmed both multipliers.

| Multiplier | New pairs/s | Output frames/s | p99 interval |
| --- | ---: | ---: | ---: |
| 4× | 27.81 | 111.25 | 10.54 ms |
| 3× | 36.68 | 110.05 | 10.34 ms |

**3×** kept approximately the same output rate and produced 32% more
new pairs each second. A separate 12-second sample at 4× during the
title sequence reached 164.91 presentations/s.

While 3× was active, applying 2560×1440 in Display settings changed
DLSS depth and generation inputs to 2560×1440. Letting the confirmation
timer expire restored 3840×2160 and paired gameplay continued at 3×.
Jackson recreated virtual buffers both times. The fullscreen output
stayed 3840×2160 throughout, so this check did not exercise a change
of swapchain dimensions.

### Chapter change and live scaling

The same candidate ran at 4K in **Seattle Day 2**. We loaded
a completed backup in the lab, selected the first Seattle Day 2
chapter, watched part of the opening cinematic and skipped to gameplay
in the theater. Generation paused while the game compiled shaders
and resumed automatically.

In the same stationary theater view, uncapped 4× averaged 172.79
presentations/s over 16 seconds. Switching live to 3× gave 139.82
presentations/s over the next 16-second sample. The corresponding
rates of new pairs were about 43.2 and 46.6 per second. The indoor
scene was lighter than Patrol.

With generation at 2×, we then changed the game to fixed DLSS
Quality and switched Jackson from DLAA to 75% and back. The depth
and generation inputs changed to 2880×1624, then 3840×2160.
Jackson recreated both eyes' generation features on each change
and resumed generating on the second pair. Quiver reported DLAA K
and 2.0× again after the switch.

### Native mono generation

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

With the six optional Streamline 2.14.16 DLLs, the same hardware
reported a limit of five generated frames. One Patrol round measured
1.989×, 3.012×, 4.021×, 5.000× and 6.000× for the 2× through 6×
requests. Returning to the game's setting restored 2.000×. These
ratios count presentations relative to rendered frames. GPU load
varied during the run, so they don't measure a frame rate increase.

With native 2× generation and depth-based stereo active
in an earlier build, only 296 of the first 600 displayed frames
had fresh depth. Two captures had median disparity of 0% and −1.209%.
That alternation between identical views and stereo pairs can be
uncomfortable. Jackson now suppresses native frame generation when stereo
is active with nonzero separation. In the 2.14.16 run, one capture
was still flat during the transition. After the switch settled, Quiver
reported 1.00×, Jackson counted 30 presentations for 30 evaluations,
and a capture showed −1.182% median disparity. Returning to mono
resubmitted the native frame generation request successfully.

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
