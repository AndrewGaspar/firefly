# Stereo 3D

Disable frame generation in the game. In Quiver **Options**, use the live
[Stereo 3D selector](settings.md#stereo-3d) in 0.9.0 builds. **Auto** follows
the display, **Enable** requests half side-by-side and **Disable** returns to
mono. On 0.7.0 use the live **Half side-by-side 3D** toggle.

Choose **Independent cameras** under **Stereo method** for two game
renders per pair. **Legacy depth reprojection** uses one render and its DLSS
depth buffer. The stereo display or viewer must expand each half to the full
width. The left eye comes first unless **Swap eyes** is on.

**Eye separation** sets the target distant disparity. The default `0.006`
means 0.6% of an eye's width. Close-ups can produce much larger disparities.
Start low and check the intro and in-game menus before increasing it.
A separation of zero restores the original mono image.
**Convergence distance** places the screen plane in game units. Points closer
than that appear in front of the display. Moving the plane farther away
brings more of the scene forward.

If narrow objects show coloured fringes, compare the same view with
**Chromatic aberration** and **Film grain** at zero and **Motion blur quality**
off. In Part II the
weapon next to the rider's pack against bright snow is a useful check.
These effects can move colour outside a silhouette even when the geometry
and its depth are sharp.

## Independent cameras

With `stereo.method=cameras`, the game runs a left render and a right render
with the same source pose and simulation time. The game clock defers the
second interval to the next left render. Each eye has a separate view
origin and off-axis projection. See [render scheduling](render-scheduling.md)
for the clock and camera hooks. Streamline constants carry the eye identity
through evaluation. **Eye pair** in Quiver reports whether DLSS history
is split or a reset was requested.

The game's final image can rotate one or two slots ahead of the active
DXGI buffer. The mod recognizes the game's transition to PRESENT and
copies the finished image on that command list. A GPU flag travels
with the image. A full-resolution shader pass selects the new image or
the physical backbuffer if there was no copy. The D3D12 presenter keeps
the renders in four fenced texture slots.

An adjacent left and right with matching pair ID,
settings and reset state form a new pair. The pixel shader samples the two
colour images directly, with no depth warp or hole filling. The game's
interface is already in each render. **Keep HUD at screen depth** and
**Near depth limit** apply only to legacy reprojection. Animated overlays,
world-space indicators and effects with their own clocks can still differ
between independent views.

The swapchain normally flips once per game render. When the next left eye
arrives the presenter displays the preceding complete pair again, preserving
the original backbuffer sequence. This gives 60 new pairs per second at
120 game renders per second. A complete pair must wait for its second
render. A high physical refresh count alone cannot establish latency,
matching simulation time or eye alignment. A fully virtualized swapchain
can hold the physical flip while advancing its logical index.

After a resize, camera cut or missing partner, the presenter drops stale
views and shows the current image in both halves until another pair is
available. If a live DLSS change switches input resolution between eyes,
the presenter can repeat the preceding complete pair once. It skips
generation during that transition. Repeated resolution changes cannot
hold the old image indefinitely.

The **Stereo output** and **Eye pair** readouts distinguish a
flat image from a completed pair. Loading screens, movies and two-dimensional
interfaces may have no view-dependent content even with a completed pair.
Camera hooks require a recognized game build. Check the output status if
the game updates.

### Frame generation with independent cameras

In a build with **Prepare DLSS frame generation**, use SDR, disable VSync
and in-game frame generation, and choose a fixed DLSS mode or DLAA.
Enable preparation and restart the game. Set **Frame generation multiplier**
in Quiver after launch. See [live controls](settings.md) for GPU and
profile requirements. The legacy depth method cannot use this option.

Preparation creates a logical swapchain for the game. The presenter tracks
the actual image written by the game in that chain. It can then hold the
left render without flipping the display, preserving the sequence of
buffers the game expects. Each newly completed pair supplies two
full-resolution colour images to separate DLSS frame generation features.
Each feature uses its own camera, motion vectors, depth and history.
The presenter packs the two generated images at each matching interpolation
time, then presents the real pair. Eye swap applies to both kinds of output.

A 2× request adds one generated pair between consecutive real pairs when
generation succeeds. There are still two game renders per real pair.
Scene cuts or missing inputs may interrupt generation. The interface is
part of the input colour images, so text and indicators can show artifacts
during interpolation. Check animated scenes as well as the menu.

### Neural rendering and the interface

In the [private DLSS 5 build](dlss.md#dlss-5-lab-experiment), each camera
has its own full-resolution input and temporal history. The mod processes
the two eyes before packing them for display. The same process applies
to a single image in mono.

On recognized 16:9 SDR render paths, the mod captures a scene before the
game draws the interface. A GPU flag identifies a fresh capture. When
available, this scene goes into the model to keep text from affecting
nearby shading. The compositor restores the original pixels where the
interface changed the image, with a gradual transition for faint edges.
It uses the same SDR format throughout. This protection is automatic and
independent of the legacy **Keep HUD at screen depth** switch.

Without a matching capture, the model receives the current finished
frame, including any text. Labels already drawn into the scene can also
change. Use **Show original** to compare the effect on faces and lighting.
**Subtle** limits large corrections and retains more of the original
colour than **Balanced**. **Full** uses the selected model's output at
the requested blend.

In [same-frame comparisons](../research/pairs/README.md#verify-neural-blending-against-the-same-render)
at 3840×2160, Jackson's Photo Mode with **Full** and model B preserved
all 1,858,806 fully protected pixels exactly. Hiding the interface left
zero protected pixels. A 360×430 face crop contained no protected pixels
in either case. Its mean absolute change per RGB channel was 7.37 with
the interface visible and 6.93 with it hidden, on a 0–255 scale. These
checks cover the real renders before frame generation.

Firefly's title prompt showed a glow when the model received the finished
frame. With **Full** and model B at 4K, the mean absolute channel change
in the 2,272 pixels immediately surrounding the bright letters fell from
7.07 to 0.83 on the same scale after switching to the pre-interface
scene. The earlier measurement used two screenshots of the same menu.
The new one compared images from a single render. All 5,967 fully
protected prompt pixels matched the original at 10-bit precision.

## Legacy depth reprojection

For `stereo.method=depth`, enable DLSS or DLAA in the game. This is the
method used in the 0.3.0 release.

The proxy observes the game's Streamline depth tags and camera constants. At
DLSS evaluation it copies plane zero of the depth texture while it is valid,
then restores the resource state. The active render region can be smaller
than the texture when upscaling. The shader reads the tagged extent, with one
depth sample per source texel along each horizontal scan line.

A worker can start recording the next evaluation before the previous Present.
A CPU flag lost some captures in the first implementation, especially at high
frame rates. Both games submit the evaluation list to the presentation queue
in the observed runs. The copy and a one-word flag now travel together on
that queue. The shader checks the flag and the presentation list then clears
it. This path requires a direct graphics list. A new build using async
compute for evaluation would need a separate synchronization strategy.

Immediately before the real Present, a D3D12 command list on the swapchain's
direct queue copies the final colour buffer, draws both eyes back into the
swapchain and returns it to PRESENT. The intermediate colour texture, SRV
and RTV use the backbuffer's format. Four fenced sets of scratch textures,
descriptors and command allocators allow frames to overlap. The depth target
is shared in queue order. Each set holds a reference through its last use.
The compositor releases its swapchain buffer references after submission.

For each output pixel the shader searches for the nearest visible source
point that projects there. The signed shift for one eye, in fractions of
image width, starts at `0.5 × separation × (convergence / z − 1)`. The
opposite eye uses the reverse sign. Near objects use a smooth compression
that limits the total crossed disparity to the user setting (2% by default).
At the outer edges of each eye, disparity fades smoothly to zero. This keeps
the full field of view and avoids stretching the last column of pixels
across a gap. The shader interpolates across continuous surfaces. It looks
for background pixels to fill gaps where one eye sees past an object.
As the gap widens, the fill samples farther into the background. It checks
the candidate's depth and mixes in a point just behind the edge when the
colour changes sharply, to soften reflected detail.

This is a reconstruction from a single camera. It cannot recover hidden
geometry. Thin objects, hair, reflections, transparencies and depth-of-field
blur can leave fringes or stretching. A frame
without fresh depth is duplicated into both halves. This keeps menus,
loading screens and video visible without reusing a previous scene's depth.
The compositor doesn't generate per-eye motion vectors for frame generation.

### Legacy HUD and menu depth

With **Keep HUD at screen depth** on (`stereo.protect_hud=1`), the mod
looks for a copy of the scene before the game draws its interface.
The shader compares the original backbuffer with
this copy, estimates overlay opacity from the largest relative change in
any colour channel, and adds the displaced background underneath. Opaque
white text and black icons stay at screen depth. Translucency and colours
close to the background can still let some movement through.

This path requires the recognized game build, a 16:9 SDR output, native
frame generation off and a matching full-size scene target. Each scene
copy sets a second GPU flag. Without it, the compositor reprojects the
final frame as before, so text can inherit the depth of the scene.
The colour copy stays on the GPU in ordinary builds. Set
`QUIVER_STEREO_HUD=0` before launch to bypass the resource hook entirely.
See [the lab probe](../research/ui) for how the scene target was identified.

Pause menus use a different rendering sequence. Starting in 0.3.0 the
mod marks a scene texture when it sees the normal sequence, then recognizes
the same object in the alternate sequence. A new texture, or switching on
stereo for the first time while paused, can leave the menu unprotected
until the normal sequence runs. Other interface layers may also use
different paths.

## Validation

For the full sequence of checks, see the [stereo test plan](stereo-test-plan.md).

Run `tests/stereo` on the development host. It verifies pair order, eye
swap, reset and missing-frame handling. It also compiles the same horizontal
search used by the pixel shader as native C++ and checks normal and reversed
depth, the screen plane, maximum near disparity, foreground occlusion and
background gap filling. `scripts/build` compiles the shaders with DXC.

In camera mode, `stereo: camera frames=600` reports new pairs, repeated
pairs, flat frames and physical flips held. A steady sequence has 300 new
pairs in 600 game renders. See [the pair diagnostics](../research/pairs)
for checking individual renders and actual displayed buffers in the lab.

For a legacy lab run, inspect the mod log for the evaluation list and presentation
queues, camera near and far planes, depth format and active extent. The
`stereo: HSBS` lines include the most recently retired GPU depth flag, the
number of depth frames in the reporting window, the number of CPU recordings
and how many overlapped another recording within the same Present interval.
The flag readbacks lag by four frames. A packed frame by itself doesn't
prove that stereo depth works.

Set `env.QUIVER_STEREO_TIMING=1` in Quiver Lab for D3D12 timestamp queries.
The `stereo: GPU composite` lines give sample count, mean and peak GPU
milliseconds over the reporting window. This measures the backbuffer
copy, stereo draw and transitions on the presentation queue. It excludes
the earlier depth copy, CPU work, display scanout and the game's rendering.
Desktop runs skip these queries entirely.

Capture a scene with distinct foreground and background detail. Run
`tests/disparity.py screenshot.png` with NumPy and Pillow available. The
tool matches textured patches along each scan line between the two halves
and reports the 5th, 50th and 95th percentiles of horizontal disparity in
packed pixels and percent of eye width. Positive values are in front of
the screen. Small values around zero across the entire frame suggest flat
duplication. Check the images as well, especially hands, subtitles, hair
and moving silhouettes. A low match count makes the estimates unreliable.

Repeat with eyes swapped, then with separation set to zero, during camera
motion and after a resize. Eye swap should reverse the disparity distribution.
At zero separation the output is a single full-width view and the disparity
tool no longer applies.

Use `tests/disparity.py screenshot.png --edges` to look for stretching at
the seam and outer edges. For each eye boundary it counts rows whose first
0.5% of eye width is nearly constant, within one code value per RGB channel.
It excludes rows without detail across the nearby 4% of eye width. At 4K
this tests 10 pixels per row. Compare the same view between builds. A
uniform object near the boundary can increase this count naturally.
Use `--gaps` on a lossless PNG to count identical runs in the interior,
where a silhouette can reveal missing colour. At 4K this flags runs of
at least 10 matching RGB pixels with a colour difference greater than
20 levels between samples 12 pixels outside each end. Compare moving or
stationary scenes separately. Menus and broad flat colours can also
create these runs.

## Independent camera checks

These Quiver Lab checks used DLAA and separation `0.006`. The measurements
below come from `tests/pair_views.py`. Offsets are in packed eye pixels.
Vertical error uses the subset of patches with a distinct vertical match.

| Scene | Output | Matches | Horizontal p05 / median / p95 | Vertical p95 |
| --- | --- | ---: | ---: | ---: |
| Part I run 49, title | 1920×1080 | 326 | +7 / +9 / +14 | 1 |
| Part I run 49, Hometown bedroom | 1920×1080 | 330 | −3 / +1 / +13 | 1 |
| Part II run 27, Patrol | 3840×2160 | 604 | −11 / −7 / −2 | 1 |

In Patrol, 271 consecutive pairs passed the game clock, previous camera,
per-eye DLSS history and GPU submission checks. A 10-frame movement
capture showed five distinct pairs and five pixel-identical repeats.

With **Prepare DLSS frame generation** and **2×**, we also checked the
final 3840×2160 Vulkan output in Part I run 54 and Part II run 31.
Each 16-image burst alternated eight generated pairs with eight real
pairs. Neither eye repeated. Both eyes showed intermediate motion across
all seven complete intervals in each burst, with vertical p95 of one pixel
in every image. The [capture instructions](../research/pairs/README.md)
explain how the camera and interpolation tags identify each view.
This measures output content. Use a separate timing run to check pacing.

For the Part I motion control, run 48 rendered both cameras at the same
position. All 702 GPU markers in a 351-pair interval matched. The
within-pair colour difference divided by the change between pairs
reached 0.525 at the 90th percentile in a slow movement burst, above
the 0.50 test threshold. Two pan bursts measured 0.411 and 0.034, the
latter with motion blur and grain disabled. These short samples do
not establish motion quality in every scene. Physical display comfort
and input-to-display latency remain unmeasured.

## Historical measurements for the legacy depth method

The following results cover development through 0.3.0. They measure
single-camera reconstruction. Independent cameras require separate checks.

### Early lab measurements

On the RTX 5090, the first Part I and Part II builds used a 2% far disparity,
a 3% near limit and convergence at 3 game units. These results predate the
GPU flag and the lower default near limit. Values are horizontal disparities
as percentages of one eye width, measured with `tests/disparity.py`.

| Scene | Output | Matched patches | 5th / 50th / 95th percentiles |
| --- | --- | ---: | --- |
| Part I r4, opening sofa | 1920×1080 | 167 | −1.86 / −0.83 / +2.17 |
| Part I r4, Hometown gameplay | 1920×1080 | 217 | −0.31 / +0.18 / +1.87 |
| Same view, swap on | 1920×1080 | 219 | −1.85 / −0.20 / +0.31 |
| Part I r5, DLAA | 3840×2160 | 248 | −0.69 / +0.01 / +1.39 |
| Part II r5, Patrol | 3840×2160 | 423 | −1.83 / −1.19 / −0.30 |

The early Part I intro shows doubled edges on the blurred cup and foreground
sofa. The opening title text has positive disparity even on black. In the
Hometown gameplay scene, switching back to mono reduced the number of
matching patches from 217 to 34. Match confidence varies with image content.
The measurements establish depth variation and eye order in screenshots.
Viewing comfort on a physical stereo display remains unverified.

### Queue ordering verification

The Steam builds submitted the Streamline evaluation list on the presentation
queue. A wrapper changed the pointer value, but D3D12 private data set on the
evaluation list reached the underlying list at submission.

With the GPU flag active, 600 of 600 frames in one 4K Part I r9 interval had
fresh depth, even though 67 CPU-side recordings overlapped. Another 600-frame
interval in Part II r6 had 10 overlaps and all 600 GPU flags. In the 4K Part I
r9 scene, 254 matches gave −0.71 / +0.04 / +1.22%. After live changes to
separation (0.012) and convergence (2.0), 233 matches gave −0.69 / −0.41 /
+0.64%. These windows test the synchronization mechanism. They don't imply
continuous depth during loads or videos.

### Screen edges and HUD checks

With the taper active, repeated inner-edge rows in Part II's 4K Patrol
scene dropped from 1,718 of 2,057 to 0 of 2,063 in the left eye, and
from 1,187 of 2,160 to 1 of 2,148 in the right eye (runs 7 and 9).
Run 9 retained 409 matches at −1.81 / −1.44 / −0.23% disparity with
zero vertical p95. One 600-frame interval averaged 0.387 ms for the draw
and backbuffer copy.

In Part I run 17 at 4K, the title prompt's 2,423 bright pixels had the
same horizontal centroid in both eyes. The main menu's 3,185 bright pixels
also matched. The loading screen was flat. In Hometown the best match for
the E key prompt was at 0 px, while patches directly above and below it
matched at +21 px. The gameplay frame had 253 matches with disparities
of −0.69 / 0.00 / +1.12% and no repeated rows on any of the four eye
edges. One 600-frame interval had fresh depth and scene flags on all
600 frames and a mean draw and backbuffer copy time of 0.266 ms.
GPU times exclude earlier copies of depth and the scene before UI.
In a second Part I run at 1080p, the title prompt's horizontal offset
was −0.05 px with protection enabled, +17.60 px with it disabled and
0.00 px after re-enabling it without leaving the title screen.

The updated fill was compared in the same 4K Hometown bedroom view in
Part I runs 17 and 22. The `--gaps` count fell from 339 rows to 22 in
the left eye and from 12 to 3 in the right. All four outer and seam
edges still had zero repeated rows. The newer frame had 250 matches at
−0.72 / 0.00 / +1.13%. A second capture during movement had two and
three rows flagged respectively. These counts measure one symptom of
missing scene detail and do not establish reconstruction accuracy.

### 0.3.0 pause and subtitle checks

These 4K SDR measurements used the alternate scene capture in the lab.
The figures are offsets between the centres of bright pixels in the
Options label, in packed pixels. Run `tests/disparity.py image.png`
with the indicated crop.

| Game and view | Run | Crop | Horizontal | Vertical |
| --- | --- | --- | ---: | ---: |
| Part I, Hometown pause | 25 | `--hud-crop 80 560 200 124` | −0.055 | +0.001 |
| Part II, Patrol pause | 14 | `--hud-crop 70 510 200 90` | +0.045 | +0.006 |

Without alternate capture, the Part II label measured −33.81 px in
run 11. Part I's earlier cinematic pause in run 21 had about −22 px
of offset. The Part I views were different. The bedroom subtitle in
run 25 matched best at 0 px, while the nearby shirt matched at +21 px.
The outdoor Patrol scene in run 14 retained 422 matches at −1.83 /
−1.19 / −0.32% and zero repeated edge rows. Menu blur can still produce
halos where a translucent panel crosses moving objects.
