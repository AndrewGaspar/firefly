# Part II native options

Only the controls listed in [settings](settings.md) are intended for use in
Quiver. The locations below record how the private Steam lab builds were
identified and which settings still need a reversible implementation.
All addresses are hexadecimal RVAs in `tlou-ii.exe` unless specified.
Audio slot numbers are decimal.

## What the camera controls change

The camera hooks scale the **result** of the game's calculation. A factor
of 1 always follows the native value. They never set native preferences,
store a camera pointer between frames, or modify saves. The game can still
suppress shake and override the field of view for a particular camera.

| Build | PE timestamp / image size | Shake call → getter | Ordinary / override-aware FOV getters |
| --- | --- | --- | --- |
| Regular | `687df976 / 9a68000` | `1f2467e → 1f24990` | `7e4540 / 1fd9a40` |
| Low CPU features | `687dfaa4 / 9aa0000` | `1f4ef8e → 1f4f2a0` | `7e8810 / 2008770` |

- The regular shake getter reads the float at `8f1d4c8`, applies a transient
  factor and returns the product. Jackson attenuates that product by
  `comfort.camera_shake` from 0 to 1.
- Both FOV paths multiply `camera+1e38` by the float at `382d7b0`. One
  returns a positive value at `camera+1ff8` instead when present. Jackson
  preserves that explicit override and scales only the ordinary result by
  `comfort.fov_scale` from 0.90 to 1.15. This is a relative factor.
- [The shared code](../src/comfort.cpp) checks the build, hashes the full
  getters, verifies the direct call and validates every virtual table entry
  before replacing any. The FOV path covers twelve ordinary entries and
  one override-aware entry. The shake and FOV checks are independent.
- In Jackson lab run 9, 3840×2160 half side-by-side with DLAA and model M,
  live INI changes took shake from 1 to 0 and FOV from 73 to 83.95. Setting
  the factors back to 1 restored 1 and 73 in the camera callbacks. Depth
  continued through the change. This checks gameplay on the regular build.
  The alternate executable, individual cutscenes, aim transitions and
  photo mode still need equivalent coverage.

## How to identify preferences

The regular build's named settings writer at `39e2f0` supplies a key to
`1e45d40` and sends its value to `1e45ba0` (float) or `1e45c60` (integer).
The secondary formatter around `1212dc1` independently reads a subset of
the same locations. Neither is a place to apply overrides. Service lookup
`1270a80` indexes the pointer table at `4250bb0`. Here `P` means its
current slot zero. Never cache it across loads. Slot 11 supplies audio.

## Audio

The audio writer at `3a0a50` obtains each user gain through `1a8bcb0`
from `audio+1d8f8+4×slot`. The mix loop caches its own result in a separate
array at `audio+1d9fc` and then calls the engine's output volume setter.
That last call is the reversible place to attenuate the mixed signal.
[The audio hook](../src/audio.cpp) checks the caller so that initialization
and shutdown pass through.

| Build | Mixed gain call → setter | Other calls to leave alone |
| --- | --- | --- |
| Regular | `1a9b56c → 263bdc0` | `1a9429a`, `1a94a3b` |
| Low CPU features | `1abbe2c → 2671660` | `1ab4a1a`, `1ab51bb` |

The named writer identifies SFX slot 0, music 1, dialogue 2 and movies 3.
The dispatch tables at `1a9f758` and `1a9f71c` pair 4 with SFX, 6 with
dialogue and 5 with movies. Slot 10 has a separate source but shares the
music gain calculation. Slot 64 is the master. Accessibility cues, text
to speech, chat and descriptive audio have separate paths. Slots 14 and
15 share a different path here than in Part I. Leave them untouched.

In Jackson lab run 11, the master factor of 0.75 changed the mixer value
from 0.92257 to 0.69193. SFX, music, dialogue and movie values changed from
1 to 0.45, 0.15, 0.55 and 0.25 respectively. Returning all five controls to
1 restored the original values at the mixer. This verifies the signal
levels passed to the engine. Perceived loudness can vary by scene and device.

## Candidates that need more work

The following names and storage are static evidence. They give a way to
trace the setting to its consumer. Writing any of these fields directly
could persist the override or skip other state transitions.

| Native setting | Current storage | Observations |
| --- | --- | --- |
| `button-mashes-are-holds` | `P+4128`, int32 | Script binding at `7f970` registers reader `409260`, which sign-extends into a result slot. Check calls during a mash prompt and menu rendering before considering a context-specific result override. |
| `melee-auto-combos`, `aiming-toggle` | `P+412c`, `P+4130` | Distinguish the beginning and end of a held action before changing modes. |
| `aim-flip-x/y`, `camera-flip-x/y` | `P+466c/4674`, `P+40d4/40dc` | Input paths at `7e5896` and `7e725c` use indexed fields. Test controller switching and menu axes separately. |
| Mouse camera / targeting inversion | `P+40e4/40ec`, `P+40f4/40fc` | Separate X and Y values. Leave bindings and device selection unchanged. |
| Aim / follow sensitivities | floats `40da9b8/bc`, `8f1d444/448` | Confirm normalized ranges and whether modifiers already applied. |
| `navigation-assistance`, `camera-assist` | `41049f0`, `8f1d370` | Script getter `417e60` exposes navigation, but direct reads at `81ad6b` and `8205d0` coexist. A script-only override would be incomplete. |
| `auto-collect` | byte `41066b0` | Both `acc2d3` and `ac9274` read the flag amid interaction and gameplay conditions. Preserve those conditions, including story exclusions. |
| High contrast mode, style, active flag | `P+491c`, `P+4920`, byte `P+4924` | The preference and runtime activation have different representations. |
| `show-subtitles`, speaker display, colors | `8d5aec0`, `8d5aed0`, `8d5aedc` | `f32736` tests mode 2, then checks speaker options. Subtitle size is a separate object at `[92d8958]+2c`. |
| `camera-distance` | float `382d7b4` | Read at `1fc941a` and used as a divisor at `1fd9106`. Avoid zero. Establish collision behavior and limits first. |

For each candidate, trace a specific consumer in a disposable lab, compare
native changes and restored state, test with keyboard and controller, and
verify an ordinary relaunch keeps the game's preferences. Publish only
controls whose live effect and reversal can be demonstrated.
