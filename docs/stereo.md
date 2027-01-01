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

Immediately before the real Present, a D3D12 command list on the swapchain's
direct queue copies the final colour buffer, draws both eyes back into the
swapchain and returns it to PRESENT. The intermediate colour texture, SRV
and RTV use the backbuffer's format. Four fenced sets of scratch textures,
descriptors and command allocators allow frames to overlap. The compositor
doesn't keep references to swapchain buffers after submission.

For each output pixel the shader searches for the nearest visible source
point that projects there. The signed shift for one eye, in fractions of
image width, starts at `0.5 × separation × (convergence / z − 1)`. The
opposite eye uses the reverse sign. Near objects use a smooth compression
that limits the total crossed disparity to the user setting (2% by default). The shader interpolates
across continuous surfaces. It looks for background pixels to fill gaps
where one eye sees past the edge of an object.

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
`stereo: HSBS` lines include whether that frame used depth and the number
of frames using depth in the reporting window. A packed frame by itself
doesn't prove that stereo depth works.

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
