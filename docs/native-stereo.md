# Independent camera rendering

See [Stereo 3D](stereo.md) for player controls. Both games use the same
[camera implementation](../src/eyes.cpp), [lens math](../src/eye_camera.h)
and [clock hold](../src/clock_pair.cpp). Each eye receives a full engine
render. The old menu experiment below is separate research.

## Validated locations

Addresses are executable-relative. The installer checks the PE timestamp,
image size, complete function checksums and both Streamline camera
call targets. Missing checks disable camera pairing. A build update needs
new checks and a repeat of the lab calibration before enabling the hooks.

| Property | Part I | Part II |
| --- | --- | --- |
| Executable | `tlou-i.exe` | `tlou-ii.exe` |
| Timestamp | `685bebe1` | `687df976` |
| Image size | `8451000` | `9a68000` |
| Clock update | `200d410` | `156fa00` |
| Camera setter | `1f0d9e0` | `13920a0` |
| Camera rebuild | `1f0b070` | `138ea80` |
| Frame preparation | `11c4ecc` | `2a1440` |
| Main camera pointer in frame | `+13758` | `+13530` |
| Global shader constants | `1ef0604` | `132baf0` |
| Previous camera array | `65821e0` | `824c3a0` |
| Active render job frame | `3b3e44` | `12d5680` |
| Streamline current camera call returns to | `1f28d8e` | `1346de7` |
| Streamline previous camera call returns to | `1f28d96` | `1346def` |

## Timing and history

The first clock update assigns the frame number, pair ID, eye, settings
and reset state. During the second render the clock hook passes zero
elapsed time to all ten clock updates. It verifies the observed times and
the two frame clocks before accepting the second view. The skipped interval
is applied on the next update. Each render retains its own increasing engine
frame number, job record and command lists. See [render scheduling](render-scheduling.md)
for the frame dependencies. UI, asynchronous effects and non-clock-driven
work can still change between the two renders.

The camera setter stores the original main camera on the left and reuses
that pose and jitter on the right. A missing partner or camera cut between
views discards the pair. A large change in position, direction or zoom
before a new left view resets both eye histories. Native DLSS reset flags
also propagate through the temporal integration. Each eye's previous
camera comes from two render iterations back. The global shader constants
carry the corresponding previous eye position at byte offset `3d0`.

The next view can already be in the global camera array while Streamline
is requesting the current view. Both Streamline camera getters therefore
use the active render job and a snapshot of its own current and previous
poses. The presenter keeps its own queue, including pending mono renders
during a live switch. Its ordering is separate from the temporal callbacks.

## Lens calibration

The engine stores a scale and offset vector at `Camera + 380` in the
`3d0`-byte structure shared by the two games. Its projection builders
negate the horizontal offset at `+388`. Set that field before rebuilding
each camera, then adjust the unjittered projection and corresponding
world and relative matrices. Editing only the post-build matrices left
the rasterized scene unshifted in a title-screen control.

For signed clip shift `s`, move the camera along its local X axis by
`s * convergence / projection[0]`. The measured horizontal scale is
negative. The left view uses `s = -separation`. Both optical axes remain
parallel. A point at depth `z` has left-minus-right disparity
`separation * (convergence / z - 1)` in units of one eye width. The
near and far planes remain game-controlled. The host test exercises
the screen plane, signed disparity, zero offset, invalid input and cuts.

```sh
c++ -std=c++20 -Wall -Wextra -Werror tests/camera_lens.cpp -o /tmp/camera-lens
/tmp/camera-lens
```

At 1920×1080 half-SBS, separation `0.020` and convergence `3.0`,
adding the native lens offset moved the median Part I title disparity
from about +51 to +31 packed pixels and the bedroom disparity from
about +19 to zero. The expected change was −19.2 pixels. In the
3840×2160 Part II Patrol test, distant trees moved from about +5 to
−34 pixels and Ellie from +30 to −8, close to the expected −38.4.

Part I draws the clock on Joel’s phone in a separate `after-aa` pass.
The game clears the entire lens offset when it removes jitter. Firefly
[restores the matching eye’s horizontal offset](../src/world_lens.h)
on a temporary camera for that pass. The game rebuilds the projection.
At 3840×2160 with separation `0.006` and convergence `3.0`, the clock’s
horizontal disparity differed from nearby phone text by 11.73 packed
pixels in the control and 0.03 in the isolated correction test. The
screen-space Read and Put Back prompts stayed at zero disparity.

The Part I close-up control used separation `0.006`, convergence `3.0`
and a packed width of 960 pixels per eye. In one couch shot, the face
region had 637 reciprocal patch matches. Median horizontal disparity
was +7 pixels and its 95th percentile was +8. Five opening shots had
95th percentile absolute disparities between 5 and 16 pixels. In the
bedroom the nearby lamp reached 17 pixels at the 95th percentile,
compared with 51 at separation `0.020`. These samples describe the
tested views. Objects very close to the lens can exceed these values.

One cut in the same sequence changed the horizontal projection scale
from −1.94444 to −2.77778 while keeping the near and far planes at
0.24 and 200. Both eye cameras discarded their prior poses. Streamline
and the two DLSS features each requested a reset on that pair. The
next left camera used the first left pose after the cut. No settings
changed across the cut.

## Jitter and motion vectors

The main camera's `+390` vector stores the current and previous jitter
in normalized device coordinates. The current and previous sample readers
are `1f24c6c` and `1f24d8c` in Part I and `13a92b0` and `13a93f0` in
Part II. Streamline receives the current sample in render pixels. Subtract
the stereo shift from projection element 8, then multiply the two projection
offsets by half the render width and negative half the render height.
Use the input size for the frame even when DLSS changes the output size.

The original pair implementation retained one out of every two native
Halton samples. That fixes the leading binary digit of the horizontal
sample. In the 4K title controls the mean horizontal jitter was about
−0.25 pixels. The stored previous jitter also belonged to the skipped
sample, leaving a motion vector on static geometry. Both mods now drop
that fixed binary digit, keep the vertical phase and use the previous
sample from the same eye as the previous matrices. The off-axis part
of the unjittered projection stays unchanged. Only independent camera
renders use this correction.

In Part I the 4K title test used DLAA K and 2× generation. Eight marked
real pairs per run showed mean edge variation falling from 5.70 to 3.75
luma levels on the left and 5.60 to 3.74 on the right. Mean horizontal
contrast increased from 2.66 to 3.16 and 2.72 to 3.24 respectively.
In the corrected run 558 stationary pairs had zero inter-eye jitter
skew. The median sampled motion fell from 0.833 to 0.0014 pixels.
In Part II the corrected title run also had zero skew over 1,765
pairs, with median sampled motion of 0.0011 pixels. The Part II runs
used different film grain and motion blur settings, so the image
measurements are not directly comparable.

To check a fixed-size interval of a private lab run, enable
`QUIVER_PAIR_TRACE=1` and use [the jitter checker](../research/pairs/jitter.py).
For the optional burst, keep the camera still and follow the
[marked capture procedure](../research/pairs/README.md) at 2× DLSS-G
with DLAA. Select a range that includes the full burst.

```sh
python3 research/pairs/jitter.py game.log --first 205 --last 300 \
  --width 3840 --height 2160 --burst static2
```

The checker matches the projection to Streamline for each eye. When
frame generation is active the lab samples nine 64×8 regions of the
motion guide every tenth pair. Guide magnitude uses the mean absolute
horizontal plus vertical motion in pixels. The optional image measurement
uses the temporal standard deviation of real presentations only. It
reports the mean over the image and over horizontal edges with a mean
luma step above eight levels on a 0–255 scale. Moving fabric, water,
particles and film grain can affect both measurements.

### Part II material animation

In Part II, the material builder at `17a4da0` copies the elapsed game
time at `+2e0` to `+2f0` on every render. During the held right render
this leaves two identical times. An animated material such as the stream
in Patrol can then report almost no right-eye motion even when its
texture is moving.

Jackson restores the previous time from the matching left render before
the main scene consumes these constants. The hook checks the complete
builder and the direct call returning to `132b277`. It requires consecutive
frames in one pair, the same destination and game tick, a frozen right
clock and a positive left time step under 300 ms that agrees with the
game delta to within 3 ms. It skips cuts, pauses and clock wraparound.
Only one float changes. The current time and all simulation clocks are
untouched. The correction applies to independent cameras regardless of
whether frame generation is enabled.

In a 4K DLAA K, 2× Patrol test the median difference between the two
motion guides over one stream patch fell from 12.17 to 0.20 input pixels
with the correction. It returned to 11.89 pixels after disabling the
correction. Each interval contained at least 176 pairs with no player
input. A nearby tree stayed within 0.01 pixels at the median. These
figures measure the guide supplied to DLSS. The visible improvement
varied by patch in the corresponding generated frames.

The [0.6.1 release build](https://github.com/AndrewGaspar/firefly/commit/888d131)
also ran in Patrol with 4K DLAA K and 3× generation. All 1,301 consecutive
pairs in the checked interval used matching previous material times.
The median stream guide discrepancy was 0.21 input pixels across 14
samples. Across startup, loading and gameplay, the trace recorded 4,395
right-eye corrections and skipped 209 paused renders and five resets.
The viewpoint differed from the 2× test, so these samples verify the
correction without measuring a change in visible quality between runs.

### Animated object motion before guide correction

The camera and jitter correction does not restore all of the engine's
previous object poses. In a stationary Hometown bedroom test at 4K with
DLAA K and 2× generation, a moving patch of Sarah's shirt had almost zero
right-eye motion in the game's guide. Both real images showed movement.
Across seven consecutive real-frame intervals the patch moved an average
of 0.72 pixels horizontally in the left image and 0.73 in the right. The
corresponding motion vectors averaged 0.56 and 0.00 pixels. A stationary
background patch stayed within 0.01 pixels of zero in both guides.

This check used a 64×8 region of each full-resolution guide and its
32×8 counterpart in each half-SBS image. All distances are in input
pixels. The tested build passed the game's motion vectors through to
DLSS. This could reduce reconstruction and interpolation quality on
animated surfaces in the right eye. Restoring the previous material time in
a separate Part I trial did not correct the shirt's motion. The Part II
material correction likewise leaves skeletal animation history alone.
The test does not establish how often this is visible or how many
materials are affected.

The skinning routine (`1fe4ce0` in Part I, `14e41b0` in Part II) reads
bone buffer references from the first two fields of its joint data.
Part II uses the current binding when the second reference is absent.
These are references to GPU resources. Saving a reference across
renders does not keep the old matrix data alive. A correction would
need to retain the actual previous pose for the same mesh and guarantee
that its storage stays valid until the GPU finishes reading it. Neither
mod overrides these bindings.

### Right-eye motion correction

On the held render, a moving object's previous transform can already
equal its current one. Its motion vector then describes only camera
movement. Both mods use a [compute shader](../shaders/motion_repair.hlsl)
to recover the object's contribution from the matching left surface.
DLSS Super Resolution and DLAA receive the corrected guide during the
right-eye evaluation. Frame generation and neural rendering use the
single-pair calculation on their own guide copies. The shader writes to a private
texture and leaves the game's motion vectors and both cameras intact.

Motion points from the current image to the previous image in normalized
texture coordinates. For projection entries `A = P[10]` and `B = P[14]`,
inverse view depth is `1/z = (depth − A) / B`. The horizontal displacement
from right to left is `D(z) = separation × (convergence / z − 1)`.
At a right pixel `p`, the shader samples the nearest left texel `q` at
`p.x + width × D(z)`. Its own depth must agree within 2% in inverse
depth and project back within one pixel of `p`.

The shader removes the current jitter and uses the right camera's
clip-to-previous-clip matrix to predict motion for a stationary point.
It repeats that calculation at the exact position and depth of `q`
projected back into the right view. This second calculation matters on
slopes where rounding the sample position changes the depth. For that
point, divide the current inverse depth by the previous homogeneous
`w` to estimate previous inverse depth. The resulting camera predictions
and right-eye guide are

```text
cameraLeft(q) = cameraRight(projected q) − (D(now) − D(previous), 0)
objectMotion  = nativeLeft(q) − cameraLeft(q)
corrected(p)  = cameraRight(p) + objectMotion
```

The [guards](../src/motion_repair.h) require consecutive eyes of one
pair, matching projection and jitter, compatible input sizes and
unjittered motion including camera movement. A reset, missing guide,
invalid projection or failed correspondence keeps the native vectors.
The right vector must agree with camera motion within half a render
pixel. With only the current pair, the recovered object motion must
exceed one render pixel.
Motion along the viewing axis can still change an object's previous
depth independently of the camera. Fine silhouettes, disoccluded
regions and transparent surfaces can also lack a reliable match.

For a comparison run, set `QUIVER_MOTION_REPAIR=0` before launch to
disable this shader for all consumers. Set only `QUIVER_SR_MOTION_REPAIR=0` to
disable it for Super Resolution and DLAA while retaining correction
for frame generation and neural rendering. Relaunch without either
variable to restore the defaults. See the [projection tests](../tests/motion_repair.cpp)
and [motion checks](motion-checks.md) for verification.

### Previous depth in Super Resolution and DLAA

On a vehicle moving with the camera, the floor can stay at nearly
constant depth. Projecting a stationary point predicts a different
previous distance. The prediction can shift the right history by a
fraction of a pixel on every frame and soften texture in just that eye.

Starting with 0.8.2, the reconstruction pass can use the preceding
pair’s actual depth. From the matched left texel, follow its unjittered
motion and add the change in jitter to find its previous left position.
Interpolate inverse depth at that position. Then project into the
previous right image and check the surface again. The extra horizontal
offset in normalized coordinates is

```text
separation × convergence × (predicted previous inverse depth − measured previous inverse depth)
```

Both 2×2 neighborhoods must have smooth inverse depth. The views
must agree to within 1% and half a pixel of disparity. Changes over
12.5% of predicted inverse depth or two render pixels are rejected.
If the checks fail, moving objects keep the single-pair correction.

The [history checks](../src/axial_pair.h) require continuous pairs,
stable lens settings and a successful DLSS evaluation for each prior
eye with the expected motion and depth bindings. The two depth textures
remain in the existing three-pair ring. The current command list pins
the previous textures until its fence completes. After a cut, a gap
over 80 ms or a backlog of more than two eye submissions, reconstruction
can proceed without the extra depth read. The [lifetime tests](../tests/axial_pair.cpp)
exercise slot reuse, stale evaluations, queue lag and interrupted pairs.

### Small movements

Even a boat at rest can bob by less than one input pixel. For small
movements, the supplied clip transform can be less precise than the
motion being measured. With a confirmed prior pair, [the pose
helper](../src/motion_pose.h) computes relative camera motion in
double precision. The eye positions determine camera handedness.
At four points on each of three depth planes (1, 4 and 40 game units),
both projected coordinates must agree with the supplied transform
to within half a render pixel. A failed check disables the small
adjustment.

The shader checks both views again with that transform. It can recover
object motion above 0.08 pixels if the right vector matches camera
motion within 0.03 pixels and both native speeds are at most three
pixels per frame. The four neighboring samples must support the same
difference within 0.04 pixels, and the previous depth and corrected
motion must agree with the matched surface. Smaller discrepancies and
ambiguous edges keep their original motion. See the [pose tests](../tests/motion_pose.cpp)
and [moving and idle comparisons](motion-depth.md).

## Verifying a lab build

Enable `QUIVER_PAIR_TRACE=1` in Quiver Lab. Check camera, clock, render,
Streamline, NGX, GPU and presentation records together with
[the trace checker](../tests/pair_trace.py). In a build compiled with
`QUIVER_PAIR_BURST`, keep camera pairing enabled at a positive separation
and choose only one of these optional controls.

| Lab variable | Control |
| --- | --- |
| `QUIVER_PAIR_ZERO=1` | Render both eyes at the original pose and lens. Check the pair during a pan. |
| `QUIVER_PAIR_SHIFT=1` | Apply only the lens offset. The scene should move uniformly while flat UI stays in place. |
| `QUIVER_PAIR_PULSE=1` | Move 0.032 units on engine frame numbers congruent to 1 modulo 4. All other frames keep the original pose. |

Use [pulse.py](../research/pairs/pulse.py) with a stationary raw burst.
A camera pulse must appear in the intended physical image. Matching
evaluation tags alone missed a launch where the logical game buffer
was one image ahead of the swapchain index. After tracing the actual
render target, the strongest pulse appeared on the requested phase in
both the Part I title and bedroom controls, with mean absolute errors
6.98 and 3.88 times the next-highest phase, respectively.

## Historical Part I menu experiment

The following notes describe a standalone geometry experiment from before
the independent camera implementation. It reached the curtain menu only
with visible lighting and post-processing errors. The experiment and
its descriptor mirroring are absent from the packaged mods.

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

The camera's view-to-world, world-to-view and projection matrices start at `0`, `40` and `80`. The orientation vectors are at `310`, `320`, `330`, the eye position at `340`, and inverse aspect, zoom, near and far planes at `350` through `35c`. The frame starts with a 64-bit number. In the prepare job the engine compares current and previous directions, position delta and zoom before setting the flag at `15a87`. The comparison detects a nearly stationary camera. It cannot reliably identify all camera cuts.

## Measurements

The first test on a 5090 at 1280×720, capped at 30 Hz, covered startup, the main menu, loading a prologue save and the couch cinematic.

* There were 4,429 complete frame records across 13 worker threads. Each had two camera publications, two copies and **one** global constant setup. Return address `1ef01d8` accounted for 2,740 calls and `1eef841` for 1,689.
* The requested main camera positions at offsets 0, +16, +32 and −32 matched the prepared copies to within 0.000003 game units. Slot 1 remained centred. All 4,429 main poses and sampled projection entries matched at constant setup. Each slot's previous pose and projection matched its preceding frame in all 4,428 transitions at the logged precision. Horizontal and vertical jitter survived the offset.
* In two separate menu captures at ±32 the median horizontal motion of the window was 44.35 pixels (168 patch matches, region 640,60–865,485). The menu region moved 0.001 pixels (88 matches, 70,215–420,485). Measured using Threshold's `stereo_disparity.py` with 32-pixel patches and 24-pixel stride. The curtains move over time, so this comparison cannot test simultaneous rendering.
* The near plane was 0.24 throughout. Far changed from 5,000 to 200. In the opening couch shot the projection diagonal started at −1.94444 and 3.45679 with normal depth, then the horizontal magnitude rose to 2.77778 on a cut.

## Checking the second view path

See the [render scheduling trace](render-scheduling.md) for the frame
counter dependencies and the optional read-only clock probe.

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

## Paired geometry experiment

Mode `pair` is a diagnostic for the 1280×720 lab. It allocates one mirror for each of three shader-visible heaps, each with 786,432 resource descriptors. The game creates these in the loop at `1ee40a7` using the allocator at `1ecbed8`. The probe requires the allocator checksum and exact heap shape. It mirrors SRVs, UAVs and CBVs. A copied camera CBV on the mirror points at a separate upload containing the opposite eye. A material writer can run before or after the descriptor copy. The private upload has 32,768 slots of 2,816 bytes (88 MiB). Once full, it refuses new addresses. Keep this experiment to short captures.

Set `camera.millimetres` as above to request a pair. Zero disables the second draw. When the probe confirms camera substitutions, it records eligible indexed draws and indirect draw executions twice into half-width viewports in the same command list. It restores the descriptor tables, viewport and scissor afterward. Eligibility includes a depth attachment, a single approximately 16:9 scene viewport, and a known type for indirect signatures.

The default compositor stays separate. This experiment leaves deferred shading, temporal reconstruction, screen-space effects and UI sharing the original full-width frame. The menu test showed uneven lighting and mismatched fog between the two halves, even near zero separation. Text was visible in both halves. The two eyes still need separate post-processing and one controlled UI composite.

In the first successful menu test, frame 558 had 13 paired camera uploads and 164 descriptor substitutions across 24,580 copied descriptors. Of 156 calls matching the scene filter, the probe recorded 96 indexed draws and 58 indirect draw calls twice. Two indirect signatures were left unchanged. The simulation and the command-list submission count were left alone.

Each measurement below compares the halves of **one** 1280×720 capture. Threshold's `stereo_disparity.py` used 24-pixel patches at 16-pixel stride, maximum shift 50 and a window region of 320,60–432,485 in the 640×720 half. The median changed sign when the eyes swapped. The near-zero control had a residual offset. Shared effects and moving curtains limit the precision of these measurements.

| Requested offset per eye | Window patches | Median horizontal disparity |
| ---: | ---: | ---: |
| +32 mm | 164 | +20.36 pixels |
| −32 mm | 150 | −24.34 pixels |
| +1 mm | 162 | −1.70 pixels |

Returning to zero restored the original full-width view and the log reported no second draws. These measurements cover the curtain menu only. The earlier Hometown cinematic measurements used single-camera modes.

The descriptor test uses synthetic addresses and no GPU.

```sh
x86_64-w64-mingw32-g++ -std=c++20 -O2 -static -Wall -Wextra -Werror research/replay/pair_test.cpp -o build/camera/pair_test.exe
mkdir -p build/camera/wine
WINEPREFIX="$PWD/build/camera/wine" wine build/camera/pair_test.exe
```

## Original experiment constraints

Keep pose and prior pose per eye and share one jitter sequence. Separate DLSS viewports, TAA, motion, fog, ambient occlusion and reflection histories. Keep world updates, culling queues, streaming and UI advancement to one per simulation. Widen the central culling frustum to cover both off-axis projections. Correlate jobs by frame number, since a single thread-local eye state cannot cover the observed workers. Before accepting a pair, test zero separation with replay forced on, camera cuts, lateral motion and visibility around foreground edges.
