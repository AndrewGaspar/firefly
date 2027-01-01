# Head tracking for Firefly and Jackson

**Research only.** The [offline prototype](../research/head-tracking/window.h)
takes synthetic eye positions. Neither released mod reads a tracker or
offers the controls described here. The first target is the stationary
Odyssey 3D G90XF on DP-1 at 3840×2160, 164.97 Hz, with SR stereo view
scale 0.5. The separate G9 G93SC is on HDMI. Use the width of the image
on the physical 3D panel for calibration even when the packed image
allocates half the horizontal pixels to each eye.

Leaning right should reveal the scene to the right
of a near obstruction while the screen frame stays still. The game retains
control of aim, movement, camera rotation and cutscenes.

## What Pharos established

Reference points in the Origins mod in the `ac-dlss` repository are
`docs/HEAD_WINDOW.md`, `docs/OPENXR.md`, `src/head/{window.h,camera.cpp,viewer.cpp}`
and `src/xr/{eye_page.h,eye_source.cpp}`. The findings below are from
Origins. Their applicability to either Last of Us game needs a lab check.

* `3461954`, `9ea6be1`, `efd7a17`, `21df828` and `f40430f` document the display
  reader, stale writers and unreliable measured distance between eyes. A pair
  only 5 mm apart can still have a useful midpoint. A single repeated point
  can be a placeholder from a sleeping display. Pharos keeps the midpoint
  responsive and limits the rate of change of plausible eye distances.
* `c84573b` and `a8a8976` corrected culling, tiled lighting and temporal
  reprojection for displaced frusta. Light edges, fog, repeating cloud
  bands and missing geometry were visible with just a camera correction.
  A later fault in lighting constants involved transient buffer ownership.
  Keep the existing engine frame identities and immutable snapshots here.
* `b780d62`, `2925627`, `8f0e1b6` and `47f350f` cover aiming, recentring,
  focus and HUD. A seated viewer off centre could lose the reticle.
  Moving the camera backwards could throw a face out of focus. Flat text
  needs a stable screen position and world markers need the drawn view.
  Leaning through nearby walls remained possible.
* `0c30fdf` made frame generation with the window a separate experiment.
  Generated marker text is a particular regression risk. A correct
  real stereo pair does not establish correct interpolation.

The panel path does not need a runtime session. Pharos also supports a
headset through a separate OpenXR session and a virtual screen in the room.
A headset would require a D3D12/runtime handoff, predicted views, recentering,
swapchain synchronization and explicit session lifetime handling here.
A movable window in a headset and a game built for six-degree-of-freedom
VR are distinct targets. Neither is part of the panel prototype.

## Tracking source and controls

HypXRland's `tools/displayxr/eyes/EyePage.h` on its `displayxr-eyes-fix`
branch agrees with the Pharos reader. The existing `hypxr-eyes` service
publishes two positions in metres from the display centre. Positive X
points right, Y up and Z toward the viewer. This supplies head translation
through the midpoint. It does not require directing the camera with gaze.

A future reader can map `$XDG_RUNTIME_DIR/hypxr-eyes` read-only through
Wine's Unix path support. Isolated lab runs should use a synthetic page at
`/lab/hypxr-eyes` only. The game should never start a camera or tracker.
Open and retry away from render callbacks. Publish a bounded snapshot,
without persisting the sample stream or source strings.

* Version 1 is 112 bytes. Check magic `0x53455948`, version, size and a
  stable even sequence across the copy with acquire ordering. A busy
  page must not stall the renderer. Check both eye coordinates for finite,
  plausible values. Bit 0 of flags means a viewer is currently tracked.
* Measure sequence progress with a local monotonic timer. The page's
  `target_ns` uses Linux `CLOCK_MONOTONIC` and can already be predicted.
  Do not subtract a raw Windows performance counter or predict twice.
  Verify a fresh sequence change on attachment before accepting a
  potentially abandoned page.
* A live writer reporting tracking loss holds the last pose. A sequence
  stalled for 0.5 s counts as missing. With no new sample for 3 s, ease
  back to the nominal viewer over 0.4 s. Ease into reacquisition too.
  A missing tracker should leave ordinary independent stereo usable.

Proposed Quiver controls would be shared across both games and sampled
once per real pair. The names follow Pharos where applicable.

| Control | Intended behavior |
| --- | --- |
| `head.mode` | Off by default. Start with miniature, preserving the game's framing at the nominal seat. |
| `head.viewer` | `eyes` for the display, `fixed` for calibration and lab tests. Report tracked, held, centred or unavailable. |
| `head.screen_width`, `head.distance` | Physical image width and nominal viewing distance in millimetres. Account for letterboxing and the active monitor. |
| `head.motion`, `head.reach` | Gain and maximum movement in millimetres after gain. Ease near the limit. |
| `head.aim` | Hold fades horizontal and vertical movement out over 0.3 s during aiming. Move permits it. Preserve distance in both cases. |
| `head.recentre` | Here takes at least ten fresh measurements over 0.5 s of uninterrupted tracking, with a 5 s timeout. Middle restores the panel centre. |
| `stereo.separation`, `stereo.convergence` | Keep the existing stereo strength and glass distance. Avoid two controls for each quantity. |

The prototype uses a 597 mm picture, 600 mm distance, 0.25 gain and 40 mm
reach as test inputs. They are not a measured calibration. The conservative
gain and reach limit intrusion into close third-person geometry. At this
width, full strength from a 63 mm eye distance would give about 0.106
separation. Even Pharos's 0.38 depth factor would give 0.040, substantially
above the current 0.006. Keeping separation independent of tracker IPD
also avoids depth fluctuations. Life-size mode would require reliable
world units, a reference field of view and zoom calibration in each game.

## Camera integration plan

Both games already render separate views from one simulation state.
See [the engine map](native-stereo.md) and [shared lens math](../src/eye_camera.h).
At `eyes::setCamera` for slot 0, preserve the original unshifted camera for
cut detection. Apply `pairJitter` before adding any head offsets. Sample
the viewer once on the left and retain both resulting transforms with the
pair ID and frame numbers. Never poll again on the right, in a Streamline
callback, at Present or while generating frames. Reject a mismatched
partner. Keep gameplay's source camera unchanged and verify that consumers
of the published render camera do not feed aiming or interaction rays.

For a centred perspective lens, let `px = projection[0] < 0`,
`py = projection[5] > 0`, `C` be the existing convergence and `s` the
signed stereo shift, negative on the left. `W` is the active physical
picture width, `D` the calibrated viewing distance and `(x,y,z)` the
limited movement from that seat, all in metres. Assume square pixels
and matching game and display aspect. The candidate transform is

```text
k = 1 + z / D
sx = 2*x/W + s
sy = (2*y/W) * py/(-px)
local displacement = (C*sx/px, C*sy/py, -C*z/D)
projection scales = (px*k, py*k)
new convergence = C*k
```

Displacement is along the camera's `axisX`, `up` and `axisZ` respectively.
The signed horizontal scale explains the negative translation for a
rightward lean. At depth `C`, each point stays at the same screen
coordinate. Away from that plane the viewpoint changes. The tests assume
the forward and vertical conventions of the native pinhole projection.
Confirm each sign with fixed-offset lab captures before using a tracker.

The following work still requires engine integration.

1. Use a private camera copy and its own reference position. Apply the
   scale and offsets through the native lens vector at `+380` before
   rebuilding. Validate X and Y after preparation and constant setup,
   including the alternate projection that can be rebuilt with an
   identity lens. Match all world and camera-relative transforms and
   culling planes. Preserve separate TAA jitter and unjittered offsets.
2. Keep previous transforms per eye. Recentring, cuts, mode changes and
   missing pairs must reset both histories. Continuous head movement
   must preserve them. Keep the original engine pose and tracked centre
   separately for debugging. Extend the trace and jitter checkers to
   subtract common X **and** Y shifts before testing symmetry and jitter.
3. Carry the actual projection, inverse, field of view and previous
   transform through both Streamline versions and both DLSS-G features.
   Validate motion on stationary world geometry while the viewer moves.
   Keep screen UI on the glass and test world markers at their target
   depths. Find a reliable aiming signal in each game. The prototype
   receives this signal explicitly.
4. Preserve the existing mono, depth-reprojection and unsupported-build
   paths. Skip unverified cameras, video and flat UI. Check close-up
   focus and near-wall clipping before increasing the movement range.

## Offline checks and future lab gates

Run from the repository root. The optional trace prints synthetic
projections only. No runtime, game, sensor or external files are used.

```sh
mkdir -p build/head
c++ -std=c++20 -O2 -Wall -Wextra -Werror research/head-tracking/check.cpp -o build/head/check
build/head/check
build/head/check --trace
```

The [checker](../research/head-tracking/check.cpp) uses representative
Hometown, close-up and Patrol projection scales. It covers the unchanged
centred baseline, glass-plane invariance, disparity and vertical alignment,
jitter separation, an input change between eyes, stalled and restarted
tracking, a collapsed IPD, recentering, aim transitions and reset signals.
The prototype takes already consistent synthetic samples and does not
exercise page mapping, engine writes or actual tracker latency.

Future validation should begin with a synthetic fixed viewer in isolated
lab runs. Compare off versus centred, then left/right, up/down and near/far
with a stationary scene. Repeat with continuous motion, aim, shoulder swap,
menus, loading, cuts, focus changes and narrow doorways. Check inter-eye
clock agreement, held pose, jitter, actual rasterized motion and marker
alignment. Exercise lost tracking, dead writer, wrong page version, resize
and live settings. Check DLAA first, then generation at 2× and 3× with
marked real and generated frames. A physical G90XF test still needs alignment,
comfort and motion-to-display latency checks. Higher generated frame rates
do not increase the number of independently sampled head poses.
