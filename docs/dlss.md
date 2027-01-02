# DLSS controls

Enable DLSS in the game. Choose a fixed quality for custom percentages. Jackson also supports [named modes with a dynamic target](#live-model-and-resolution-changes). The overrides modify an existing DLSS session and leave other upscalers alone. Quiver Tweaks can supply a render resolution, model and frame generation multiplier when the installed variant advertises support. Check for driver-level overrides before comparing models.

| Quiver control | Firefly | Jackson |
| --- | --- | --- |
| DLSS render resolution | Live on supported game builds | Live on supported game builds |
| Force DLAA | Requires the updated DLSS runtime | Live with DLSS active |
| DLSS model | Live with the optional runtime | Live with DLSS active |
| Frame generation multiplier | Live 2–6× after optional startup preparation | Live 2–6× after startup preparation. Native mono supports up to 4× or 6× depending on Streamline. |
| Frame generation cap | Live while prepared | Live while prepared |
| DLSS 5 neural rendering | Live in the private build | Live in the private build |

For stereo with frame generation, use **Independent cameras** and [prepare the mod's DLSS frame generation path](#setting-up-frame-generation) before launch. Leave the game's own frame generation off. This experimental option requires updated NVIDIA runtimes. Legacy depth reprojection pauses generation.

## Independent cameras and temporal history

For [independent cameras](stereo.md#independent-cameras), choose DLSS or DLAA and check **Eye pair** in Quiver during gameplay. **Split DLSS history** means that NGX is using a separate Super Resolution feature for each eye. Each feature accumulates samples from the same eye across consecutive pairs. The two renders share the pair's jitter and simulation time.

The game owns the left-eye feature. The mod creates the right-eye feature on the first stereo evaluation, using the same resolution, quality, flags and preset hints. Camera cuts, missing pairs and switches between mono and stereo invalidate affected histories. Returning to mono keeps the second feature allocated until the game releases its own feature. Live model or resolution changes can recreate both features. In Part I the [first switch from M to K](motion-checks.md#firefly--pittsburgh) paused rendering for 9.7 seconds. Try a new model at the title screen before loading a save.

**Reset requested** means the mod asked Streamline to discard history each render because separate histories were unavailable. Fine detail may shimmer in this mode. **No DLSS history** can appear in menus or when a different upscaler is active. The game's built-in TAA has no verified per-eye history or reset path. It can mix the previous eye into the current image.

To verify a gameplay capture in the lab, set `QUIVER_PAIR_TRACE=1` and run `python3 tests/pair_trace.py LOG --first N --last M --gpu` for a continuous range of completed pairs. The checker compares camera origins, projection, jitter, NGX handle identity and GPU markers. A deliberate one-eye pulse diagnostic uses asymmetric camera offsets and falls outside this check.

## Choosing a runtime

The inspected Steam builds contain Streamline 1.4.7 and DLSS 3.1.2 in Part I, Streamline 2.7.2 and DLSS/G 310.1.0 in Part II. The default build preserves those files. For both games, [build with the optional 310.9.16 runtimes](build.md) to request presets J, K, L or M. Jackson also exposes J and K with the original runtime.

In the optional builds, **Recommended** (`model=1`) follows [NVIDIA's per-mode guidance](https://www.nvidia.com/en-us/geforce/news/nvidia-app-dlss-4-5-dynamic-multi-frame-generation-available-now/). It requests K for DLAA, Quality and Balanced, M for Performance and L for Ultra Performance. A fixed preset applies to all modes. The [NVIDIA SDK](https://github.com/NVIDIA/DLSS/blob/v310.9.16/include/nvsdk_ngx_defs.h) notes that J trades less ghosting in some scenes for more flicker. Selecting **Game setting** restores the application's requests.

For Jackson with a compatible GPU, `scripts/build --latest-dlss --streamline jackson` stages the six matching production plugins from [Streamline 2.14.16](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16). These raise the native mono limit from 4× to 6× on the RTX 5090. Prepared generation uses NGX directly and supports 6× with either Streamline version when the driver reports five generated frames. The script verifies the SDK archive and each DLL. See the [build instructions](build.md) for the isolated output path.

## Setting up frame generation

### Independent cameras in both games

1. Install the `--latest-dlss` build. Disable in-game frame generation and HDR. Use a fixed DLSS quality level. In Jackson you can also keep the game's dynamic target and choose a [named mode](#live-model-and-resolution-changes) in Quiver. Turn VSync off in the game or [set Vertical sync to Off in Quiver Tweaks](settings.md#turn-off-vsync-in-just-one-profile).
2. Turn on **Prepare DLSS frame generation** in Quiver and restart. The corresponding INI key is `prepare_mfg=1` under `[dlss]`. Preparation reserves extra buffers.
3. For stereo, choose **Independent cameras**. Set [Stereo 3D](settings.md#stereo-3d) to **Auto** on a recognized 3D display or **Enable** to request stereo directly. On 0.6 and 0.7 use the **Half side-by-side 3D** toggle. For native-resolution anti-aliasing, select **Force DLAA** or choose **DLAA** under **DLSS render resolution**.
4. Start at **2×** and check **Presents per frame/pair** during gameplay. Four presentations per pair at 4× consist of three interpolated stereo images and one fully rendered pair. **Off** and **Game setting** both stop direct generation. Clear the preparation option and restart to release the buffers.
5. Set `mfg_hz` to 60–480 Hz for a combined output cap, or 0 for no fixed cap. Stereo pacing also accounts for the measured time between pairs. On a 165 Hz display, try 165 with 2× first. At 4× the cap allows at most 41.25 new pairs per second. **At 5× and 6× the same cap allows only 33 and 27.5 pairs per second.** Input can feel less responsive even if the display updates smoothly.

Each mod uses the game's NGX session. At each DLSS evaluation it captures that eye's motion vectors, depth and camera constants. Generation waits until both captures reach the presenting queue and the two full-resolution colours belong to the same pair. Each eye has its own DLSS-G feature. The presenter packs left and right interpolations at the same point in time into a single half-SBS image, then restores the real pair after the last interpolation. The final game images include the HUD, so moving text and indicators may show interpolation artifacts.

A virtual swapchain lets the game advance its logical buffer without displaying an unfinished left eye. Menus without new DLSS inputs pass through. Generation skips invalid pairs and warms up after camera cuts. When a live generation feature sees a different input size, the mod waits for 30 stable pairs before rebuilding it. A full display reset releases the old feature and allows immediate creation at the new size. Switching back to mono with preparation enabled uses one DLSS-G feature.

Memory use grows with resolution and multiplier. At 3840×2160 with 32-bit colour and 4× generation, three in-flight pairs can require about 570 MiB just for the 18 generated eye images. Guide copies, saved images, virtual buffers, NGX and driver allocations are additional. After reducing the multiplier or switching generation off, the mod releases surplus output images as the GPU finishes with them.

For a lab check, set `QUIVER_PAIR_TRACE=1` and `FIREFLY_FG_METRICS=1`. Run `python3 tests/mfg_trace.py LOG --first N --last M --multiplier 4` over a steady range of completed pairs at 4×. The checker expects six successful NGX evaluations, three generated presents and one real present in each group. It measures the API boundary. To verify the images reaching the display pipeline, check the [captured stereo output](../research/pairs/README.md) too.

### Native frame generation in Jackson

For mono play with **Prepare DLSS frame generation** off, enable DLSS Frame Generation in the game. The game controls Reflex, tagged buffers, swapchain setup and temporary pauses. Jackson can suppress generation or request a fixed multiplier up to the runtime's reported maximum. Select **Game setting** to restore the multiplier last requested by the game.

If Streamline rejects a request to disable DLSS frame generation or reports unfamiliar options, Jackson stays in mono. Turn off frame generation in the game to resume stereo.

## Live model and resolution changes

Choose **DLSS render resolution** to request Quality, Balanced, Performance, Ultra Performance or DLAA. **Game setting** passes through the game's mode. **Force DLAA** takes priority over this selection for compatibility with existing profiles. Turn it off to use a different resolution or let Quiver Tweaks supply the scaling mode.

Jackson honours **Quality**, **Balanced**, **Performance** and **Ultra Performance** even with a dynamic target in the game. Streamline supplies the recommended size. Jackson checks both dimensions against the supported range and fixes the minimum and maximum to that size. **DLAA** separately requests the full output resolution.

Part II also chooses a render size every frame. With Dynamic 60 and **Game setting** at launch, a startup-only override left both eyes rendering at 3840×2160 even after switching to Quality. Jackson now applies the fixed size during frame setup whenever one of the four upscaling modes is active. The game's dynamic controller keeps running, and the menu and saved target stay unchanged. Select **Game setting** to follow the game's choices again.

We checked both launch modes at 4K with Dynamic 60. Starting on **Game setting** and switching live through Quality, DLAA and Quality gave 2560×1440, 3840×2160 and 2560×1440 inputs. Starting on **Quality**, switching to Game and returning to Quality produced the same sequence of sizes. The game's own choice can vary with load.

For **DLAA**, Streamline must confirm native size as both the ideal and maximum. In a 4K Patrol run with a 60 fps dynamic target, the reported minimum rose from 3802×2138 to 3840×2160. Both eye features kept 3840×2160 guides with stereo generation active.

For a custom percentage, turn off in-game frame generation and dynamic resolution and choose a fixed DLSS quality. The mod waits for live DLSS input and checks both dimensions against the runtime's minimum and maximum. A saved percentage may take a moment to apply after launch. Prepared generation pauses while the game rebuilds and until the actual guide size matches the confirmed request. Both games switched from 4K DLAA to 75% (2880×1624 input) and back with 2× stereo generation active. In Jackson’s Seattle Day 2 test, each display reset created new left and right features. The first pair warmed the histories and the second resumed interpolation. Return to a named mode before enabling Jackson’s in-game generation.

* **50–99%** scales width and height, rounded to eight pixels. The mod uses the nearest supported Performance, Balanced or Quality mode. **Recommended** follows that mode, so a 50% request typically selects M and 75% selects K.
* **33%** uses Ultra Performance's exact one-third size. The tested runtimes report no supported mode in the gap from 34% through 49%.
* **100%** requests native DLAA where available. Part I's original DLSS 3.1.2 library returned no valid size for DLAA. Stock Firefly can instead request Quality at 100% if the runtime allows native dimensions. Choose the updated runtime for an explicit DLAA request.

Explicit DLAA requests Streamline mode 6 for both optimal render size and evaluation. A change to render size requires buffer reallocation. Check the mod log for matching input and output sizes and confirm the tagged depth extent during gameplay.

Turn off in-game frame generation before live resolution changes. Jackson switched from 4K DLAA to Balanced and back with the original Streamline 2.7.2. We also tested [switching between DLAA and fixed DLSS Quality](jackson.md#live-dlaa-and-sound-checks) during gameplay with Streamline 2.14.16.

* **Firefly** intercepts the legacy settings and constants queries. Its Streamline version lacks preset fields, so it supplies six preset hints during NGX Super Sampling creation. For live DLAA or model changes, keep DLSS active with in-game frame generation off. Firefly asks the engine to drain its queue, release Streamline resources and recalculate the render size. On an RTX 5090 this took about 38–54 ms during stereo gameplay. A brief hitch is normal.
* **Jackson** wraps the functions the game obtains through [Streamline](https://github.com/NVIDIA-RTX/Streamline/tree/v2.7.2/include). It retains the original scene options and reapplies a changed preset at DLSS evaluation. Unknown structure versions and chained extensions pass through.

## Lab evidence

In 3840×2160 independent-camera gameplay on the RTX 5090, the direct path used DLAA preset K with two Super Resolution histories and two DLSS-G features. The following are median GPU times for generation across **both** full-size views per pair. They include guide-state transitions and occasional diagnostic copies. They exclude game rendering, half-SBS packing and presentation waits.

| Test scene | 2× | 3× | 4× |
| --- | ---: | ---: | ---: |
| Firefly, Hometown | 2.54 ms | 3.75 ms | 4.99 ms |
| Jackson, Patrol | 2.55 ms | 3.79 ms | 5.03 ms |

During a 4× Patrol movement sample, the mean absolute RGB difference from the real image fell from 4.82 to 3.62 to 2.59 for one eye and from 5.10 to 3.87 to 2.72 for the other. These measurements use nine small patches per view on an 8-bit scale. They show that the interpolations differ and approach the real image in order. They do not measure display refresh or final image quality.

At 3840×2160, Firefly's DLSS evaluation received depth buffers measuring 2880×1624 at 75%, 2112×1192 at 55%, 1280×720 at 33% and 3840×2160 at 100%. Returning to the game's Quality setting restored 2560×1440. In Quiver Lab, compare `DLSS custom scale` in the mod log with `DLSS evaluated depth` after each change. The size recorded at NGX creation can differ from the size used each frame.

### Earlier mono tests

Both games confirmed DLAA at 3840×2160 with the optional runtimes. Firefly created Super Sampling with hint K. Jackson's NGX log confirmed changes between M and K. Quiver recorded these ratios during 4K Patrol gameplay on an RTX 5090 with DLAA and stereo off.

| Jackson Streamline | 2× | 3× | 4× | 5× | 6× | Game setting restored |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2.7.2 | 2.000 | 3.006 | 4.015 | — | — | 2.012 |
| 2.14.16 | 1.989 | 3.012 | 4.021 | 5.000 | 6.000 | 2.000 |

At 1080p, Firefly produced 1,495 successful extra presents over 1,500 evaluated frames at 2×. Stable 300-frame intervals at 3× and 4× produced 600 and 900 extra presents. Patch samples at 4× showed successively smaller differences from the real frame, consistent with temporal interpolation. An early prototype stalled during creation. Subsequent tests used the presenting queue's native device. The first 5× and 6× trials missed overlapping captures. With a separate queue of pending captures, a 6× trial at a 240 Hz cap produced 2,995 extra presents over 600 real frames. The counters record presentation calls and cannot establish monitor cadence or interpolation quality.

In a separate 3840×2160 Firefly run, the RTX 5090 used 2560×1440 DLSS Quality inputs and a 165 Hz cap. Stable gameplay windows measured 164.9–165.0 calls per second at 2×, 165.0 at 3×, 164.7–165.0 at 4×, 161.1–164.8 at 5× and 160.3–162.4 at 6×. The cap is an upper bound. Some title-screen windows at 2× fell to 110 calls per second. With generation off, live Performance, Balanced, Quality and Ultra Performance changes requested input sizes of 1920×1080, 2227×1253, 2560×1440 and 1280×720.

In the lab, set `FIREFLY_FG_METRICS=1` for timing and patch differences. `FIREFLY_FG_VSYNC=1` tests interval-one presents with flags zero and bypasses the software cap. Run `tests/dlss` for host-side checks of the two API generations, model restoration, suppression of native mono generation in stereo, feature unload and multiplier guardrails.

## DLSS 5 lab experiment

[NVIDIA's public SDK releases](https://github.com/NVIDIA/DLSS/releases) omit neural rendering. Like the [Pharos experiment](https://github.com/AndrewGaspar/ac-dlss/blob/main/docs/DLSS5.md), this path uses an owner-supplied runtime. Neither mod downloads or distributes it. See [private build instructions](build.md#private-neural-rendering-builds).

Keep the mod in a separate, private profile. Start with DLSS or DLAA in SDR. Turn off in-game frame generation. Choose mono or **Independent cameras**. For simultaneous interpolation, follow [Setting up frame generation](#setting-up-frame-generation) before launch. The [DLSS 5 settings guide](settings.md#compare-dlss-5-with-the-original-image) covers **Show original**, **Blend**, the three looks and individual controls. The ordinary builds omit this path. The private build starts with neural rendering off unless you enable it in the profile.

The mod borrows the game's NGX session, including its application identity, and requests feature 18 through the driver. Each independent camera has its own neural history and receives a full-resolution SDR frame, matching depth and motion vectors, and the game's jitter. The compositor mixes the result with the original before DLSS frame generation. Each eye's generated and real images therefore use the same treatment. A missing eye or an unmatched guide skips processing. Changing looks resets history, and a new resolution or a switch between mono and stereo can briefly interrupt processing.

**Subtle** uses model B and requests zero local tone change and zero structure enhancement on automatically detected skin. A second pass limits large differences, reduces colour shifts and blends back some of the original lighting. Automatic detection can miss faces and other detail. When a matching pre-HUD image is available, the compositor preserves pixels changed by the HUD. Moving text can still show frame generation artifacts. **Show original** and zero blend bypass neural evaluation without changing the saved look.

In Quiver Lab, `QUIVER_PAIR_TRACE=1` records the NGX result and history handle for each camera. `FIREFLY_FG_METRICS=1` works in both games and compares small patches of raw and composited output against the original. GPU timings include the network, blending and any diagnostic copies for all views of one real frame or pair. They exclude game rendering and DLSS frame generation. `QUIVER_NEURAL_PRESET=1` selects the full network for an isolated trial instead of the faster preset 2. This network choice is separate from the live **Full** look.

### Choosing a look for faces

Start with **Subtle**, **Neural model B** and **Blend 1.0**. This applies the complete Subtle look, which mixes in at most 68% of the neural result. Keep Tone, Structure and Skin detail on **Follow look**. The B model determines the neural treatment. The K preset below controls DLSS anti-aliasing and upscaling independently.

We compared the looks in daylight photo mode on the RTX 5090. These were stationary 3840×2160 **mono** portraits with DLAA K and frame generation off. Each value is the mean absolute change from **Show original** across the red, green and blue channels in the same face crop, on a 0–255 scale. Lower values indicate a closer match to the original shading. They cannot establish whether a character's identity is unchanged.

| Portrait and crop | Subtle | Balanced | Full |
| --- | ---: | ---: | ---: |
| Firefly, Bill's Town woods, 480×595 at (972, 575) | 2.38 | 4.03 | 5.79 |
| Jackson, snowy Patrol stream, 500×620 at (1730, 735) | 2.21 | 4.33 | 8.25 |

Subtle retained the warmth in both portraits. In Firefly, Full brought out beard detail but made the light noticeably cooler. In Jackson, Full muted colour in the hair and shadows around freckles. Mean luma rose by 0.41 and 0.71 levels with Subtle, compared with 4.53 and 4.50 with Full. We used the SDR channel weights 0.2126, 0.7152 and 0.0722. The Firefly portrait build (DLL SHA-256 prefix `4960979e28b6`) used the final game image as input. The Jackson portrait build (`4137536a279f`) already selected the pre-HUD scene when available.

### 4K stereo gameplay with DLSS 5

The [private profiles](install.md#add-a-private-dlss-5-profile) use **DLSS Quality K**, **4×** generation and **Subtle B** at 100% blend. Quality renders each eye at 2560×1440 and upscales it to 3840×2160, leaving more time for the two neural passes than DLAA. The display receives 3840×2160 SDR half-SBS. Each completed pair can produce three interpolated presentations. Only the real pairs advance gameplay.

These 0.7.0 private release checks used an RTX 5090, a 165 Hz cap and the profile's VSync override. The Vulkan layer measured output. The 99th percentile measures time between presentations. A higher output rate does not shorten the interval between input samples.

| Scene and DLL SHA-256 prefix | Output/s | Real pairs/s | 99th percentile | Longest interval |
| --- | ---: | ---: | ---: | ---: |
| Firefly, Bill's Town woodland walk and pan, `c847ec3c38ba` | 121.57 | 30.39 | 10.24 ms | 19.12 ms |
| Jackson, Patrol stream pan, `4f148ff0dc6c` | 135.00 | 33.75 | 9.60 ms | 18.96 ms |
| Jackson, Patrol stream stationary, `4f148ff0dc6c` | 126.35 | 31.59 | 10.08 ms | 10.94 ms |

In the 30-second Firefly walk, one of 3,646 intervals exceeded twice the mean. We estimated real pair rate by dividing the output rate by the observed 4× multiplier. We switched live through **Show original**, Balanced, neural rendering off and back to Subtle. After returning to Subtle, the neural pass and blend averaged 8.61 ms for both eyes over 240 pairs.

In Jackson we enabled per-eye tracing and diagnostic copies. The 12-second pan recorded 405 complete camera pairs, 810 neural evaluations and 1,215 interpolated presentations, with no missed pairs. Of 1,619 intervals, four exceeded twice the mean and one fell below half the mean. The 14-second stationary check recorded 442 complete pairs and 884 evaluations. Over a longer sample of 2,040 pairs, the neural pass and blend averaged 8.49 ms for both eyes.

Separate 16-image pans in both games passed the [release stereo and repeat checks](stereo-test-plan.md#private-neural-builds). These captures check the two views for visible disparity and repeated frames. Identifying individual interpolations requires the trace.

The mod waits for matching inputs before using an eye's depth, motion or colour. In one earlier Firefly diagnostic run, the right capture overlapped the left presentation and missed a guide. The game displayed the original pair, warmed both histories on the following pair and resumed interpolation on the next. The release briefly retries that handoff. A missing or stale guide can still interrupt processing.

The [HUD checks](stereo.md#neural-rendering-and-the-interface) compare the original and composited renders before interpolation. Firefly preserved 104,338 fully protected gameplay pixels in one 4K diagnostic frame. Text already drawn into the scene, an unavailable pre-HUD image and interpolation can each affect the final appearance.

### Firefly in Hometown, Quality K versus Balanced M

**Balanced M** delivered about 0.4 more real camera pairs per second in the Part I bedroom. We launched Firefly separately for each profile, starting with Quality K, and loaded the same checkpoint. Both used an RTX 5090, 3840×2160 SDR half-SBS, independent cameras, DLSS 5 Subtle B at 100% blend, 4× generation and a 165 Hz cap.

NGX confirmed the requested preset for each eye, and neither feature changed during timing. Quality K used 2560×1440 per eye. Balanced M used a 2227×1253 feature size and a 2232×1256 render area. Firefly upscaled each eye to 3840×2160 before packing the pair.

After at least 45 seconds of warmup, we recorded two 12-second stationary views and two 12-second pan windows per profile, for 48 seconds each. Each pan covered about 50° over 6.65 seconds, with the camera still before and after the movement. Counts sum both takes. Rates and the 99th percentile of the interval between Vulkan presentations are medians across the two takes.

| View | DLSS | Real pairs | Vulkan presents | Real pairs/s | Presents/s | p99 interval |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Stationary | Quality K | 752 | 3,010 | 31.36 | 125.43 | 9.75 ms |
| Stationary | Balanced M | 762 | 3,052 | 31.80 | 127.18 | 9.58 ms |
| Pan | Quality K | 768 | 3,074 | 32.02 | 128.08 | 9.53 ms |
| Pan | Balanced M | 777 | 3,111 | 32.42 | 129.66 | 9.38 ms |

In matched stills, the poster, lamp and desk looked slightly crisper with Balanced M in both eyes. Stronger edge contrast alone cannot establish how much detail was recovered. Sarah's idle pose varied, so we compared fixed objects.

We captured 16 consecutive presentations per profile during separate pans. Both samples showed similar motion on the poster, with no repeated eye images or pronounced trails. Each covered only about 0.12 seconds. These results apply to this room and combine changes to both render resolution and preset.

### Jackson at sunset, Quality K versus Balanced M

**Quality K** delivered slightly more real camera pairs per second in this Part II Prologue scene. We tested the two profiles in that order, restarting Jackson for each and loading the same horseback checkpoint near the garage. Both used an RTX 5090, 3840×2160 SDR half-SBS, independent cameras, DLSS 5 Subtle B at 100% blend, 4× generation, a 165 Hz cap and the VSync override. We left Dynamic 60 selected in the game.

NGX confirmed the selected preset for both eyes. Quality K used a 2560×1440 input per eye. For Balanced M, NGX created each feature at 2227×1253 and the game supplied a 2232×1256 render area. Jackson upscaled each eye to 3840×2160 before packing the pair.

After a 45-second warmup, we repeated a 14-second stationary view and a 12-second pan of about 35° twice per profile. Counts sum both takes. Rates and the 99th percentile of the interval between Vulkan presentations are medians across the two takes.

| View | DLSS | Real pairs | Vulkan presents | Real pairs/s | Presents/s | p99 interval |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Stationary | Quality K | 828 | 3,312 | 29.56 | 118.27 | 10.75 ms |
| Stationary | Balanced M | 814 | 3,257 | 29.09 | 116.32 | 10.82 ms |
| Pan | Quality K | 719 | 2,878 | 29.96 | 119.86 | 11.04 ms |
| Pan | Balanced M | 711 | 2,845 | 29.64 | 118.55 | 10.87 ms |

Each complete pair produced three interpolations. Timing windows can start or end partway through a group of four presentations. These intervals measure presentation pacing and cannot establish input latency.

In separate captures, Balanced M looked a little crisper at rest. Grass and fence detail looked similar during the pan, and fine foliage appeared steadier with Quality K. Each motion sample covered only 16 presentations, about 0.13 seconds. The horse swayed and the rider's pose and camera position differed slightly between captures. This comparison changed both the input resolution and the preset, so it cannot isolate the effect of K or M alone or predict performance in other scenes.
