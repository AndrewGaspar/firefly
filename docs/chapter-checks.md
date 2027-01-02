# Stereo gameplay beyond the opening chapters

The results below are the **0.8.0 baseline**. For the right-eye motion
changes and repeat tests, see [0.8.1 motion checks](motion-checks.md).

These spot checks used the private 0.8.0 builds from `c6491ea` on an RTX 5090
under Proton. The lab ran at 3840×2160 SDR, 165 Hz, half side by side, with
independent cameras, separation 0.006, convergence 3, and VSync off. DLSS 5
used Subtle, model B, blend 1.0. The mod supplied 4× frame generation
except in the comparison runs noted below.

The 4× pair counts cover selected uninterrupted gameplay intervals. Each real
pair passed the [camera and GPU checks](stereo-test-plan.md#time-and-history)
and the [neural and generation checks](stereo-test-plan.md#private-neural-builds).
That includes two eye histories, two successful neural evaluations and three
interpolated stereo presentations per pair. Loading and reset frames are
outside the counts. We inspected stills and short bursts separately.

## Part I · Firefly

DLSS Balanced, preset M. DLL SHA-256 prefix `0290ece339c0`.

| Section | What to repeat | Real pairs checked |
| --- | --- | ---: |
| Lakeside Resort · The Hunt | Aim, draw and release the bow, walk through snow, then restart the checkpoint | 492 aiming, 371 walking, 444 after restart |
| The Hunt revisited | Perform four more aim, draw and release cycles | 1,745 |
| The Outskirts · Downtown | Walk through rain and shallow water, turn the flashlight on and off | 3,157 |
| Pittsburgh · Underpass | Fire from cover, die, retry and aim again | 1,146 and 1,348 |
| Tommy’s Dam · Hydroelectric Dam | Walk the wooded path, pan across the valley and look down at the rapids | 4,902 |

The bow and pistol reticles stayed centered in both views. The pistol's
outer target marks followed the enemy in depth while the ammo display
stayed at screen depth. On retry, the first active pair reset both eye
histories and generation resumed on the next pair. At each death cut,
one pair had DLSS in only one eye. Generation skipped the pair. We
couldn't verify the exact image presented at that instant.

In Downtown, a dark circle appeared in the flashlight beam over the pool
by the drain. It moved with the beam in both eyes. Repeating the walk
with Firefly unloaded reproduced the circle on Proton. Switching off
the flashlight removed it in both runs.

The treeline stayed visible across the valley. A few frames of white
water looked more speckled in the right eye. The short burst showed no
consistent delay between eyes.

### Fast motion in Underpass

Repeat the Pittsburgh fight from the counter. Vault it at the start
and try a melee swing on a separate attempt. Review the sleeve and
backpack at full size, comparing each generated image with the real
pair on either side. At 4×, the right view repeatedly lost detail on
the moving character. A static wall stayed sharp. The arm remained
recognizable even when its texture smeared.

In one 16-frame vault burst, the ratio of right to left fine detail in
a fixed arm crop was 0.89–0.92 on all four real frames and 0.54–0.63
on all twelve generated frames. The wall measured 0.98–1.01.
These are ratios of mean absolute luminance Laplacians over the crops.
The [one-eye image check](stereo-test-plan.md#finding-one-eye-artifacts)
is less sensitive to blur on dark clothing than to the missing hand
in [Part II](#fast-arm-motion-in-houses).

We repeated the vault with generation off, keeping independent cameras
and Subtle B active. All 16 frames were real. The alternating smear
disappeared, but the backpack still looked slightly softer in the right
eye. Its detail ratio averaged 0.89 on real frames both with generation
off and in a similar 4× vault. The same crop in the
interpolated frames measured 0.57–0.63. The timing of the movement
varied between attempts.

### Frame pacing

These shorter windows overlap the checks above. We measured Vulkan
presentations with the [timing recorder](stereo-test-plan.md#sustained-pacing)
without taking screenshots during each window. The rates describe what
the application submitted. Monitor scan-out and input latency remain
unmeasured.

| Sample | Seconds | Real pairs/s | Presentations/s | p99 interval (ms) | Longest (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Snow walk | 13 | 28.51 | 114.04 | 10.67 | 11.08 |
| Repeated bow use | 45 | 28.43 | 113.73 | 10.70 | 11.92 |
| Rain walk | 13 | 29.02 | 116.09 | 10.33 | 13.10 |
| Combat retry | 10 | 28.79 | 115.14 | 10.79 | 12.01 |
| Dam walk | 13 | 30.76 | 123.06 | 10.39 | 11.84 |
| Dam camera movement | 30 | 30.80 | 123.19 | 10.28 | 26.94 |

Outside these windows, gaps of 65 and 68 ms between present calls
coincided with the first bow aim and draw. A 77 ms gap occurred as
the dam loaded. In each case, generation reset for one pair and
resumed immediately. The cause of the stalls remains open.

## Part II Remastered · Jackson

DLSS Quality, preset K, 2560×1440 input per eye. DLL SHA-256 prefix
`2ca530f0ab4d`. The table uses the same Vulkan timing method as Part I.
The stock overlay can count two camera renders as two base frames.
We counted one complete stereo pair per simulation update.

| Sample | Seconds | Real pairs checked | Real pairs/s | Presentations/s | p99 interval (ms) | Longest (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| The Flooded City · steer the motorboat | 12 | 438 | 36.46 | 145.84 | 8.94 | 27.71 |
| 2425 Constance · walk to a fence and pan | 30 | 1,088 | 36.25 | 145.01 | 9.05 | 10.31 |
| 2425 Constance · move and turn through 436° | 30 | 1,079 | 35.96 | 143.85 | 9.29 | 22.15 |
| Houses · crouch through grass | 9 | 233 | 25.92 | 103.75 | 15.64 | 27.34 |
| The Tunnels · aim the flashlight | 9 | 277 | 30.77 | 123.11 | 15.05 | 21.13 |
| The Tunnels · look down and move | 10 | 326 | 32.56 | 130.25 | 13.80 | 18.46 |

In 2425 Constance, the far clip plane returned from 180 in the cinematic
to 5,000 in gameplay. The street, yard and houses stayed visible during
the turn. In close crops, the braid looked grainier in the right eye.

Houses was the most demanding of these areas. During the crouch, 82 of
933 Vulkan intervals were shorter than half the mean. The mod submitted
frames more evenly at the DXGI boundary. These measurements do not show
how evenly the monitor displayed them.

Two additional samples included generation resets. A gap of about 65 ms
straddled the start of a Streets gunfight. Generation skipped one pair
and succeeded on the next 210. During a crouch in The Tunnels, three
successive intervals lasted 38, 36 and 34 ms. The game delivered both
real eyes throughout. One pair lost its three generated presentations.
The flashlight remained visible in both eyes in the captured sweep.

### Comparing generation settings in Seattle

We repeated a 12-second pan through the same view of the grass in
Houses. At 50 ms sampling intervals, camera directions were within
0.5° across runs. A short interval is less than half the mean for
that run. None exceeded twice the mean.

| Generation | Real pairs/s | Presentations/s | Short intervals | p99 interval (ms) | Longest (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 4× | 26.23 | 104.98 | 113 of 1,259 | 15.42 | 17.51 |
| 3× | 28.43 | 85.28 | 16 of 1,023 | 17.42 | 21.41 |
| Off | 34.45 | 34.45 | 0 of 412 | 37.19 | 38.70 |

At 3×, submissions bunched up less often and the game advanced more
frequently. The longest gap increased by about 4 ms. A pan alone
doesn't establish how well the same settings handle fast animation.

### Moving boat

The boat floor looked softer in the right eye. To isolate it, restart
The Flooded City and steer from the same checkpoint. Compare the moving
floor, a static panel and the water in 16 consecutive presentations.
Keep DLSS Quality K active. Toggle **Show original** to bypass neural
rendering and compare 4× with generation off. Neither switch removed
the difference.

| Setting | Boat floor | Static panel | Water |
| --- | ---: | ---: | ---: |
| 4×, Subtle B | 0.84 | 1.01 | 0.97 |
| 4×, Show original | 0.80 | 1.00 | 0.98 |
| Off, Subtle B | 0.81 | 1.00 | 0.99 |
| Off, Show original | 0.77 | 1.00 | 0.99 |

Each value divides the right eye's mean absolute luminance Laplacian
by the left eye's on matched patches of real frames. We averaged
adjacent rows to get 1920×1080 per eye and retained matches with
normalized correlation above 0.75 and vertical offset at most one
pixel. A ratio of 1 means equal response. Viewing angle and occlusion
can affect this measure. In the original steering pass,
the moving floor tracked closely between the two images. Nearby samples
of the motion vectors differed by up to 14 input pixels vertically on
the boat. The right vector was consistent with a stationary object as
the camera moved. This suggests a problem with [previous object
poses](native-stereo.md#animated-object-motion-before-guide-correction). We haven't isolated the
specific engine update.

### Fast arm motion in Houses

At 4× in tall grass, a rapid arm swing exposed a more conspicuous defect.
In the left view the outstretched forearm remained visible. In the
right view it disappeared past the elbow or doubled in several
interpolated images. All four real pairs in the 16-frame burst
showed the arm. We matched the 16 consecutive Vulkan timestamps
to the mod's logged presentation slots within 4 ms. This release
build had no embedded frame tags.

The original run included a vault input under gunfire. The capture
doesn't establish which animation caused the arm to swing.
For a retest, start recording just before the character extends an
arm. Step through both halves together and compare the outline from
elbow to hand against the grass. A clean camera trace and intact HUD
can coexist with a defect on a moving limb.

The [one-eye image check](stereo-test-plan.md#finding-one-eye-artifacts)
ranked all 12 generated frames in this burst above the four real frames.
With the search restricted to the forearm, the two highest ranked frames
were indices 1 and 0. Both show a missing right-eye forearm.

* At 3×, the shoulder blurred and the hand disappeared again in
  generated right-eye views during a second rapid arm movement.
* With generation off and Subtle B still active, the arm and pistol
  stayed visible in both eyes for all 16 samples of a similar swing.
* At 4×, a different close-range grapple produced severe right-eye
  smearing across the hand and face in interpolated frames. The four
  real pairs showed these features. Two real pairs also exceeded the
  vertical disparity check. The close-up has large occlusions, so the
  automatic scores alone are inconclusive there.

These runs began from the same checkpoint. Combat reactions and camera
positions varied. Turning generation off avoids the faulty interpolated
images while retaining independent cameras. It leaves the boat detail
issue and substantially reduces the presentation rate.
