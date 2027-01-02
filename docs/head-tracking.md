# Odyssey 3D head tracking

Firefly and Jackson 0.9.0 support the **Miniature world** view from Pharos.
Sit in your usual position and press **F8** once the game shows **Tracking
eyes**. Keep still for about half a second. Lean a little to look around a
doorframe. A nearby object should move against the background while the
picture stays fixed at the convergence plane. Looking to the side with your
eyes alone does not steer the camera.

## Start playing

1. Use a [stereo profile](install.md) for the game and select **Independent
   cameras**. Fill the 3840×2160 Odyssey panel. Keep the normal half
   side-by-side packing and a nonzero eye separation.
2. In Quiver **Play on**, choose the Odyssey's **XR** entry with display eye
   tracking. This selects Miniature world for the session. You can also
   keep the monitor's **3D** entry and select **Options → Window view →
   Miniature world** for this display. Ordinary installs default to Off.
3. Check **Window view follows**. With the [publisher](#odyssey-publisher)
   active, look for **Tracking eyes**. Press **F8** with the game focused,
   or select **Middle of the window view → Where I sit now** in Quiver.
   If tracking is lost, wait for the viewer to return and try again.
4. To compare during play, select **Window view → Off**. This keeps
   independent stereo enabled. **In front of the display** clears the
   saved seat. The recenter menu returns to **Leave it as it is**.

These settings work with the regular, MFG and private DLSS 5 builds.
A separate OpenXR headset session is outside the scope of this panel mode.

## Live controls

| Quiver option | Default | Effect |
| --- | --- | --- |
| Head movement | 1× | Reduce this if small movements feel exaggerated. |
| Movement limit | 200 mm | Each axis eases toward the limit after half that travel. Reduce it if you can lean through close scenery. |
| While aiming | Hold still | Fade horizontal and vertical lean out over 0.3 seconds while holding right mouse or XInput left trigger. Forward and backward movement remains active. Keep moving leaves all three axes active. |
| Picture width | 597 mm | The full width of the visible image on the panel, before accounting for half-SBS packing. |
| Viewing distance | 600 mm | The nominal distance to the screen before calibration. |
| Your place | 0,0,0 | Saved seat in whole millimetres, right, up and distance from the screen. All zeros use the nominal seat. |

Aim hold follows the default physical inputs. Toggle aim, remapped bindings
and controllers that bypass XInput can behave differently. Use **Keep
moving** if you prefer manual control. The stereo separation and convergence
remain the profile's own values. The measured distance between the eyes
never changes stereo strength.

To save the setting for a particular display from the CLI, substitute the
display profile name from `quiver displays list` and the game's profile name.

```sh
quiver mods steam:1888930 options set firefly head.mode=miniature --profile "Firefly Stereo" --display "Samsung Odyssey G90XF · 3D"
quiver mods steam:2531310 options set jackson head.mode=miniature --profile "Jackson Stereo" --display "Samsung Odyssey G90XF · 3D"
```

When checking a saved setting from a different display, Quiver can still
show the factory default at the top level. Use `quiver displays show` with
the chosen display profile name to check its own values for the game.

## Odyssey publisher

The mods use the same local `hypxr-eyes` v1 page as Pharos. An existing
publisher is sufficient. If you run it manually, use `hypxr-eyes --source leia`
with a working LeiaSR service and the panel's USB connection. The default
simulated viewer cannot follow you.

For automatic startup, this repository includes an optional **per-user**
systemd watcher. Run the installer once on the desktop account with Python 3
and an existing LeiaSR-capable build of HypXRland's `hypxr-eyes`.

```sh
tools/odyssey/install /absolute/path/to/hypxr-eyes
systemctl --user status firefly-tracking.path
```

Steam Linux Runtime can hide the desktop runtime directory. Give only
the selected stereo profiles access to the request folder and the read-only
eye page. The installer creates an empty private page at login if one
does not exist, so Steam can bind it before the publisher starts. The
following examples assume no existing extra paths in either variable.
If you already use these variables, append the new entries with a colon.

```sh
quiver profiles steam:1888930 set "Firefly Stereo" "env.PRESSURE_VESSEL_FILESYSTEMS_RW=$XDG_RUNTIME_DIR/firefly-tracking" "env.PRESSURE_VESSEL_FILESYSTEMS_RO=$XDG_RUNTIME_DIR/hypxr-eyes"
quiver profiles steam:2531310 set "Jackson Stereo" "env.PRESSURE_VESSEL_FILESYSTEMS_RW=$XDG_RUNTIME_DIR/firefly-tracking" "env.PRESSURE_VESSEL_FILESYSTEMS_RO=$XDG_RUNTIME_DIR/hypxr-eyes"
```

Only the path watcher stays active. In tracked gameplay the mod creates
an empty request in a private runtime directory every two seconds. The
helper starts the publisher if the page is free and stops its own process
about seven seconds after requests cease. A busy publisher keeps its own
lifetime. The mod never starts a camera process directly. The watcher
discards the publisher's text output, which can include coordinates. The
mods save a rounded seat only after a recenter command. To uninstall the
watcher, remove those two paths from the relevant profiles, then run
`tools/odyssey/install --uninstall`.

If the picture stays still, check the display is awake, the USB connection,
`leiasr.service` and `systemctl --user status firefly-tracking.service`
while playing. Check that another publisher is not feeding a fixed viewer.
The reader waits for an advancing sequence before accepting a position.
If updates stop, it holds the last view and eases back to centre after three
seconds. Fresh tracking eases in over 0.4 seconds. A live source reporting
loss with an advancing sequence holds the last pose. Stereo remains usable.

## Camera and motion history

The [reader](../src/head.cpp) maps `$XDG_RUNTIME_DIR/hypxr-eyes` read-only.
The [tracker](../src/head_tracker.h) uses the midpoint of the eye pair.
It ignores inconsistent writes and coincident placeholder eyes and uses
elapsed time on the game side to detect stale data. The LeiaSR publisher
already predicts the viewing position. No additional prediction is applied.

The [camera integration](../src/eye_camera.h) takes one sample at left-eye
setup and retains the same shift, scale and reset state for both cameras.
The original game pose drives cut detection. For projection scales
`px < 0`, `py > 0`, signed stereo offset `s`, convergence `C`, picture
width `W`, seat distance `D` and bounded motion `(x,y,z)` in metres, the
ordinary perspective transform before safety clamps is

```text
k = 1 + z / D
sx = 2*x/W + s
sy = (2*y/W) * py/(-px)
local displacement = (C*sx/px, C*sy/py, -C*z/D)
projection scales = (px*k, py*k)
new convergence = C*k
```

The engine rebuilds the view at the shifted origin. World-space text uses
the matching unjittered lens. The temporal paths subtract the shared
horizontal and vertical shift when identifying eyes, preserve each eye's
previous transform, and use current and previous magnification for motion
repair. Streamline receives an updated field of view when its scalar still
describes the original lens. Generated frames interpolate complete pairs.
The tracking sample rate is limited by the rendered pair rate.

## Verification

Run `tests/stereo`, `tests/head-wine` and `python3 -B tests/test_odyssey.py`
from the repository root. The Wine test uses a temporary prefix and a
synthetic page. Quiver labs read only `/lab/hypxr-eyes` or, with
`QUIVER_HEAD_RUN_PAGE=1`, the current lab run's own page. They never request
the desktop publisher. [Trace checks](../tests/head_trace.py) compare
per-eye geometry and history. [Image checks](../tests/head_views.py)
measure parallax independently in each half of a packed capture.

The original [offline prototype](../research/head-tracking/window.h) and
the Origins mod's `docs/HEAD_WINDOW.md` and `docs/OPENXR.md` in `ac-dlss`
explain the design. The live tests below use simulated viewer movement.
They cannot establish physical alignment, comfort or end-to-end latency.

### Gameplay checks on 0.9.0

We tested 4K half-SBS at 165 Hz in disposable Quiver instances on an RTX
5090. The tracker supplied known positions, including 40 mm sideways,
20 mm vertically, 50 mm toward and away from the panel, and combined
80/40 mm offsets. Positions and eye identity were checked on consecutive
rendered pairs, separately from the generated displays.

* **Hometown, Part I.** The DLAA K 4× test covered 1,587 pairs and 3,174
  matching eye markers with no history resets. The bedroom mirror changed
  with the viewpoint. Matching the radial movement of 408 image features
  recovered both 50 mm depth changes within 0.7 mm per eye. The view held
  when the signal stopped, returned to centre by 3.47 seconds, and resumed
  smoothly when the signal returned.
* **Pittsburgh, Part I.** With the right mouse button held, horizontal and
  vertical motion faded to zero for 167 consecutive pairs. The forward
  scale stayed at 1.0833. With Keep moving selected the same input preserved
  all three offsets through the weapon zoom. The ring stayed centred in
  both eyes. The reticle's location alone cannot establish where every
  weapon will hit with lateral movement enabled.
* **Houses, Part II.** DLSS Quality K, Subtle B and 4× generation covered
  1,513 pairs with all 3,026 eye markers present and no history resets.
  In the packed 4K images, a distant house shifted 57–59 pixels horizontally
  and 26–28 vertically with the respective test offsets. The HUD remained
  fixed. The view returned to within one pixel of neutral. Both aiming
  settings and both forms of recentering worked.

These runs identified a stale field-of-view scalar in Streamline on the
first Part I test build. The corrected Part II build agreed with its
projection to within 0.000008 radians on all 584 zoomed views in the test.
A repeat of the Part I mirror scene on the final DLSS Quality K, Subtle B,
4× package covered 1,568 consecutive pairs without a history reset.
The field of view changed from 1.4399 radians at neutral to 1.52655 and
1.36103 at the two test distances. All 518 zoomed views agreed with their
projections within 0.00001 radians.
During a separate 20-second movement test with the same settings, the
RTX 5090 presented 126.8 frames per second including generation. The 99th
percentile display interval was 9.6 ms. At the largest sideways offset the
camera could see a close edge of the room in both eyes. Reduce **Movement
limit** if this happens during normal play.

In **The Flooded City**, the final Part II DLAA K 3× build passed 1,468
tracked pairs with no history resets. During 9.67 seconds of head motion
and motorboat travel, we measured 402 rendered pairs and 804 generated
frames, or 41.5 pairs and 124.4 displayed frames per second. All 16
consecutive 4K display captures passed the stereo motion checks. Over the
longer segment, eight presentation intervals exceeded twice the average.
The longest was 24.8 ms. No rendered-pair interval exceeded twice its mean.
These measurements include lab tracing and capture overhead.

### Steam startup

The desktop test used GE-Proton 11-19 in Steam Linux Runtime 4 and Sniper.
With the mounts above, the production reader started the installed LeiaSR
publisher, which exited after the test stopped requesting tracking. The
physical display was asleep. In a separate isolated test inside each
runtime, a synthetic publisher filled an initially empty read-only mount
from the host. Each test verified 291 consecutive nonzero samples and
returned to neutral after tracking was disabled. These tests exercised
the reader and publisher separately from the lab games.
