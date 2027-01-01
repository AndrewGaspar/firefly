# Part I native options research

The private lab uses Steam x64 `tlou-i.exe` 1.1.5.0. The tables map
native serialization keys to their consumers. See [settings](settings.md)
for actual Quiver controls. The camera and audio sections identify hooks
in use. The input, gameplay, HUD and accessibility findings are static
research only.

## Reading the evidence

All addresses and offsets are hexadecimal. Bare addresses are RVAs in this
executable only (PE timestamp `685bebe1`, image size `8451000`). Resolve
against the loaded module. `P` is the object pointer at RVA `6433100`,
loaded at `12d10d0`. Service lookup `3de58c` returns the pointer in slot
`ECX` of this table. Slot zero is `P`. An offset such as `P+4108` is
relative to the current object, which may change during loading.

The following routines provide independent checks on field names and types.

| Routine | Distinct hyphenated keys | How to follow one setting |
| --- | ---: | --- |
| `12d10bc` | 172 | Name in RDX to `694690`, then float in XMM1 to `6944f0` or integer in EDX to `6945b0` |
| `1e33a84` | 171 | Name in RCX to `3d1d80`, append via `1e662ac`, then emit value |
| `1e3af58` | 187 | Read with fallback via `130fc68` for floats or `127f590` for integers, then follow the store |

Counting unique literal names matching `^[a-z0-9_-]+$` containing a hyphen
referenced by LEA in each function gives 166 names common to all three.
This includes legacy and hardware state. Menu availability and live
behavior need separate checks for each key. Audio levels have a
separate path. A packed copy routine at `1e38c94` checks for `23c` bytes
of capacity. Calling a bulk reader could reset unrelated preferences,
and editing the packed copy has no demonstrated live effect.

## Camera

| Native key | Storage | Evidence and proposed scope |
| --- | --- | --- |
| `camera-shake-strength` | float `4511498` | Export read `12d2102`, stores `1e3ce52` and `23f5399`. Call at `6acac3` enters `6ace70`, which reads strength at `6ace7c` and multiplies a context-dependent term by it at `6acebf`. |
| `camera-fov` | float `35635c4` | Export read `12d2164`, store `1e3b4cd`. Getter `6c1ef0` returns a positive value at `this+758` if present. Otherwise it multiplies the float at `this+5b8` by `camera-fov`. Getter `1680078` always does the multiplication. |
| `camera-distance` | float `35635c8` | Export read `12d2183`, store `1e3b51d`. Consumers divide at `6c13f5` and multiply at `6c15c9` and `6c1d07`. A zero value is unsafe. No single effective getter identified. |
| `camera-assist` | int32 `4511340` | Tests at `16b3b54` and `16b3b61` interact with navigation assistance. Bit zero is tested at `16b5ca4` and the game writes 3 at `16af198`. Preserve flag combinations. |

[The camera hooks](../src/comfort.cpp) scale the original shake return
value and the results of both FOV getters. The conditional getter keeps
the game's explicit override. The hooks leave preference storage alone.

In a 3840×2160 DLAA preset M Hometown test, changing
`comfort.camera_shake` from 1 to 0 and back to 1 changed the effective
shake from 1 to 0 and back. At the same time, setting `comfort.fov_scale`
to 1.15 widened the bedroom view and changed the reported FOV from 82.5
to 94.875. Returning the factor to 1 restored 82.5 and the original
framing. The hook observed both changes on the next camera update.
Further testing should cover culling, aiming, photo mode and cutscenes.

## Input and controls

Paired X and Y entries below list the two axes in order. Integer fields
occupy four bytes unless indicated.

| Native key or pair | Storage |
| --- | --- |
| `aim-sensitivity-x`, `aim-sensitivity-y` | floats `5e8b558`, `5e8b55c` |
| `aim-assist-scale`, `aim-accel-scale` | floats `5e8b568`, `5e8b570` |
| `follow-sensitivity-x`, `follow-sensitivity-y` | floats `4511414`, `4511418` |
| `gyro-aiming-sensitivity-x`, `gyro-aiming-sensitivity-y` | floats `5e8b594`, `5e8b598` |
| `aim-flip-x`, `aim-flip-y` | `P+45cc`, `P+45d4` |
| `camera-flip-x`, `camera-flip-y` | `P+40ac`, `P+40b4` |
| `flip-mouse-camera-x`, `flip-mouse-camera-y` | `P+40bc`, `P+40c4` |
| `flip-mouse-targeting-x`, `flip-mouse-targeting-y` | `P+40cc`, `P+40d4` |
| `mouse-smoothing` | float `P+40dc` via getter `10c2dc0` |
| `button-mashes-are-holds`, `melee-auto-combos`, `aiming-toggle` | `P+4100`, `P+4104`, `P+4108` |
| `listen-mode-toggle`, `sprinting-toggle` | `P+4744`, `P+4848` |

Camera axis readers `6b3c70` and `6b3cc0` take a selector in EDX and
negate the X or Y float if the corresponding field at `P+offset+4×selector`
is nonzero. Other indexed reads occur at `1681661` and `1681681`.
Aim inversion has its own reads at `16b47dc`, `16b4807`, `16cf1a2` and
`16cf1ad`. Follow sensitivity multiplies at `16c26c3`, `16c26d3`,
`6b9b27` and `6b9c37`.

Trace selector values and device changes before filtering the output sign
or scaling any delta. Test stick, gyro and mouse separately in menus,
free look and aim. Avoid changing hold/toggle behavior with an active
press. These fields do not establish a keyboard binding map.

## Accessibility, HUD and gameplay

| Native key or group | Storage | Evidence and constraints |
| --- | --- | --- |
| `auto-collect` | byte `48b3538` | Boolean store `1e3ca79`, branch `180879e` |
| `auto-traversal` | int32 `36232f8` | Store `1e3c9e3`, check `1ab9c3f` |
| `navigation-assistance` | int32 `3623304` | Store `1e3ca2a`, camera dependency `16b3b61` |
| `weapon-sway` | int32 `3623364` | Store `1e3cd74`, check `16c715c` |
| `enhanced-listen-mode`, range, time | `P+3f4c`, floats `362330c`, `3623310` | Range and time exported separately at `12d10d7` and `12d10f6` |
| `high-contrast-display`, `high-contrast-display-toggled-on`, `high-contrast-ui` | `P+484c`, `P+4850`, `P+486c` | Distinct preference, toggle and UI fields |
| `screen-magnifier`, `screen-magnifier-toggle` | `P+4164`, `P+4168` | Keep separate |
| `health-bar-visible`, `reticles-setting`, `no-hud-toggle` | `P+4534`, `P+4514`, `P+4594` | Check individual HUD elements and global suppression |
| `show-subtitles` | int32 `6648a50` | Store `1e3c15e`, comparison with 2 at `1bf2eae`, per-line exceptions at `1fe93f9` and `220fa22` |
| `subtitles-size` | object at `48de430`, offset `2c` | Separate object accessed at `12d16b2` and `1e3c1ac` |
| Subtitle speaker display, background, arrow, speaker colors, color | `6648a60`, `6648a64`, `6648a68`, `6648a6c`, `6648a70` | Distinct integer fields exported at `12d16d3` through `12d1747` |
| `text-to-speech` | service pointer at `64331b0` | Getter `23e239c` needs a live service |

First trace each native menu action with a disposable save. Determine the
enum choices, dependent state and which thread applies the change. A
subtitle override must preserve forced lines. A temporary preference
cannot reverse gameplay actions already taken, such as collecting items.

## Audio

Audio object `A` comes from getter `11d28d4` at table slot 11 (decimal),
RVA `6433158`. Readiness check `22f14e8` checks the pointer and `A+80`.
Getter `22ee1ac` and setter `23012c4` use floats at `A+1c38+4×slot`.
The setter takes the object in RCX, slot in EDX and value in XMM2, checks
the slot range 0–64 (decimal), clamps to [0, 1] and updates a stamp at
`48d89e8`. A raw write would bypass this update.

The UI reader `2406940` and writer `240a43c` use selector `2407220` and
range mapper `24074b8` between 0–100 and 0–1. The TTS zero case at
`240a4ac` substitutes 5 before normalization. The following **decimal**
slots come from comparing named paths `12d367f`–`12d384d`, `1e43600` and
`1e39a1c` with the UI writes at `240a4ed`–`240a53a` and `246c9f4`–`246ca94`.

| Native key | Primary slot | Additional UI writes |
| --- | ---: | --- |
| `volume-master` | 64 | |
| `volume-sfx` | 0 | 4, 14 |
| `volume-music` | 1 | 10 |
| `volume-dialog` | 2 | 6 |
| `volume-movie` | 3 | 5 |
| `volume-accessibility-gameplay` | 7 | 9 |
| `volume-tts` | 8 | |
| `volume-chat` | 13 | |
| `volume-descriptive-audio` | 16 | |
| `volume-media-player` | 17 | |

The profile setter touches values visible to save export.
[The audio hook](../src/audio.cpp) instead scales the gain sent to
`snd_SetMasterVolume` on each mixer update. In the regular build,
`22fab90` combines the preference with the game's current multiplier.
`22fabad` stores that result in a second array at `A+1d3c+4×slot`.
The output call passes the slot in ECX and gain in XMM1. The hook acts
only on this call, leaving both arrays and all startup calls intact.

| Build | Mixer call → output setter | Other calls passed through |
| --- | --- | --- |
| Regular | `22fabc2 → ee2c80` | `22f4f3d`, `22f5594` |
| Low CPU features | `22f6a12 → ee3c40` | `22f0d89`, `22f13e0` |

Master, SFX, music, dialogue and movie factors range from 0 to 1.
The linked slots above follow their UI groups. Accessibility cues,
TTS, chat and descriptive audio have no separate override. The master
can affect the entire mix. See [Part II](options-part2.md) for differences
in linked slots and the corresponding engine calls.

The regular build's title screen produced these linear gains in the lab.
The last column follows a live reset of all five factors to 1. Master
gain can exceed 1 in the game. Only the Quiver factor is capped at 1.

| Mixer slot | Native | Factor | Sent to mixer | Reset |
| --- | ---: | ---: | ---: | ---: |
| Master | 2.23872 | 0.75 | 1.67904 | 2.23872 |
| SFX | 1 | 0.45 | 0.45 | 1 |
| Music | 0.47361 | 0.15 | 0.07104 | 0.47361 |
| Dialogue | 1 | 0.55 | 0.55 | 1 |
| Movie | 0.47361 | 0.25 | 0.11840 | 0.47361 |

The log records gain parameters only. This verifies the values passed
to the engine, without recording sound or measuring speaker output.

## Acceptance criteria for a live override

1. Match the exact executable and verify each candidate routine. On a
   mismatch, leave that option unavailable. Count calls before changing
   any result.
2. Use the [private lab workflow](firefly.md). Record the native menu
   value, observed effective value and a repeatable scene. Test one
   option at a time, including its dependencies.
3. Apply changes on the consumer's thread. Keep Quiver's default as
   pass-through. Toggle twice, edit the native setting and disable the
   override. Confirm the game follows the latest native preference.
4. Check chapter reload, normal save and relaunch for unwanted persistence
   using only the disposable fixture. Publish a control after verifying
   both its visible or audible effect and recovery.
