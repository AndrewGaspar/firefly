# DLSS controls

Use a fixed DLSS quality mode in the game. The overrides modify an existing DLSS session and leave other upscalers alone. To test different presets, clear any forced SR preset in Quiver Tweaks first. A driver override can take priority over the mod's request.

| Quiver control | Firefly | Jackson |
| --- | --- | --- |
| Force DLAA | Restart | Restart |
| DLSS model | Restart with the optional runtime | Live with DLSS active |
| Frame generation multiplier | Lab experiment, see below | Live when the game enables NVIDIA frame generation |

These are experimental paths. A log confirming that Streamline accepted a request does not establish which network the driver ran, how many frames reached the display, or that a particular scene renders correctly.

## Choosing a runtime

The inspected Steam builds contain Streamline 1.4.7 and DLSS 3.1.2 in Part I, Streamline 2.7.2 and DLSS/G 310.1.0 in Part II. The default build preserves those files. For both games, [build with the optional 310.9.16 runtimes](build.md) to request J, K, L or M. The fetch script verifies the SHA-256 digest of each DLL. The games keep their own Streamline plugins.

The [NVIDIA SDK](https://github.com/NVIDIA/DLSS/blob/v310.9.16/include/nvsdk_ngx_defs.h) recommends K for DLAA, Quality and Balanced, L for Ultra Performance and M for Performance. J trades less ghosting in some scenes for more flicker. Selecting **Game setting** restores the application's requests. Jackson also exposes J and K on its original runtime.

## How it works

* **DLAA** requests Streamline mode 6 for both optimal render size and evaluation settings. A change to the render size requires the game to reallocate its buffers. Check the mod log for matching input and output sizes and confirm the tagged depth extent during gameplay.
* **Firefly** intercepts the legacy settings and constants queries. Its Streamline version lacks the newer preset fields, so on an explicit model override it supplies the six preset hints during NGX Super Sampling creation. Check the log for a successful hook (status 0) and NGX creation (result 1).
* **Jackson** wraps functions returned by [Streamline 2.7.2](https://github.com/NVIDIA-RTX/Streamline/tree/v2.7.2/include). It retains the last unmodified options for the scene viewport and reapplies a changed preset at DLSS evaluation. Unknown structure versions and chained extensions pass through.
* **Jackson frame generation** requires enabling DLSS Frame Generation in the game first. The game owns Reflex, tagged buffers, swapchain setup and temporary pauses. The mod can suppress generation or request a fixed multiplier up to the maximum the runtime reports. A 4× request generates three images for each real frame. The original game's limit may remain in force with newer DLLs. Jackson suppresses NVIDIA generation while stereo has nonzero separation and restores the request when returning to mono. In a lab run combining the two, generated frames could alternate between two identical views and a stereo pair.

## Firefly frame generation experiment

Part I includes FSR 3.1 frame generation. Its original Streamline installation lacks DLSS-G. The optional build has a separate experimental D3D12 path via the game's NGX session. **This experiment is restricted to Quiver Lab.** An early RTX 5090 test stalled after NGX successfully created the frame generation feature. Desktop launches ignore the experimental INI key.

For a disposable lab run, disable stereo, HDR, VSync and the game's own frame generation. Enable fixed-quality DLSS. Start with `FIREFLY_FG_PROXY=1` in the environment and change `mfg=2` under `[dlss]` in `firefly.ini` during gameplay. Set it back to 0 to suspend generation. The game uses a three-buffer rotation even when additional frames advance the physical swapchain. The proxy keeps those indices independent. Without the proxy, the experiment can add only a complete rotation, equivalent to a 4× request.

The implementation copies the tagged depth and motion vectors at DLSS evaluation and checks that the command list reached the presenting queue. It saves the real image and requests intermediate frames from NGX at presentation time. Menus without new DLSS inputs pass through. It needs regular Present calls with interval zero. There is no separate HUD layer or dedicated pacing thread. The optional `FIREFLY_FG_HZ` cap accepts 60–480 physical presents per second. It runs on the game's presentation thread and reduces the real frame rate at high multipliers. Set `FIREFLY_FG_METRICS=1` for timing and small patch comparisons against each real image. Check `Firefly DLSS-G` log lines for capability, creation, evaluation and successful extra Present counts.

In a later 1080p lab run using the presenting queue's device and the virtual buffers, NGX reported support for up to five generated images per real frame. Live 2× produced 1,495 successful extra presents over the first 1,500 evaluated frames. A stable 300-frame interval at 3× produced 600 extra presents. After separating guide capture from presentation, a stable 4× interval produced 900 extra presents over 300 evaluated frames. At 5× and 6× the first revision missed some captures when several command lists were in flight. The patch samples at 4× showed successively smaller mean absolute differences from the real image, consistent with temporal interpolation. These counters record calls accepted by DXGI. They cannot establish screen cadence or interpolation quality.

## Testing and remaining work

On an RTX 5090 with the optional runtimes, Firefly logged mode 6, input, depth and output all at 3840×2160 and successful Super Sampling creation with hint K. Jackson's NGX log confirmed DLAA at 3840×2160 and a live switch from preset M to K in mono. Jackson reported a maximum of three generated frames (4×) even with the optional runtime. In 4K Patrol gameplay with preset M, DLAA and stereo off, Quiver's measured median ratios were 1.001×, 2.000×, 3.006× and 4.015× for the four live overrides. Restoring game settings returned to 2.012×.

For a separate Jackson lab experiment, `scripts/lab-streamline` copies the latest-runtime build into a temporary directory and adds the six matching production plugins from [Streamline 2.14.16](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16). It verifies the SDK archive hash and prints the path to pass to `quiver lab launch ... --mod`. Use `STREAMLINE_ARCHIVE` to supply the original ZIP locally. The script leaves the game, packages and build outputs untouched.

Run `tests/dlss` with a local C++20 compiler. The tests use stub Streamline functions and check the two API generations, stock and optional runtimes, disabled paths, live restoration of game values and frame count limits. They do not exercise the GPU.

## DLSS 5 lab experiment

DLSS 5 neural rendering is a separate feature. [NVIDIA's public SDK releases](https://github.com/NVIDIA/DLSS/releases) do not include it. The [Pharos experiment](https://github.com/AndrewGaspar/ac-dlss/blob/main/docs/DLSS5.md) used a separate, locally supplied runtime. Neither mod distributes a neural rendering library.

The RTX 5090 lab reported `DLSSNR.Available=1` in Part I when the owner supplied the feature library privately. Firefly borrows the game's NGX session and never supplies its own application ID. With the optional build, stereo, built-in frame generation, HDR and VSync off and `mfg=0`, `FIREFLY_DLSSNR=1` measures offscreen inference via GPU timestamps. Mode 2 allows the output to reach the back buffer. The experiment processes the full SDR image including any HUD and menus.

At 1920×1080 with 1280×720 depth and motion guides, the RTX 5090 recorded 2,040 successful offscreen samples averaging 3.623 ms of GPU inference. This excludes the input copies and the optional output copy. Sampled room patches differed from the original by about 2.8 levels per 8-bit RGB channel.
