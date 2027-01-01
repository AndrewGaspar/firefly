# Depth-based stereo

Enable DLSS in the game's display settings and turn on **Half side-by-side 3D**
in Quiver. The swapchain keeps its normal resolution. A stereo display or viewer
must expand each half to the full width. The left eye comes first unless
**Swap eyes** is on.

Start with **Eye separation** at `0.020`. A distant background point then
moves by up to 2% of the image width between eyes. Lower it if the effect is
too strong. A separation of zero restores the original mono image.
**Convergence distance** places the screen plane in game units. Points closer
than that appear in front of the display. Moving the plane farther away
brings more of the scene forward.

## How the two views are made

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

This is a reconstruction from a single camera. It cannot recover hidden
geometry. Thin objects, hair, reflections, transparencies and depth-of-field
blur can leave fringes or stretching. The final colour includes the UI, so
text and markers over a 3D scene can inherit the depth underneath. A frame
without fresh depth is duplicated into both halves. This keeps menus,
loading screens and video visible without reusing a previous scene's depth.
The compositor doesn't generate per-eye motion vectors for frame generation.

## Validation

Run `tests/stereo` on the development host. It compiles the same horizontal
search used by the pixel shader as native C++ and checks normal and reversed
depth, the screen plane, maximum near disparity, foreground occlusion and
background gap filling. `scripts/build` compiles the shaders with DXC.

For a lab run, inspect the mod log for the evaluation list and presentation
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

## Early lab measurements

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

## Queue ordering verification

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
