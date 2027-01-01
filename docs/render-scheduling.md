# Part I render scheduling

The two eyes use separate outer iterations of the engine with a single
simulation update. The [camera study](native-stereo.md) describes the
renderer in this Part I build. All addresses below are hexadecimal RVAs.

## How the frame advances

The context pointer at `6433108` is entry 1 in the array accessed through
`3de58c`. Its fields at `40` and `48` are separate 64-bit counters. The first
advances once per outer iteration. The second advances only with a nonzero
game clock delta. The phase at `50` identifies progress through a frame.

| RVA | Observed operation |
| --- | --- |
| `11ce130` | Prepare render record zero at startup. |
| `11d448a` | Begin one outer iteration. |
| `11d450f` | Look up the render record indexed by the current counter at `3650bb0`. |
| `11d4532` | Bind worker `11df208` to that record. Submit at `11d45ac` and wait at `11d45c2`. |
| `11df293` | Publish the worker's record through `1ec7710`, including job-local storage. |
| `11df38b` | Select camera finalization job `11e1704` for phase 3. |
| `11df4bb` | Invoke draw `11c41e4` in phase 6. Phase 7 follows through job `11ddd68`. |
| `11d45ce` | Increment the context's frame number at `40` after the worker returns. |
| `11d45e9` | Increment the second counter at `48` unless the zero-delta test at `11b9cf8` succeeds. |

## Why a second draw would fail

Draw fetches the published record from `3b3e44`. It compares the last draw
number at `35c5590` plus one with the context frame number at `11c4238`.
Preparation compares that same number with the first eight bytes of the
record at `11c4f40`. It also selects frame-indexed data at `11c51b7`.
The submitted render job stores a dependency derived from the number at
`11c433c`, and the draw path can wait for a specific current or prior
record at `11c43e7`.

Finally, draw prepares the next record using the current record's number
plus one at `11c4435`. This must match the rendering counter plus one at
`1ec676b`. The counter is published at `1ec6e79`. The outer loop picks
up the newly prepared object on its next iteration. Repeating draw within
phase 6 would violate the first comparison. Advancing only the rendering
counter would also desynchronize the worker's frame, context and dependencies.

## Can the world clock stay still?

The game clock begins at context offset `d8`. The multiplier control binds
to that address at `63d2ac`. The test at `11b9cf8` compares offset `20`
within the clock with zero, so the relevant float lives at context offset
`f8`. Preparation copies the clock from context offset `e0` into the frame
at `6908`, placing the delta at `6920`. With zero delta the renderer also
reuses the preceding record's pointer and count at `13820` and `13828`
through `11c6087` if a previous frame exists.

### Holding a pair

The loop at `1f9f13d` calls `200d410` at `1f9f171` once for each of ten
clocks. Each address is `context + 60 + index * 78`. Their incoming
deltas differ. The game clock is index 1 and the second clock copied into
the frame is index 3. Their 64-bit times are at `6910` and `6988` in the
render record. The deltas follow each time by `10` bytes.

[The hook](../src/clock_pair.cpp) checks the executable identity, loop
and clock routine signatures, return site, context and slot alignment.
The [pair scheduler](../src/clock_step.h) passes zero as the input delta
on a matching right iteration and defers each clock's elapsed interval
until the next advancing iteration. The original clock routine still
applies its own pause, rate limits and fractional tick bookkeeping. A
live switch to mono consumes the deferred time. A frame gap or explicit
zero input discards it. Under heavy load, the game's normal upper bound
on an individual time step still applies to the combined interval.

Before publication, the game must have visited all ten clocks in order.
A right eye must match all ten left timestamps with zero delta. The two
copied clocks must also match in the render record. A failed check
cancels the pair. The outer, draw and render frame numbers continue to
advance with each eye. The simulation counter for a right iteration
includes the left update, then stays unchanged for the next left.

### Releasing scripted render settings

The Part I scene settings mixer at `1f03780` checks the previous game
delta at `1f0387b` and the current one at `1f03895`. A paused frame
skips target updates. On the first frame after a pause, the mixer also
retains scripted settings with zero release time. With a synthetic hold
every other frame, neither eye could retire these settings.

In Hometown, the office close-up set the far plane to 30. Its script
released that setting about five seconds later. The old layer stayed at
full weight into the drive, clipping the road in both eyes. In mono the
game removed it immediately, switched to 100, then restored 5000.

[RendererPause](../src/renderer_pause.h) recognizes an advancing left
update, its matching held right, then another advancing left on the
same clock. Only on that third update does the mixer's previous-delta
test ignore the synthetic pause. Native pauses and the current-delta
test keep their original behavior. The mod leaves all clock fields,
the layer weights and the clipping distances under engine control.
See the [office cut test](stereo-test-plan.md#office-to-car-cut).

Part II inlines the same previous-delta test. At `1478cbe` Jackson clears
the result in `R8B` only when the same clock and frame checks pass.
The current-delta test at `1478ccf` still handles actual pauses.

In the Prologue comparison, both runs went from 10 to 1500 at the city
cut. The difference appeared on horseback. Without the guard, seven
expired layers remained active for 233 advancing frames, then ten for
236 more. The far plane stayed at 4800. With the guard, the mixer
retired seven layers on one update and three on a later update. The
next pair used 24000 at the same camera position. The mod sets no
scene-specific distances.

### Script requests on held frames

Part I can request a scripted lighting blend only on held right-eye
ticks. The request disappears before the next advancing tick, so the
layer stays at zero instead of fading in. Firefly checks the primary
view at the native mixer entry. [ScriptRequests](../src/script_requests.h)
requires the same unambiguous request on two consecutive held rights,
each followed by an advancing left with the same layer and no request.
It copies that layer's existing target into the request for the second
left's mixer call. The engine still computes the fade. The temporary
request is cleared on return if it remains in that same slot.

A missing or changed request on the right, a real pause, a cut or a
frame gap breaks the sequence. The mod never forces a light to stay on.
In Hometown the unmodified game can also turn off the sink lights after
Sarah stands still and restore them when she moves.

### Holding the camera-speed blend

Both games use the auxiliary clock at index 3 to divide camera displacement
by elapsed seconds. On a held right eye its tick count at `69a0` is zero.
In Part I the reciprocal at `205eb2e` can produce a nonfinite speed, which reaches
a smoothing step at `205ebcf`. The filter then feeds nonfinite values to
both shader parameter blocks, even on subsequent moving frames.

Part II computes the reciprocal at `143154b` and remaps the speed at
`1431586`. Its smoothing step is inlined. Jackson keeps the native remap
and checks its result. When a verified held frame would feed NaN into
a finite filter, it resumes at `143164a`, preserving the blend, velocity
and direction from the preceding left eye. Two shader parameter builders
read this blend at `1408daf` and `1421158`.

[AmbientClock](../src/ambient_clock.h) matches prepared records by frame,
pair, eye and auxiliary time. A held right eye with a nonfinite target
and finite filter state reuses the current blend at this call only.
A stationary left camera or paused game can still have a moving auxiliary
clock. If the auxiliary clock itself was also stopped on the left, as at
startup, both mods let the native routine handle both frames. No clock or
blend value is synthesized.

### Where character animation gets its delta

The Part I initializer at `1fa8288` assigns `context + d8` to the
animation clock pointer at `3663838`. This is the same game clock held
on the right iteration. The routine at `207a3c0` reads its tick delta
at `28`, converts it to seconds and applies Master Anim Clock Scale
from `36637e0`. Its adjustment at `68f5184` applies only to a positive
delta. The clock update clears `28` at `200d4dd`. A zero input also
prevents new ticks from accumulating at `30`.

This static trace covers the default animation time source. It does
not establish how every cutscene, cloth simulation or particle system
handles a held tick. Firefly leaves those subsystems alone.

## Lab results

The original camera and scheduler probe only observed the game's own
updates. Across 12,108 Part I records, it found 3,359 zero-delta game
frames. Game time stayed still in every one of them, while the second
clock advanced in 3,358. The prepared camera changed twice. A paused
game clock alone was insufficient evidence of matching viewpoints.

A second 1080p SDR test enabled the paired clock hook while leaving the
camera unshifted. It included movement, pause and resume. All 6,863
captured records matched the expected outer, render and draw frame
numbers. Every simulation counter change agreed with the previous
record's delta. A saved-game load replaced the game clock on a right
iteration and caused that pair to be rejected. Across 3,357 held pairs
with camera data, the unshifted camera position matched in 3,356.
A camera cut while entering the bedroom accounted for the exception.

Eight subsequent integrated Firefly tests yielded 26,534 accepted pairs
with both clock samples available. On each right iteration, both copied
timestamps matched the left, both deltas were zero, and the simulation
counter had advanced by exactly one if the left delta was nonzero and
by zero otherwise. Seven tests included a saved-game clock reset. Each
reset invalidated one pair. In a steady 500-frame gameplay sample the
engine advanced 4.167 seconds of game time over 4.158 seconds between
the first and last samples, consistent with the 499 intervals between
sample timestamps.

Clock checks measure the engine jobs. They do not validate the camera
actually used by the GPU or the swapchain buffer presented to each eye.
A zero-separation control during a rapid pan showed up to 7 packed pixels
of horizontal error at the 95th percentile despite matching game clocks.
Verify captured pixels, GPU markers, temporal histories and movement
independently with the [stereo test plan](stereo-test-plan.md).

### Motion checks and buffer ordering

In a later intro capture, 29 of 32 reliable vertical matches on a moving
arm were within one pixel. Three differed by two to four pixels, giving
a 95th percentile of 2.45 pixels. The game wrote the next buffer after
the one DXGI reported in all 10,400 sampled frames of that run. The old
compositor used the reported index and could combine neighboring updates.
That sample cannot isolate an animation problem.

The revised compositor tracks the game's final transition to the present
state. In a subsequent 1080p zero-separation control, the reported and
written indices matched on all 8,178 sampled frames. All 15 distinct
captured pairs had 95th-percentile horizontal and vertical errors of zero
pixels on reliable patches. The [motion test](../tests/pair_views.py)
still reported a 90th-percentile eye difference relative to movement
of 0.525 during walking and 0.411 during a pan. The walking sample
exceeded the test's 0.5 threshold. A second pan with both
`graphics.motion_blur=0` and `graphics.film_grain=0` measured 0.034.
Those runs used different movements and changed both effects together.
In a separate 1080p launch of the instrumented 0.5.0 candidate, the
game wrote one slot ahead of the physical swapchain index in all
3,963 recorded GPU samples. The [camera pulse test](../research/pairs)
identified the intended frame in the title and bedroom captures. Its
signal was 7.52 and 3.67 times the next strongest phase, respectively.
All eight repeated pairs matched pixel for pixel.

## Check the paired mod

For a full mod run, enable `QUIVER_PAIR_TRACE=1` in an isolated lab.
Compare `pair-clock` with the camera, renderer and presenter events
using `tests/pair_trace.py`. Run the deterministic clock checks locally
with a C++20 compiler.

```sh
c++ -std=c++20 -Wall -Wextra -Werror research/scheduler/test_clock.cpp -o /tmp/firefly-clock-test
/tmp/firefly-clock-test
```

## Reproduce the unmodified clock baseline

The [scheduler probe](../research/scheduler/probe.h) extends the standalone
camera probe in the isolated lab. Follow the [camera setup](native-stereo.md)
and add the scheduler flag before launch. Use camera mode 1 so the probe
leaves camera poses alone.

```sh
quiver lab edit "$instance" env.FIREFLY_CAMERA_PROBE=1 env.FIREFLY_SCHEDULER=1
```

Play a short section, open the pause menu and return to play. The probe
records frame numbers below 90,000 at the return from `11c4ecc`. It writes
`firefly-scheduler.csv` beside `firefly-camera.csv` in the cloned install.
The clock deltas come from frame offsets `6920` and `6998`. The context
counter at `48` should reflect the previous record's game delta because
the outer loop increments it after the job. Run the analysis on both files
from the same launch. The second command checks the analyzer with synthetic
data and requires no game.

```sh
python3 research/scheduler/summarize.py firefly-scheduler.csv firefly-camera.csv
python3 -B research/scheduler/test.py
```

The analyzer counts mismatches across adjacent frames and checks whether
the other clock continued while the game clock stopped. It compares the
prepared main camera's position, right vector, zoom and aspect on those
frames. This probe runs separately from the mod and never enables paired
clock updates.
