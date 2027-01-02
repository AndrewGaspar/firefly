# Right-eye motion checks in 0.8.1

For the follow-up on boat texture and movement smaller than a pixel,
see [right-eye detail in 0.8.2](motion-depth.md).

In the [0.8.0 baseline](chapter-checks.md), characters sometimes lost
detail or parts of a limb in generated right-eye views. The left view,
HUD and background could look correct in the same presentation. The
boat floor also lost detail with generation off.

Both games now [correct motion on matching surfaces](native-stereo.md#right-eye-motion-correction)
before DLSS reconstruction, neural rendering and frame generation.
Independent cameras still render both images. The correction changes
the motion data used by DLSS without copying color from the other eye.

## How to repeat the checks

Use a disposable lab, the real clock, 3840×2160 SDR half side by side,
165 Hz, VSync off, independent cameras, separation 0.006 and convergence
3. The private tests used an RTX 5090 under Proton, DLSS 5 Subtle B at
full blend and mod frame generation at 4× unless otherwise specified.
Set `QUIVER_PAIR_TRACE=1` and record a 16-frame [presentation burst](stereo-test-plan.md#final-stereo-output-with-frame-generation)
around the action. Record timing separately with capture off.

* Check both cameras and per-eye histories. Confirm successful
  `DLSS motion` entries for right-eye evaluations, with skips on resets.
  Compare sparse `FG motion` and `FG repaired motion` samples for the
  same frame. At a moving object, the corrected vector should include
  object movement. Static surfaces should retain their native motion.
* Find a similar pose and speed in the left view of each replay.
  Compare both eyes at the real frames and every interpolation between
  them. For untagged builds, use consecutive presentation times to
  identify the slots in the trace. Skip ambiguous matches.
* Inspect the subject and nearby scenery separately. The detail ratios
  below divide the right crop's mean absolute luminance Laplacian by
  the left crop's after vertically averaging pairs of rows. A value
  near 1 means similar high-frequency detail. Noise, motion blur and
  differences in visibility can affect the ratio. Check the underlying
  images for ghosting and missing objects.

## Firefly · Pittsburgh

Use Balanced M. Vault the counter in Underpass and repeat with a melee
swing. Review the sleeve, backpack, shelf and ammo display. We matched
the vault using the two real left frames. The sleeve measurements
follow one complete 4× interval. The left sleeve moved four pixels
across and three up in the baseline, three across and three up in the
release build. The intervals lasted 36.53 and 37.26 ms respectively.

| Build | First real | Generated 1 | Generated 2 | Generated 3 | Next real |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0.8.0 | 0.89 | 0.60 | 0.55 | 0.63 | 0.89 |
| 0.8.1 | 0.93 | 0.95 | 0.94 | 0.95 | 0.94 |

Across the entire 16-frame capture, the sleeve ratio rose from 0.58
to 0.89 on the 12 generated frames and from 0.90 to 0.94 on the four
rendered frames. Some softness remains. The three generated frames
at the start of the new capture measured 0.79, 0.68 and 0.74.

In a separate vault, the backpack's average generated detail ratio
rose from 0.60 to 0.91. The rendered frames measured 0.93. The melee
replays differed enough in pose to preclude a direct comparison.
Across three vaults and two strikes, all 80 presentations had at least
289 reciprocal patch matches. The 95th percentile of absolute vertical
disparity stayed within one pixel in every presentation. Both cameras
advanced together and every captured pair used the corrected guide.

During 20 seconds of combat without image capture, 4× generation
averaged 113.9 Vulkan presentations per second. The 99th-percentile
interval was 10.82 ms and the longest was 12.71 ms. Switching generation
off and back on during play restored the 4× cadence.

Switching from M to K caused a 9.7-second gap while the game recreated
the DLSS feature. The queued change to Quality applied when rendering
resumed. On Quality K the first uninterrupted 25 seconds covered 718
rendered pairs, 28.6 rendered pairs and 114.6 presentations per second.
The 99th-percentile interval was 10.98 ms. The rest of the minute
included a transition and pause and is excluded from those figures.

## Firefly · Hometown

Use the standard build with DLAA K, 4× generation and neural rendering
off. Face the mirror beside the laundry basket in Sarah’s bedroom.
At three angles, both eyes showed Sarah in the mirror. The reflection
appeared farther away than the wall, with zero median vertical offset
between the two views. At the bathroom sink the lamp and reflected
face stayed visible for 19 seconds. On pickup both eyes showed the
lit newspaper, hands and prompts. Fine print still looked a little
softer in the right eye on both rendered and generated frames.

These observations cover specific camera positions. The [lighting
check](render-scheduling.md#script-requests-on-held-frames) also describes dimming in an unmodified
game session. The motion changes leave the game's lighting alone.

Downstairs, both cameras showed the kitchen counter, cabinets and
patio. We inspected [the phone clock](native-stereo.md#lens-calibration)
in five views. Its horizontal offset stayed within 0.20 packed pixels
of the rest of the screen. The Read and Put Back prompts stayed at
zero horizontal disparity. The approach to the phone had separate histories
and successful 4× generation on all five contributing pairs.

## Jackson · 2425 Constance

With Quality K, turn the camera behind Abby in sunlight. The right
image used to show excess high-frequency contrast in her braid. With
the correction, the real-frame detail ratio fell from 1.40 to 0.99
and the generated ratio from 1.27 to 1.00. The left braid's mean
response stayed within 0.1% of the earlier value. Correlation between
the two crops rose from 0.86 to 0.95 on real frames. The roof stayed
within 1% of equal response in both runs. The turn began from nearly
the same position, but the poses differed.

During a separate 30-second walk and pan, all 1,077 rendered pairs
had a corrected right guide, two neural evaluations and three generated
pairs. The Vulkan trace showed 143.7 presentations per second with a
99th-percentile interval of 9.23 ms. The trace measures submissions
to Vulkan. Display timing and viewing comfort need separate checks.

## Jackson · The Flooded City

Steer the boat at Quality K. Across three samples of the center floor,
the median difference between the left and right mean motion vectors
fell from 17.54 to 0.21 render pixels at 4×. All 24 other tile means
were unchanged at logged precision. The generation-off repeat showed
a similar reduction. These samples compare the original and corrected
inputs to generation or neural rendering in the same run.

Fine detail still looks softer on the right. With generation off,
the floor's detail ratio on a fixed crop fell from 0.82 to 0.74.
Some of the lost contrast was unstable. For matched 20×20 patches,
correlation of the fine texture from one right frame to the next rose
from 0.67 to 0.73, about the same as the left. Correlation between the
two eyes rose from 0.71 to 0.78. The stationary panel stayed within
1% of equal response. Turning off neural rendering at 4× left the
difference visible. DLAA with generation off reached 0.79 on a
slightly different steering pass.

## Jackson · Hillcrest

Select **Encounters → Seattle Day 2 (Ellie) → Houses**. Repeat the
tall-grass approach, a pan and a close-range fight. On the path to
the steps at 4×, the arm and rifle remained visible through the swing.
In the [original capture](chapter-checks.md#fast-arm-motion-in-houses)
parts of both disappeared from the right eye. Across 12 interpolated
frames per replay, the median number of left pixels without support
in the right view fell from 275 to 1.5 in the image check. The arm
was higher and moving more slowly in the second replay. A faster
swing with a bent elbow also kept the arm intact.

At 4× in a fight by a window, the right arm stayed visible in both
views. The torso and arm crop measured 0.98 on both real and
interpolated frames. A narrow fringe briefly appeared where the
weapon crossed the grass. At 3× on the path by the steps, both views
retained the arm. The encounters differed in distance and animation.

The trace still shows uneven pacing in this area. Two nine-second
walks gave these results. The last column counts Vulkan intervals
shorter than half the mean interval for that walk.

| Generation | Rendered pairs/s | Presentations/s | 99th percentile | Short intervals |
| --- | ---: | ---: | ---: | ---: |
| 4× | 26.76 | 107.00 | 15.28 ms | 76 |
| 3× | 28.47 | 85.41 | 16.43 ms | 5 |

In a separate 4× pan, the interval between DXGI calls stayed above
half the mean throughout. The Vulkan trace recorded 138 short
intervals, 131 between the first two interpolated frames. Try 3×
for more frequent input updates if this area feels uneven.
