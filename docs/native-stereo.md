# Part I camera research

This is a lab experiment in [research/camera](../research/camera). It can move the main camera to one eye at a time. The [default stereo path](stereo.md) uses depth reprojection. **Two independently rendered eyes from one update remain unverified.**

## Reproduce the probe

Use an isolated Quiver lab instance with a working, licensed Steam copy of Part I. This separate proxy replaces the entire lab mod for one launch. It never enters the Firefly or Jackson package.

```sh
research/camera/build
instance=firefly-cam              # use your own lab instance
quiver lab edit "$instance" dll.dxgi=n,b env.FIREFLY_CAMERA_PROBE=1 file.cam=install:camera.ini log_file=install:firefly-camera.csv
quiver lab up "$instance"
quiver lab launch "$instance" --mod build/camera/mod --wait frame
```

Mode `1` records camera values with no adjustment. For the translation experiment, set `env.FIREFLY_CAMERA_PROBE=bias` before launch. After the curtains appear, capture the menu with the following offsets.

```sh
quiver lab set "$instance" cam:camera.millimetres=32
quiver lab shot "$instance" /tmp/left.png --settle 2
quiver lab set "$instance" cam:camera.millimetres=-32
quiver lab shot "$instance" /tmp/right.png --settle 2
quiver lab set "$instance" cam:camera.millimetres=0
```

The input is thousandths of a game unit, with an assumed metre scale. The probe accepts integers from −64 through +64 and reads them every quarter second. A positive offset moves the camera to screen left because the horizontal projection scale is negative. The probe changes a temporary copy of the camera before handing it to the setter. The engine recomputes the view, projection and their derivatives. The lab's cloned executable stays unchanged on disk.

Stop the game and take down your instance after the experiment. From its **cloned install**, run `python3 research/camera/summarize.py path/to/firefly-camera.csv` or pipe that file to the script. The local trace contains no image data. Recording stops after 90,000 events and may end with a partial frame. The probe refuses to install outside Quiver Lab or when the PE timestamp, image size or any of four whole-function checksums differ.

## Steam 1.1.5 map

All addresses are RVAs for `tlou-i.exe`, timestamp `685bebe1`, image size `08451000`. Labels come from engine assertions, call sites and runtime measurement. No Part II or alternate executable compatibility is assumed.

| RVA | Interpretation |
| --- | --- |
| `11e1704` | Camera finalization job, publishes slots 1 then 0 at return addresses `11e229a` and `11e22a8` in the measured path |
| `1f0d9e0` | SetRenderCamera copies current to previous for the selected slot, then copies the supplied camera to current |
| `65815c0`, `65821e0` | Current and previous arrays respectively, each two cameras of stride `3d0` |
| `1f0b070` | Rebuilds the camera from pose and lens, with an optional reference origin |
| `1ec6720` | PrepareNewRenderFrame checks the next numerical frame against `3650bb0` and selects one of 18 frame records, stride `17580` |
| `11c4ecc` | PrepareRenderFrameJob checks the game frame ID and makes independent copies of the two camera slots at frame offsets `13758`, `13760` |
| `1ef0604` | Global shader constant setup, takes the frame as its second argument, consumes slot 0 |
| `20124d4` | Conditional use of slot 1 at `201254f`, in a path that otherwise builds a reflection camera |

The camera's view-to-world, world-to-view and projection matrices start at `0`, `40` and `80`. The orientation vectors are at `310`, `320`, `330`, the eye position at `340`, and inverse aspect, zoom, near and far planes at `350` through `35c`. The frame starts with a 64-bit number. In the prepare job the engine compares current and previous directions, position delta and zoom before setting the flag at `15a87`. That flag is a candidate indicator of temporal continuity.

## Measurements

The first test on a 5090 at 1280×720, capped at 30 Hz, covered startup, the main menu, loading a prologue save and the couch cinematic.

* There were 4,429 complete frame records across 13 worker threads. Each had two camera publications, two copies and **one** global constant setup. Return address `1ef01d8` accounted for 2,740 calls and `1eef841` for 1,689.
* The requested main camera positions at offsets 0, +16, +32 and −32 matched the prepared copies to within 0.000003 game units. Slot 1 remained centred. All 4,429 main poses and sampled projection entries matched at constant setup. Each slot's previous pose and projection matched its preceding frame in all 4,428 transitions at the logged precision. Horizontal and vertical jitter survived the offset.
* In two separate menu captures at ±32 the median horizontal motion of the window was 44.35 pixels (168 patch matches, region 640,60–865,485). The menu region moved 0.001 pixels (88 matches, 70,215–420,485). Measured using Threshold's `stereo_disparity.py` with 32-pixel patches and 24-pixel stride. The curtains move over time, so this comparison cannot test simultaneous rendering.
* The near plane was 0.24 throughout. Far changed from 5,000 to 200. In the opening couch shot the projection diagonal started at −1.94444 and 3.45679 with normal depth, then the horizontal magnitude rose to 2.77778 on a cut.

## Checking the second view path

The debug split-screen control lives among half-resolution upscale comparisons. The second camera slot alone does not request a second world view. Another mode at `38da770` selects a camera by frame parity in `1f0bf78`, which would alternate eyes. Prefer a second render of the same simulation snapshot. A second call to the entire frame preparation path would run into frame numbering, ring ownership and camera-history advancement.

The retail render path has several independent limits.

* The draw script at `11c41e4` checks for a unit increase in frame number. Its render job at `11c8024` reaches `11c7c88`, which passes the camera at `13758` into the render setup at `11c7d20`.
* At `11c7edd` the setup enters RenderMgr at `1eed328`. It sets the scene window count at `6438990` to one and initializes the first window at `6438930`. The window stride is `30`. Raising the count alone would leave the second record uninitialized.
* RenderMgr's main draw at `1eeeb2c` iterates the windows in setup, but builds a single main scene graph through `1eef3b4` or a loading path through `1eef78c`. The render graph builder at `213f1f8` checks that a pass keeps the same view ID. A second view needs independent passes and resources.
* The frame replay menu registers controls at `5b925d` and `5b92b9`. A search for direct RIP-relative references to their storage at `64330d0` and `64330d8` has found no consumers elsewhere. Indirect references remain possible.

## Tracing GPU camera bindings

For a GPU census, use `env.FIREFLY_CAMERA_PROBE=gpu` with the same standalone build. The [replay research code](../research/replay) observes D3D12 commands and writes `firefly-replay.log` in the cloned install. It leaves camera poses and recorded commands untouched. Once every 180 frames it counts work between two global camera constant setups. Workers can overlap these boundaries, so treat the totals as samples. It compares camera vectors and matrices with CPU-visible constant buffers and logs matching byte offsets. A match identifies a candidate buffer, without proving that any particular shader reads it.

* `matrix` gives the size of the view and the matched byte offset in decimal. `camera` is the hexadecimal byte offset in the CPU camera. `transpose=1` means the row and column indices are swapped. A matrix match compares all 16 elements.
* `table` correlates descriptor copies with root table binds. `span` is the observed descriptor copy length at the table base. When possible the probe checks the first 32 slots against bounded CBV ranges in the graphics root signature. Otherwise it uses the copy span, falling back to just the base descriptor. A copy can span several tables. Verify the root signature before treating `slot` as a shader binding.
* The game can create views before it writes to the referenced upload memory. The probe defers comparisons until the next global setup and drops mappings released or replaced in the interim. Root CBVs have no explicit size, so the comparison there stops at 256 bytes. GPU-only constants and work outside the sampling interval remain invisible.

In a Hometown cutscene sample at frame 3690 the probe saw 630 indexed draws, 402 indirect executions, 404 compute dispatches and 3,289 graphics descriptor table bindings. There were **no graphics root CBV calls**. It resolved 522 of 523 distinct sampled addresses to mapped buffers. Intercepting only direct CBV binds would miss the scene. GPU counters use the D3D12 SDK COM method index, including slots 13 for indexed draws, 14 for dispatch, 31 and 32 for compute and graphics descriptor tables, 37 and 38 for direct CBVs and 59 for indirect execution.

The projection recurs at byte offsets 384 and 11,024 of a 12,032-byte buffer. This belongs to volumetric rendering. The generator at `2051e78` reads the current camera through the frame and previous projection at `6660fe0`. It checks history against the frame number. A shifted camera for fog alone would leave the main geometry unchanged.

In a separate menu run, five consecutive samples matched the following CPU matrices in 2,816-byte views. Each row is a match by size and offset across the interval. The matches may come from different allocations of that size.

| View offset (bytes) | Camera offset (hex) | Transposed |
| ---: | --- | --- |
| 0 | `40` | yes |
| 64 | `c0` | yes |
| 1,488 | `80` | yes |
| 1,552 | `40` | yes |
| 1,616 | `1c0` | yes |
| 1,808 | `c0` | no |

Allocation stacks for that size include `1ef05a5 → 219184f → 1f01532 → 1ee9d28` and `11c298d → 11c2f42 → 1efdd76 → 1ee9d28` (return addresses). The observed shader-visible resource heaps had 2,048 and 786,432 slots with stride 32. The probe did not establish a binding between these 2,816-byte views and a particular geometry draw.

## Isolating material constants

Mode `constants` uses the same `camera.millimetres` input as `bias`. The engine receives the original camera. The probe builds a separate eye copy and examines writes from the material constant buffer routine at `1efff3c`. It uses the GPU and CPU translations at `1ee8e80` and `1ed1448` to identify a newly registered CBV in the same live mapping. All three functions have independent build checks. When the offset is nonzero it replaces exact copies of selected camera matrices in the upload, including transposed copies. It skips the final 255 bytes of each view to exclude any padding from CBV size alignment.

This tests which scene passes respond to material constants. The experiment does not adjust culling, per-eye history, depth reconstruction or downstream post-processing. A projected image with missed effects is possible. The isolated matrix test runs with a host C++20 compiler.

```sh
c++ -std=c++20 -Wall -Wextra -Werror research/replay/eyes_test.cpp -o /tmp/test-camera-transforms
/tmp/test-camera-transforms
```

The first successful material-only run changed 28 matrices in 13 views of 2,816 bytes each at the main menu. Twelve views came through `1efff13`, one through `1f01562`. The bitmask `8a` indicates camera offsets `40`, `c0` and `1c0`. These changed while the two prepared engine cameras remained centred. At ±32 mm the same window region moved 44.08 pixels (159 matches) and the menu region moved less than 0.001 pixels (79 matches). The original camera setter experiment measured 44.35 pixels for the window. Both tests compare distinct moments. Matching the menu's parallax does not establish coverage of all passes or simultaneous rendering.

## What to try next

A candidate must keep pose and prior pose per eye and share one jitter sequence. It must also separate DLSS viewports, TAA, motion, fog, ambient occlusion and reflection histories. Keep world updates, culling queues, streaming and UI advancement to one per simulation. Correlate jobs by frame number, since a single thread-local eye state cannot cover the observed workers. Before accepting a pair, test zero separation, camera cuts, lateral motion, and visibility around foreground edges.
