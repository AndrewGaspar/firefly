# Right-eye detail in 0.8.2

In [0.8.1](motion-checks.md#jackson--the-flooded-city), motion
correction improved moving characters but left the floor of the
motorboat visibly softer in the right eye. This affected rendered
frames even with frame generation and neural rendering off.

## Tracing the difference

Restart The Flooded City. Use independent cameras, 3840×2160 SDR
half side by side, Quality K, separation 0.006 and convergence 3.
Observe the boat at rest, while accelerating and while cruising.
Use the stationary scenery as a control.

An instrumented build sampled the input to DLSS Super Resolution
at 2560×1440 and the output at 3840×2160 before packing. We checked
the motion and depth bindings during evaluation, then verified that
the original motion input was restored. Each acceleration pass used
three pairs of consecutive simulation steps, about 0.8 seconds apart.
The views in the two runs differed by up to 5.4 cm and 0.4°.

For each surface we compared corresponding textured patches in both
eyes. Fine detail here means the mean absolute difference between
square-root luminance and its 3×3 box average. Ratios divide right
by left within each stage. The images have different sizes before
and after reconstruction. These measurements are separate from the
edge contrast of the final half side-by-side image.

| During acceleration | Floor before SR | Floor after SR | Hull after SR | Clothing after SR | Wall after SR |
| --- | ---: | ---: | ---: | ---: | ---: |
| Single-pair correction | 1.00 | 0.65 | 0.74 | 0.70 | 1.00 |
| Using previous depth | 0.99 | 0.96 | 0.96 | 0.96 | 1.00 |

The floor comparison used 637 matched patches in the first pass and
631 in the second. Mean absolute high-frequency response on the right
rose from 0.0048 to 0.0066. The left measured 0.0073 and 0.0069.
The horizontal difference between the corrected right and matched left
motion on this surface went from +0.088 to −0.007 render pixels.
[Previous depth](native-stereo.md#previous-depth-in-super-resolution-and-dlaa)
accounts for the changing distance between the moving object and the
camera when both prior views show the surface.

At cruising speed, post-SR floor detail rose from 0.66 to 0.95.
The wall measured 1.00 in both passes. The horizontal motion
difference fell from +0.102 to −0.002 pixels.

## Checking the packed output

We recorded 16 consecutive presentations during a separate moving pass
with generation and neural rendering off. The following ratios use
[the final image measurement](motion-checks.md#how-to-repeat-the-checks)
at 1920×1080 per eye. The camera and boat poses were similar. The
water and nearby scenery moved between runs.

| Pass | Floor | Hull | Clothing | Wall |
| --- | ---: | ---: | ---: | ---: |
| Single-pair correction | 0.74 | 0.77 | 0.74 | 1.01 |
| Using previous depth | 0.95 | 0.98 | 0.94 | 1.00 |

The left floor crop stayed within 1% of the earlier response.
The right rose from 7.45 to 9.46. At idle, fine texture on the jacket
remained softer in the right image.

## Small movements at idle

An idle boat still moves with the water. In the first test the
camera transform differed from the native motion by about 0.16 render
pixels even on the wall. That exceeded the 0.03-pixel tolerance for
[small corrections](native-stereo.md#small-movements). Reconstructing
the transform from the two camera poses brought the median discrepancy
in the first sample group down to about 0.001 pixels.

We measured four idle windows with six simulation steps each, using
the same post-SR measurement as in the acceleration test. The wave
phases differed, so the window averages describe the observed range
of behavior. They do not isolate the effect of every setting.

| Idle test | Floor | Hull | Clothing | Wall |
| --- | ---: | ---: | ---: | ---: |
| Supplied camera transform | 0.84 | 0.91 | 0.64 | 1.01 |
| Reconstructed camera transform | 0.89 | 0.94 | 0.87 | 1.00 |

The slow-motion path corrected 214,651 of 495,096 interior floor
samples, with no changes to 32,340 wall samples in these windows.
Fine detail can still look softer at very low speeds. Lowering the
threshold further risks treating camera noise as object motion.

## Release package checks

With the private Jackson package, turn on DLSS 5 Subtle B at full
blend and 4× generation. Repeat the moving boat pass. For the floor
and wall we used the same fixed crops and 16 consecutive half
side-by-side presentations in each build. The two takes had similar
motion, with a small change in camera position.

| Build | Floor, rendered | Floor, generated | Wall, rendered | Wall, generated |
| --- | ---: | ---: | ---: | ---: |
| 0.8.1 | 0.74 | 0.77 | 1.00 | 1.00 |
| 0.8.2 | 0.96 | 0.97 | 1.00 | 1.00 |

All five contributing pairs in the new capture used prior depth.
With neural rendering and generation off, all 16 rendered pairs
also used prior depth and the floor measured 0.95. It remained a
little softer in a separate idle view (0.89).

### Houses

Use the same [encounter and route](motion-checks.md#jackson--hillcrest)
for a nine-second approach and a separate close-range fight. Enemy
reactions and poses differed across replays. The arm stayed visible
at both multipliers. On one fast 4× motion the backpack retained less
texture on generated frames (0.84) than rendered frames (0.98).

| Generation | Real pairs checked | Rendered pairs/s | Vulkan presentations/s | 99th percentile | Longest interval |
| --- | ---: | ---: | ---: | ---: | ---: |
| 4× | 247 | 27.50 | 110.07 | 14.72 ms | 24.06 ms |
| 3× | 258 | 28.61 | 85.84 | 17.56 ms | 23.48 ms |

Both timed approaches used previous depth on every rendered pair.
The separate 3× fight changed the near plane rapidly, from about
0.10 to 0.23. Reconstruction kept the single-pair correction
while the lens changed and resumed using previous depth afterward.
The Vulkan trace still shows uneven submission times. In the 4×
approach 96 intervals were shorter than half the mean and two
exceeded twice the mean. At 3× the counts were 16 and one.

### Pittsburgh

We repeated four vaults and two combat sequences in Underpass with
the private Firefly package at Balanced M, 4× and DLSS 5 Subtle B.
The closest sleeve comparison with the original 0.8.0 run had left
image displacements of (−24, −15) and (−25, −16) pixels in 35.85 and
37.71 ms respectively. These intervals cover a faster part of the
vault than the [0.8.1 comparison](motion-checks.md#firefly--pittsburgh).

| Build | First rendered | Generated 1 | Generated 2 | Generated 3 | Next rendered |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0.8.0 | 0.90 | 0.59 | 0.61 | 0.61 | 0.93 |
| 0.8.2 | 0.92 | 0.90 | 0.89 | 0.93 | 0.99 |

Over the full new burst the sleeve measured 0.87 on generated frames
and 0.92 on rendered frames. In the grapple the action prompt stayed
within half a pixel between the two views. In a different vault
against a bright window we saw flecks around the top of Joel’s hair
in the right eye. They recurred on the last generated frame before
the next rendered pair.

A separate 20-second combat sample averaged 113.3 presentations per
second, compared with 113.9 on 0.8.1. The 99th percentile was 10.97 ms
and the longest interval was 12.28 ms.
One separate gameplay interval reached 149 ms shortly after a vault
capture and was followed by a history reset. Its cause is unknown.

### Hometown

Use the standard Firefly package at DLAA K and 4× with neural rendering
off. Both eyes showed Sarah’s bedroom and bathroom reflections. The
lamp stayed on in the first three bathroom views. At another position,
the lamp was on in a burst just after Sarah stopped moving and off in
a burst about 11 seconds later. The light returned with movement. The
[unmodified game](render-scheduling.md#script-requests-on-held-frames)
has also exhibited the idle blackout under Proton.

The newspaper was partly in shadow in both eyes. We switched to mono
and back to independent cameras while holding it, then picked it up
again with the lamp on. The shadow persisted in each view. Across a
16-frame stereo burst the newspaper crop had a right-to-left detail
ratio of 0.97 on rendered and 0.98 on generated frames. The lighting
and angle differed from the earlier run, so these figures describe
eye agreement in this view only.
