# Part I render scheduling

This is a static trace of the retail Part I executable used for the
[camera study](native-stereo.md). All addresses are hexadecimal RVAs. The
research question is whether a second eye can consume the same world
update through the engine's existing job scheduler.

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

This points to a possible paired update using two complete outer iterations.
The second would need a native pause of the game clock while preserving
the scheduler's ordinary increment and binding. The clock update at
`200d410` has a pause count, but its observed direct caller at `1f9f171`
passes the root clock at context offset `60`. Its use on the game clock is
unverified. A pause may still allow camera movement, input, effects, script
updates or other changes. No clock manipulation is enabled by the mods.

## Capture the scheduler counters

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
frames. These checks cannot establish that the entire scene stayed still.
Verify world transforms, animation and temporal histories separately before
attempting a pair of independent renders.
