# Stereo gameplay beyond the opening chapters

These spot checks used the private 0.8.0 builds from `c6491ea` on an RTX 5090
under Proton. The lab ran at 3840×2160 SDR, 165 Hz, half side by side, with
independent cameras, separation 0.006, convergence 3, and VSync off. DLSS 5
used Subtle, model B, blend 1.0. The mod supplied 4× frame generation.

The counts below cover selected uninterrupted gameplay intervals. Each real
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
