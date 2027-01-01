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

## What to try next

The debug split-screen control lives among half-resolution upscale comparisons. The second camera slot alone does not request a second world view. Another mode at `38da770` selects a camera by frame parity in `1f0bf78`, which would alternate eyes. Prefer a second render of the same simulation snapshot. A second call to the entire frame preparation path would run into frame numbering, ring ownership and camera-history advancement.

A candidate must keep pose and prior pose per eye and share one jitter sequence. It must also separate DLSS viewports, TAA, motion, fog, ambient occlusion and reflection histories. Keep world updates, culling queues, streaming and UI advancement to one per simulation. Correlate jobs by frame number, since a single thread-local eye state cannot cover the observed workers. Before accepting a pair, test zero separation, camera cuts, lateral motion, and visibility around foreground edges.
