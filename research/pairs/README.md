# Independent camera validation

Keep these captures and logs private. Use an isolated Quiver Lab install.
A complete pair should contain two images of the same simulation step.
Queue ordering, camera pose and what was actually written to each image
are different checks.

## Build and collect

After preparing the normal dependencies, build an instrumented proxy.

```sh
cmake -S . -B build-camera-lab -G Ninja --toolchain cmake/mingw-w64.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-DQUIVER_PAIR_BURST -DLATEST_DLSS=ON
cmake --build build-camera-lab --target firefly jackson
```

Start a lab run with stereo enabled, method `cameras`, frame generation
disabled and a fixed DLSS or DLAA mode. Set `env.QUIVER_PAIR_TRACE=1`
and `env.QUIVER_PAIR_BURST=1`. Touch `pair.capture` in the run directory
when the scene is ready. Each change of timestamp requests ten packed
backbuffer copies. The probe reads them after the existing frame fence
retires. A burst uses about 80 MiB at 1080p or 317 MiB at 4K. File I/O can
distort timing, so measure throughput in a separate run without tracing
or bursts. Use 16:9 SDR and keep each burst in a separate private folder.

The trace and screenshot filenames share the presenter's serial number.
A new pair combines two consecutive game render numbers. A repeat displays
the preceding completed pair, including its original eye order. Verify the
reported serials and compare repeated frames byte for byte.

```sh
research/pairs/check.py game.log burst/pair-*.raw
python3 research/pairs/unpack.py burst/pair-*.raw
```

## Verify scheduling and GPU submission

Choose a steady gameplay interval with no loading screen or settings
changes. The last four serials may still be in flight. For example, if
pairs 500 through 600 fall inside such an interval, run

```sh
tests/pair_trace.py game.log --gpu --first 500 --last 600
```

The `GPU eye` result records the frame number, eye and projection sign
that traveled on the actual DLSS command list. The presenter samples
and clears the marker in queue order. The `acquired` and `written`
fields independently identify the physical DXGI image and the last game
image transitioned to PRESENT. These indices can differ, even when all
the DLSS identities agree. The game image is copied before the application
hands it off. Presentation consumes that copy on the direct queue.

## Verify the displayed camera

For a separate stationary control run set `env.QUIVER_PAIR_PULSE=1`.
This moves only the camera on render numbers congruent to 1 modulo 4.
It has no off-axis shift. Keep both the camera and scene as still as
possible. Look for a unique peak at phase 1 in both title and gameplay.
A moving object or first-person camera animation can obscure the signal.

```sh
research/pairs/pulse.py game.log burst/pair-*.raw
```

The report counts the physical-to-game backbuffer indices for the original
renders in the burst. Verify that `unobserved` is zero. Repeat the test on a
Part I launch where `acquired` differs from `written` in the first gameplay
trace. Use `--require-offset` to make the check fail if any sampled image
has matching indices or lacks a game buffer marker. In both cases expect
the pulse in phase 1. This image check also works without a DLSS marker.

For the motion control use `env.QUIVER_PAIR_ZERO=1` instead, keeping
separation positive in settings to leave both camera renders enabled.
Record a burst during a slow camera pan. Use `tests/pair_trace.py --zero`
and `tests/pair_views.py` to compare motion within a pair to motion
between successive pairs. Pass only distinct completed pairs to the
motion test. An adjacent repeat has identical pixels by design.

The lab flags and capture files are independent of Quiver's stereo
controls. The burst file trigger and readback allocation are excluded
from ordinary builds.

## Check the physical output with frame generation

Use an instrumented build as above. Enable `env.QUIVER_PAIR_TAG=1`
and launch the lab with Sight. Leave the file trigger off. It captures
the input pair before frame generation and cannot measure generated
output. Instead save consecutive Vulkan presents using
[`tests/lab_burst.py`](../../tests/lab_burst.py) on the lab host.

Each half of a complete pair contains a 16-pixel tag in its bottom row,
starting at the left edge of that half. The compositor stamps this after
packing the two eyes. A white pixel sets a bit and a black pixel clears
it. Read left to right, least significant bit first.

| Bits | Meaning |
| --- | --- |
| 0–7 | Pair number modulo 256 |
| 8 | Source camera (0 left, 1 right), including eye swap |
| 9–11 | Interpolation index (0 real, 1 through 5 generated) |
| 12–15 | Sentinel 0xA (black, white, black, white) |

Two halves must have opposite eye numbers and agree on pair and
interpolation index. A generated sequence should count up from 1, then
finish at 0 with the same pair number. Check the uncoded image region
for motion between frames too. A changing tag alone cannot prove that
the images contain new interpolated content.

## Verify neural blending against the same render

Use a private neural build compiled with `-DQUIVER_PAIR_BURST`.
Enable `env.QUIVER_NEURAL_AB=1` in the lab and turn on neural rendering.
While the scene is visible, touch `neural.capture` in the run directory.
Continue rendering for a few seconds so the captured NGX slot can retire.
Each new timestamp requests one mono or left-eye sample. At 4K allow
roughly 127 MiB per request and exclude those frames from timing runs.

The run directory contains `native-`, `neural-` and `blended-` raw images
with matching serials. A `scene-` file appears only if the game supplied
a fresh pre-HUD image. Keep all captures out of the repository. To check
the blend against a CPU reference, run

```sh
research/pairs/neural_ab.py game.log private/native-*.raw
```

The check compares every pixel at the original bit depth. It reports
native pixels protected from neural changes, any altered alpha, and
differences beyond one code value from the reference. Check both a menu
with visible text and a character close-up. Verify that the scene mask
preserves glyph edges while leaving the foreground character available
for processing. A successful mask check alone cannot identify visual
artifacts in motion.
