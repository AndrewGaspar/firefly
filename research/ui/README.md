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

Only lab runs with a run directory can write the raw files. They may include
the entire game window. Keep them private and outside the repository.
Files with `ui-8-4`, `ui-8-c0`, `ui-c0-4` and `ui-4-c0` in the name
are RGB10A2 snapshots immediately before the indicated hexadecimal state
change. The `b` suffix marks another distinct resource with the same
transition. `ui-rgba8.raw` is an optional RGBA8 target. Use the logged
format and row pitch to decode the two `ui-final` snapshots. Compare
scene edges and text against both snapshots, since command recording
on several CPU threads can straddle a Present boundary.
