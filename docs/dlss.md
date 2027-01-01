# DLSS controls

Choose a fixed DLSS quality mode in the game. The overrides modify an existing DLSS session and leave other upscalers alone. Quiver Tweaks can supply a render resolution, model and frame generation multiplier when the installed variant advertises support. Check for driver-level overrides before comparing models.

| Quiver control | Firefly | Jackson |
| --- | --- | --- |
| DLSS render resolution | Live on supported game builds | Live on supported game builds |
| Force DLAA | Requires the updated DLSS runtime | Live with DLSS active |
| DLSS model | Live with the optional runtime | Live with DLSS active |
| Frame generation multiplier | Live 2–6× after optional startup preparation | Live 2–4× or up to 6× with newer Streamline |
| Frame generation cap | Live while prepared | Game and Streamline handle pacing |
| DLSS 5 neural rendering | Live in the private build | Live in the private build |

**Use a mono profile for frame generation.** Both mods suspend NVIDIA generation while stereo has nonzero separation. Jackson restores the requested multiplier on returning to mono. Interpolating a packed stereo image with mono guides can produce alternating flat and stereo frames. If the game uses FSR frame generation, turn it off before using stereo.

## Independent cameras and temporal history

For [independent cameras](stereo.md#independent-cameras), choose DLSS or DLAA and check **Eye pair** in Quiver during gameplay. **Split DLSS history** means that NGX is using a separate Super Resolution feature for each eye. Each feature accumulates samples from the same eye across consecutive pairs. The two renders share the pair's jitter and simulation time.

The game owns the left-eye feature. The mod creates the right-eye feature on the first stereo evaluation, using the same resolution, quality, flags and preset hints. Camera cuts, missing pairs and switches between mono and stereo invalidate affected histories. Returning to mono keeps the second feature allocated until the game releases its own feature. Live model or resolution changes can recreate both features and cause a brief hitch.

**Reset requested** means the mod asked Streamline to discard history each render because separate histories were unavailable. Fine detail may shimmer in this mode. **No DLSS history** can appear in menus or when a different upscaler is active. The game's built-in TAA has no verified per-eye history or reset path. It can mix the previous eye into the current image.

To verify a gameplay capture in the lab, set `QUIVER_PAIR_TRACE=1` and run `python3 tests/pair_trace.py LOG --first N --last M --gpu` for a continuous range of completed pairs. The checker compares camera origins, projection, jitter, NGX handle identity and GPU markers. A deliberate one-eye pulse diagnostic uses asymmetric camera offsets and falls outside this check.

## Choosing a runtime

The inspected Steam builds contain Streamline 1.4.7 and DLSS 3.1.2 in Part I, Streamline 2.7.2 and DLSS/G 310.1.0 in Part II. The default build preserves those files. For both games, [build with the optional 310.9.16 runtimes](build.md) to request presets J, K, L or M. Jackson also exposes J and K with the original runtime.

In the optional builds, **Recommended** (`model=1`) follows [NVIDIA's per-mode guidance](https://www.nvidia.com/en-us/geforce/news/nvidia-app-dlss-4-5-dynamic-multi-frame-generation-available-now/). It requests K for DLAA, Quality and Balanced, M for Performance and L for Ultra Performance. A fixed preset applies to all modes. The [NVIDIA SDK](https://github.com/NVIDIA/DLSS/blob/v310.9.16/include/nvsdk_ngx_defs.h) notes that J trades less ghosting in some scenes for more flicker. Selecting **Game setting** restores the application's requests.

For Jackson with a compatible GPU, `scripts/build --latest-dlss --streamline jackson` stages the six matching production plugins from [Streamline 2.14.16](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16). These unlock the runtime's higher frame generation limit on the RTX 5090. The script verifies the SDK archive and each DLL. See the [build instructions](build.md) for the isolated output path.

## Setting up frame generation

### Firefly

Part I includes FSR 3.1 frame generation. Its original Streamline installation lacks DLSS-G. Firefly's optional build uses the game's NGX session and a separate D3D12 presentation path. This is experimental.

1. Use the `--latest-dlss` build. Select **Prepare DLSS frame generation** before launch. The corresponding INI key is `prepare_mfg=1` under `[dlss]`.
2. Use fixed-quality DLSS with stereo, HDR, VSync and the game's own frame generation off. The game may restore VSync on startup. Check the display menu if the multiplier stays unavailable.
3. Once the scene is running, select 2× to 6× up to the limit reported by NGX. **Off** and **Game setting** both stop Firefly from generating frames. Turn off preparation at the next launch to remove the virtual buffers and their extra copy.
4. Set a cap for the combined output if desired. The live `mfg_hz` value accepts 60–480 Hz or 0 for uncapped. On a 165 Hz display, try 165 with 2× first. The cap runs on the game's presentation thread. At 4× and 165 Hz the maximum real-frame rate is about 41 fps. **At 5× and 6× the same cap allows only 33 and 27.5 real fps respectively.** Input may feel less responsive even when motion appears smooth.

The game uses a three-buffer rotation even when additional frames advance the physical swapchain. Firefly keeps those indices independent. It captures depth and motion at DLSS evaluation, checks that the command list reached the presenting queue, saves the real image and requests intermediate frames at presentation time. Menus without new DLSS inputs pass through. There is no separate HUD layer for interpolation.

At 4K DLAA and 4×, budget about 760 MiB for the virtual buffers, guide copies, saved real frames and generated images alone. NGX and driver allocations are additional. Turning generation off keeps these resources ready for a live restart. If the render size changes, generation waits for 30 consecutive frames at a stable size before rebuilding the feature.

### Jackson

Enable DLSS Frame Generation in the game first. The game controls Reflex, tagged buffers, swapchain setup and temporary pauses. The mod can suppress generation or request a fixed multiplier up to the runtime's reported maximum. A 4× request adds three images per real frame. Select **Game setting** to restore the multiplier last requested by the game.

If Streamline rejects a request to disable DLSS frame generation or reports unfamiliar options, Jackson stays in mono. Turn off frame generation in the game to resume stereo.

## Live model and resolution changes

Choose **DLSS render resolution** to request Quality, Balanced, Performance, Ultra Performance or DLAA. **Game setting** passes through the game's mode. **Force DLAA** takes priority over this selection for compatibility with existing profiles. Turn it off to use a different resolution or let Quiver Tweaks supply the scaling mode.

For a custom percentage, turn off frame generation and dynamic resolution and choose a fixed DLSS quality. The mod waits for live DLSS input and checks both dimensions against the runtime's minimum and maximum. A saved percentage may take a moment to apply after launch. Return to a named mode before enabling frame generation.

* **50–99%** scales width and height, rounded to eight pixels. The mod uses the nearest supported Performance, Balanced or Quality mode. **Recommended** follows that mode, so a 50% request typically selects M and 75% selects K.
* **33%** uses Ultra Performance's exact one-third size. The tested runtimes report no supported mode in the gap from 34% through 49%.
* **100%** requests native DLAA where available. Part I's original DLSS 3.1.2 library returned no valid size for DLAA. Stock Firefly can instead request Quality at 100% if the runtime allows native dimensions. Choose the updated runtime for an explicit DLAA request.

DLAA requests Streamline mode 6 for both optimal render size and evaluation. A change to render size requires buffer reallocation. Check the mod log for matching input and output sizes and confirm the tagged depth extent during gameplay.

For live resolution changes in either game, turn off frame generation first. Jackson switched from 4K DLAA to Balanced and back with the original Streamline 2.7.2. We also tested [switching between DLAA and fixed DLSS Quality](jackson.md#live-dlaa-and-sound-checks) during gameplay with Streamline 2.14.16.

* **Firefly** intercepts the legacy settings and constants queries. Its Streamline version lacks preset fields, so it supplies six preset hints during NGX Super Sampling creation. For live DLAA or model changes, turn off frame generation and keep DLSS active. Firefly asks the engine to drain its queue, release Streamline resources and recalculate the render size. On an RTX 5090 this took about 38–54 ms during stereo gameplay. A brief hitch is normal.
* **Jackson** wraps the functions the game obtains through [Streamline](https://github.com/NVIDIA-RTX/Streamline/tree/v2.7.2/include). It retains the original scene options and reapplies a changed preset at DLSS evaluation. Unknown structure versions and chained extensions pass through.

## Lab evidence

At 3840×2160, Firefly's DLSS evaluation received depth buffers measuring 2880×1624 at 75%, 2112×1192 at 55%, 1280×720 at 33% and 3840×2160 at 100%. Returning to the game's Quality setting restored 2560×1440. In Quiver Lab, compare `DLSS custom scale` in the mod log with `DLSS evaluated depth` after each change. The size recorded at NGX creation can differ from the size used each frame.

Both games confirmed DLAA at 3840×2160 with the optional runtimes. Firefly created Super Sampling with hint K. Jackson's NGX log confirmed changes between M and K. Quiver recorded these ratios during 4K Patrol gameplay on an RTX 5090 with DLAA and stereo off.

| Jackson Streamline | 2× | 3× | 4× | 5× | 6× | Game setting restored |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2.7.2 | 2.000 | 3.006 | 4.015 | — | — | 2.012 |
| 2.14.16 | 1.989 | 3.012 | 4.021 | 5.000 | 6.000 | 2.000 |

At 1080p, Firefly produced 1,495 successful extra presents over 1,500 evaluated frames at 2×. Stable 300-frame intervals at 3× and 4× produced 600 and 900 extra presents. Patch samples at 4× showed successively smaller differences from the real frame, consistent with temporal interpolation. An early prototype stalled during creation. Subsequent tests used the presenting queue's native device. The first 5× and 6× trials missed overlapping captures. With a separate queue of pending captures, a 6× trial at a 240 Hz cap produced 2,995 extra presents over 600 real frames. The counters record presentation calls and cannot establish monitor cadence or interpolation quality.

In a separate 3840×2160 Firefly run, the RTX 5090 used 2560×1440 DLSS Quality inputs and a 165 Hz cap. Stable gameplay windows measured 164.9–165.0 calls per second at 2×, 165.0 at 3×, 164.7–165.0 at 4×, 161.1–164.8 at 5× and 160.3–162.4 at 6×. The cap is an upper bound. Some title-screen windows at 2× fell to 110 calls per second. With generation off, live Performance, Balanced, Quality and Ultra Performance changes requested input sizes of 1920×1080, 2227×1253, 2560×1440 and 1280×720.

In the lab, set `FIREFLY_FG_METRICS=1` for timing and patch differences. `FIREFLY_FG_VSYNC=1` tests interval-one presents with flags zero and bypasses the software cap. Run `tests/dlss` for host-side checks of the two API generations, model restoration, stereo suppression, feature unload and multiplier guardrails.

## DLSS 5 lab experiment

[NVIDIA's public SDK releases](https://github.com/NVIDIA/DLSS/releases) omit neural rendering. Like the [Pharos experiment](https://github.com/AndrewGaspar/ac-dlss/blob/main/docs/DLSS5.md), this path uses an owner-supplied runtime. Neither mod downloads or distributes it. See [private build instructions](build.md#private-neural-rendering-builds).

Use the private variant with fixed-quality DLSS and stereo, frame generation preparation, in-game frame generation, HDR and VSync off. The `dlss.neural` control is off by default. Both games support live activation with the private `--latest-dlss --neural` build. Jackson can also use `--streamline`. The mods borrow the game's NGX session and use its existing application identity. The experiment processes the full SDR image, including any HUD and menus.

At 4K, Firefly switched neural rendering on, off and back on with DLSS Quality. The RTX 5090 averaged 9.174 ms per neural rendering pass over 600 samples. Enabling stereo suspended the effect. During 4K Patrol gameplay, Jackson switched neural rendering on and back off with DLAA and preset M active. The RTX 5090 averaged 8.799 ms over 240 samples with Streamline 2.7.2 and 9.315 ms over 360 samples with 2.14.16. Concurrent GPU workloads varied between runs. Allow extra time for the first activation while NGX initializes the network.

In Quiver Lab, `FIREFLY_DLSSNR=1` or `JACKSON_DLSSNR=1` measures offscreen inference via GPU timestamps. Mode 2 allows the output to reach the back buffer. At 1920×1080 with 1280×720 depth and motion guides, Firefly recorded 2,040 successful offscreen samples averaging 3.623 ms on the RTX 5090. A second run showing the result reached 3,360 samples at 1.735 ms mean GPU time. These times exclude input and output copies. Concurrent GPU work varied between runs.
