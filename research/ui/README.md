# Identifying a HUD-free scene texture

These builds of both games tag depth, motion vectors and DLSS input and
output. The observed Streamline tags didn't include a separate HUD or a
HUD-free scene. The Part I executable has resource names for a HUD-free
buffer in its FSR frame generation path. The DLSS path needs its own check.

## Running the probe

The probe is compiled out of regular builds. Use a separate build directory
after preparing the normal build dependencies.

```sh
cmake -S . -B build-hud -G Ninja --toolchain cmake/mingw-w64.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-DFIREFLY_UI_PROBE
cmake --build build-hud --target firefly
```

Launch `build-hud/firefly/mod` in Quiver Lab with DLSS and stereo enabled.
Use 1920×1080 SDR for the initial check. Keep the view steady from 19 to
22 seconds after the first depth frame. The probe observes full-size
resources at the native D3D12 command list's ResourceBarrier call.
It logs states, texture flags, dimensions, and caller offsets. At 20 seconds
it records a short burst of copies around candidate transitions and samples
the original swapchain buffer before half side-by-side packing. Readback
is requested 50 frames later. This is a diagnostic timing heuristic.
Discard any run with stalled or incomplete copies.

For a specific view, launch with `env.QUIVER_UI_MANUAL=1` and create an
empty `ui.capture` file in the active run directory once the view has
settled. This replaces the timer with a one-shot request. Keep the scene
visible until the `UI readback` lines appear. These lines identify the
source resource for each file.

Only lab runs with a run directory can write the raw files. They may include
the entire game window. Keep them private and outside the repository.
Files with `ui-8-4`, `ui-8-c0`, `ui-c0-4` and `ui-4-c0` in the name
are snapshots immediately before the indicated hexadecimal state
change, in RGB10A2 for Part I and RGBA8 for Part II. A `b` or `c` suffix marks
another distinct resource with the same
transition. `ui-rgba8.raw` is an optional RGBA8 target. Use the logged
format and row pitch to decode the two `ui-final` snapshots. Compare
scene edges and text against both snapshots, since command recording
on several CPU threads can straddle a Present boundary.

## Part I results

At frame 250, run 12 still showed a partially loaded background in the
first RGB10A2 copy. Delaying the capture to 20 seconds in run 15 revealed
the following signatures on the title screen at 1920×1080.

| RGB10A2 resource | Observed states | Result |
| --- | --- | --- |
| A | `0 → 4 → 8 → 4 → c0` | Background with differences over much of the image |
| B | `0 → 4 → 8 → c0 → 4 → c0` | Scene immediately before and after the menu |

Resource B at `8 → c0` and `c0 → 4` had identical RGB data. Comparing
the latter with the first final backbuffer gave exactly 1,908 differing
RGB pixels. Every one fell within the title prompt at x 118–320 and
y 458–477. At the following `4 → c0` transition the same resource
matched every RGB pixel of the backbuffer. Comparing against the next
frame instead gave a difference greater than 1% in at least one channel
at 38% of the pixels. Matching command order matters even in an idle menu.
