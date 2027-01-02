# Verifying camera pairs

For measured gameplay results beyond the opening chapters, see the [chapter checks](chapter-checks.md).

These checks apply to independent camera rendering. For a comparison with the earlier depth path, use the [legacy stereo checks](legacy-stereo-test-plan.md). Raw back-buffer captures require a separate lab build compiled with `-DQUIVER_PAIR_BURST` in the C++ flags.

Run these checks separately for each game, executable and rendering mode. They use private Quiver Lab logs and lossless captures. Keep raw game images, logs and saves outside the repository. The image checks use Python 3, NumPy and Pillow. The trace checker needs only Python 3.

```sh
python3 -B tests/test_pairs.py -v
```

The synthetic fixtures include two textured surfaces at different depths, duplicated and uniformly translated screens, a delayed eye, a frozen burst, a reused frame, wrong camera history and a shared DLSS handle. No game is needed for these controls.

## Record the run

Use a disposable Lab instance with the candidate DLL. Record the source revision, DLL hash, game executable, resolution, DLSS preset and any overrides. Select **Independent cameras**, enable stereo and leave eye swap off. Start at 0.020 separation and 3.0 convergence. Disable frame generation, dynamic resolution and motion blur. Use a fixed-quality DLSS mode for the history test.

Pass `env.QUIVER_PAIR_TRACE=1` at Lab launch. Record a moving gameplay interval with a foreground edge against a textured background. Keep the mod log and note the first and last completed pair IDs. Repeat at the gameplay resolution and default separation you intend to ship. Include a cutscene, camera pan, pause/resume, swap, reset and resize. Inspect loading screens and flat menus separately.

## Time and history

```sh
python3 tests/pair_trace.py game.log --first 120 --last 239 --minimum 120 --gpu
```

Choose a contiguous interval of gameplay. A pass requires adjacent engine frames, opposite eyes from the same camera center, matching game clocks, a held second update and no extra simulation step. The previous camera must come from the same eye two engine frames earlier, or reset explicitly. DLSS evaluations must succeed with distinct, stable per-eye handles. An incomplete pair may repeat the previous complete view. After a reset the previous view cannot be reused.

The position and projection reaching Streamline must match the assigned eye. A later worker can otherwise replace a correct initial pose before evaluation. Both eyes must receive the same jitter. With `--gpu`, a marker read back after GPU execution must match each presented serial, frame, eye and projection sign. End the test interval at least four presents before the log ends to let the GPU readback finish.

For native AA replace `--gpu` with `--no-dlss`. This omits Streamline and DLSS checks and leaves native temporal resource isolation unverified. Missing records fail the test. Confirm that the hook actually instruments that game and mode before interpreting an error. Check the reported vertical jitter and inspect fast moving edges for temporal trails. Logs alone cannot establish what reached the screen.

During a live resolution change, the two eyes can temporarily have different input dimensions. If the trace reports `pair-size-change`, run `python3 tests/pair_transition.py game.log --held` on a prepared virtual swapchain or omit `--held` on a physical one. The previous complete pair must remain visible through the transition. The next right eye must complete a fresh pair. No generation events may advance on the suppressed pair. Keep steady-state timing windows on either side of the change.

## Spatial disparity and occlusion

```sh
python3 tests/pair_views.py stereo.png
python3 tests/pair_views.py stereo.png --wide wider.png --center mono.png
python3 tests/disparity.py stereo.png --swapped swapped.png --edges --gaps
```

Use a locked, textured scene without animated foregrounds or UI in the test region. Take `stereo.png` at the default 0.006, `wider.png` at 0.012 with unchanged convergence, and `mono.png` with stereo off at the same viewpoint. Repeat at 0.020 and 0.040 to reveal wider strips at foreground edges. If the scene moves between captures, repeat it. For a specific edge, add `--roi X Y WIDTH HEIGHT` in pixels of one packed eye. For any other baseline ratio, specify the wider separation divided by the original with `--wide-ratio`.

* A textured pair needs at least 20 reliable, mutually consistent matches and 12% of sampled textured patches. The central 90% of horizontal offsets must span at least two packed pixels and 0.2% of the eye width. Inspect depth order and check that swapping eyes reverses the disparities.
* Long vertical edges can match at multiple heights. The report keeps the raw vertical error and separately counts patches where the best vertical match has less than half the mean squared error of any offset more than one row away. At least 20 patches and one third of the horizontal matches must meet that condition. Their 95th percentile absolute vertical mismatch must be at most one pixel. The fixtures check both directions of an injected two-pixel error and reject a scene made of vertical stripes.
* The wider capture check looks for texture absent from the opposite eye and, when supplied, from the center image. It must match in the wider same-side eye and move like a nearby background patch. The checker requires foreground and background matches on the same scanline with different disparities. Each position should vary linearly with the signed distance from the center. Repeated columns invalidate a patch.
* Inspect the reported coordinates on at least three distinct rows in one eye. Look for a continuous surface uncovered behind a foreground edge. Reject moving shadows, reflection changes, stretched columns and HUD transitions. A match is a candidate for review, never proof of an independent render.
* A single warped image can pass the disparity check. Run the comparison on a known depth-reprojection control too. The legacy 0.3.0 package remains testable with `tests/disparity.py` and the image checks. It has no independent camera trace.

## Part I lighting and reflections in Hometown

Use a copy of the playable prologue checkpoint. Compare the unmodified
game, mono with the mod, legacy depth and independent cameras. Start
with frame generation and neural rendering off, a fixed input size and
the same graphics settings. Repeat the failing case at 4K, separation
`0.006`, convergence `3`, with generation and neural rendering added
one at a time. Record both eyes and the actual stereo layout.

* In Sarah's bedroom, face the mirror by the laundry basket. Check the
  reflected character, background geometry and lighting separately.
* Walk to the bathroom twice from the hallway. Compare the point where
  the light appears on approach and disappears on retreat. In inspection
  mode, check that the newspaper stays readable against the counter.
* At the sink, start with legacy depth, switch to independent cameras and
  stay still for at least 45 seconds of unpaused gameplay. Start timing
  from the first independent pair. In one capture the reflection went
  dark 20 seconds later in both eyes. The bulb stayed bright, the
  silhouette remained visible and foreground disparity barely changed.
  Compare the reflected face, sink, wall and light source separately.
* Restart the checkpoint for each master bedroom trial. Frame the TV and
  window before the broadcast cuts out. Compare the outdoor flash, city
  lights, subsequent fires and light on the character. A flash on the TV
  alone does not pass. A late method switch can reveal the skyline after
  the explosion has already played.
* Downstairs, face the kitchen counters and then the patio door. Match
  camera angle and time since entering the room. Compare the light on
  Sarah, the counter, the wall by the switch and the deck outside.

If the problem recurs, test `QUIVER_PAIR_ZERO=1` in a diagnostic build
with positive separation. This keeps the paired clock and history paths
active while removing the eye offsets. Zero separation in Options would
return to mono. Repeat with `QUIVER_PAIR_SHIFT=1` alone to isolate lens
shift from camera translation. Compare even and odd starting frame
numbers and check the [held clock](render-scheduling.md) before blaming
camera geometry. Keep the playback speed and approach path matched.

### Office-to-car cut

In Hometown, start recording before entering Joel's office. Keep **Independent
cameras** active with nonzero separation and `QUIVER_PAIR_TRACE=1`. Play through
the cut into the car without pausing, skipping, changing modes, adjusting time
or switching diagnostic settings. Keep recording for several seconds in the
car. The checker uses the real-time millisecond stamps on `pair-camera` lines.

```sh
python3 -B tests/test_office_cut.py -v
python3 -B tests/office_cut.py firefly.log
```

For multiple attempts, add `--first N` with a pair ID before the intended
office cut. Include at least ten matched pairs at far plane 5000 beforehand.
Both eyes must then reach 30 for about five seconds, 100 for about 25 seconds,
and 5000 again in the car. The accepted windows are 2–12 and 12–50 seconds,
with at least ten pairs per stage and at least half a second in the car.
An isolated cancelled pair at a cut is allowed when the next pair resets.
Each counted pair needs adjacent engine frames, a shared center, distinct
eye positions, opposite offsets and matching far planes.

A late jump directly from 30 to 5000 fails even if the scene becomes visible.
This check verifies camera progression. Inspect both eyes for missing geometry,
lighting and reflections separately.

### Part II Prologue

Use **Independent cameras** with positive separation and `QUIVER_PAIR_TRACE=1`.
In **Story → Original → Chapters → Jackson → Prologue**, start on Moderate.
Leave the controls alone through the guitar close-up. The camera trace starts
at 24000 and spends about 27 seconds at 10. At the cut to the city (1500,
about 44 seconds into the scene), press Esc immediately. After 10–12 seconds
in the pause menu, select **Skip Cinematic** and confirm (Enter, Left, Enter
in the tested menu). Let the game load and play through the transition to
horseback without further input. Record at least 25 seconds from the first
4800 sample.

```sh
python3 -B tests/office_cut.py --prologue jackson.log
```

Check for 24000 → 10 → 1500 → 20000 → 4800 → 24000 in both eyes.
The short range at 10 is expected. The checker allows 8–22 seconds at
4800 and requires at least ten pairs and half a second at the final 24000.
In the paired trace before the fix, 4800 persisted for the remaining
23.1 seconds. With the fix it lasted 15.16 seconds, matching the
15.13 seconds measured from the native mono camera.

### Text on Joel's phone

Inspect the phone with the left eye first. Its clock, battery and
notifications should all sit on the glass. The Read prompt belongs at
screen depth. Check an unscaled stereo capture with the clock as the
subject and two nearby patches on the same surface as references.
These packed left-eye coordinates fit one 3840×2160 capture. Adjust them
for the current pose so the line between reference centers crosses the
subject.

```sh
python3 -B tests/coplanar.py phone.png --subject 1010 611 88 76 \
    --reference 1077 552 51 37 --reference 915 780 86 60
```

The observed clock disparity was 51 packed pixels versus 40 on both
references. The check returns 1 for an absolute difference over two
pixels and 2 for inconclusive input. Check the same pose at two
separations and with frame generation off before changing the camera.

## HUD and occlusion controls

Choose a sharp UI glyph on a dark panel. Select the same packed-eye crop in both views. Use `tests/disparity.py --hud-crop` to compare the centroid of pixels brighter than 160/255. Reject clipped or empty masks and inspect any displacement over one pixel. Test subtitles and moving interface elements separately.

In a 3840×2160 Part II Patrol photo-mode run, we locked the viewpoint and changed only separation and method. For the Q key at the upper left of the camera panel the example crop was `1220 1165 65 88`. The corresponding commands for the character's silhouette and the key are

```sh
python3 tests/pair_views.py stereo.png --wide wider.png --center mono.png --radius 48 --roi 730 650 190 225
python3 tests/disparity.py stereo.png --hud-crop 1220 1165 65 88
```

| Method | Separation | Bright pixels left / right | Horizontal offset (px) | Vertical offset (px) |
| --- | ---: | ---: | ---: | ---: |
| Independent cameras | 0.006 | 976 / 976 | 0.000 | 0.000 |
| Independent cameras | 0.012 | 976 / 976 | 0.000 | 0.000 |
| Legacy depth | 0.006 | 985 / 976 | −8.073 | −0.109 |
| Legacy depth | 0.012 | 1,000 / 993 | −16.420 | −0.044 |

The independent camera masks matched pixel for pixel. In the silhouette crop the default and wider captures produced candidate patches on three left-eye rows and four right-eye rows. The legacy control also produced candidates on one left-eye row and four right-eye rows. The gap is too narrow here to establish independent scene rendering from these patches alone. Use a wider baseline, the per-eye trace and the [single-camera pulse test](../research/pairs/README.md) for additional evidence.

## Background detail at a wider baseline

In a second 4K Patrol photo-mode run we used 0.020 and 0.040 to make the strip behind the character's head easier to inspect. At fixed convergence a static background point's horizontal shift from the original view to the doubled baseline should equal its shift from the center to the original view. The logged positive and negative samples below are measurements of that specific scene.

```sh
python3 tests/pair_views.py mid.png --wide wide.png --center mono.png --radius 60 --roi 730 650 190 225
python3 tests/occlusion_patch.py mid.png wide.png mono.png --eye right --box 873 682 8 34 --shift 16 --depth depth-mid.png --depth-wide depth-wide.png
```

The first command found a candidate at packed right-eye coordinates (875, 693) with a +16 px shift into the wider view. The second compares an 8×34 strip around that location against its continuation in the wider right eye. It uses Pillow 8-bit luminance, halving the mono image width with a box filter. Error is the mean absolute difference from the reference. The last column measures texture across the strip using mean absolute differences between adjacent columns.

| Capture | X | Error (0–255) | Horizontal difference (0–255) |
| --- | ---: | ---: | ---: |
| Center | 857 | 50.772 | 6.155 |
| Opposite eye | 841 | 53.037 | 5.181 |
| Independent right eye | 873 | 3.982 | 8.357 |
| Wider right eye, reference | 889 | 0 | 8.155 |
| Legacy right eye | 873 | 18.971 | 2.664 |
| Wider legacy right eye | 889 | 19.309 | 2.643 |

Hair covered this location in the center view. Both independent right-eye views exposed matching rock detail. The two legacy views showed horizontal streaks with less variation between columns. This spot check supports disocclusion at this edge. It gives no assurance about other objects or screen-space effects. Repeat the controls in new scenes and pair them with the camera and GPU traces.

### Part I bedroom

In Hometown we faced the bookshelf beside the mirror at 3840×2160. The character's sleeve obscured a stack of books in the center view. The automated patch search found no candidates on this dark edge. Inspecting the right eye by hand showed parts of the books beside the sleeve. The exposed strip and the adjacent visible books both shifted two packed pixels to the right when separation increased from 0.020 to 0.040.

```sh
python3 tests/occlusion_patch.py cameras-020.png cameras-040.png cameras-mono.png --eye right --box 757 1240 16 82 --shift 2 --depth depth-020.png --depth-wide depth-040.png
```

The right-eye strip matched the wider reference with 0.889 mean absolute error out of 255. The center and opposite views showed the sleeve, with errors of 95.095 and 90.282. The two legacy views scored 13.957 and 2.323. The character continued to idle between captures, so the extent of the occlusion changed slightly. Treat this manual check as supporting evidence and use a paused scene for a controlled method comparison.

## Moving zero-baseline control

Launch another Lab run with `env.QUIVER_PAIR_ZERO=1` **and** `env.QUIVER_PAIR_TRACE=1`. Keep stereo enabled with positive separation. This lab override forces two renders at the same viewpoint. A normal zero on the separation slider can select mono and invalidate the control.

```sh
python3 tests/pair_trace.py moving.log --zero --first 120 --last 239 --minimum 120
python3 tests/pair_views.py --zero move-01.png move-02.png move-03.png move-04.png move-05.png
```

Use consecutive completed pairs during a pan, in time order. At zero baseline the 95th percentile absolute disparity must be at most one packed pixel. At least three transitions must change by 0.5 luminance levels or more on average out of 255. The 90th percentile mean absolute eye difference divided by the same-eye change between frames must be at most 0.5. Inspect clips with substantial subject motion and camera motion separately. A still picture is inconclusive.

For consecutive raw back buffers, configure a separate lab build with `-DCMAKE_CXX_FLAGS=-DQUIVER_PAIR_BURST`. Set `env.QUIVER_PAIR_BURST=1` at launch, touch `pair.capture` in the lab run directory and compare the files with `python3 research/pairs/check.py moving.log pair-*.raw`. Convert captures to PNG with `python3 research/pairs/unpack.py pair-*.raw`. Check repeat events against the prior complete frame. Use the trace's `action=pair` serials for the motion test. A flat fallback or a stale eye is a failure in the gameplay interval. A zero-baseline image alone cannot distinguish independent identical views from a duplicated screen, so include the nonzero run and trace checks in the result.

## Final stereo output with frame generation

An in-game screenshot taken before frame generation misses interpolated images. The Lab test below reads the packed swapchain at Vulkan presentation through Quiver Sight. It measures what the game submitted to the compositor. Monitor scan-out and display-side drops require separate observation.

* Use a disposable instance you control with `sight=on`, SDR and the real clock. Hide the Quiver HUD. Use a separate lab build with `-DCMAKE_CXX_FLAGS=-DQUIVER_PAIR_BURST` and request `env.QUIVER_PAIR_TRACE=1` and `env.QUIVER_PAIR_TAG=1`. Leave the older pre-generation capture trigger off.
* Enable independent 3D and prepare frame generation. Restart with the game's own generation off. Confirm the startup settings, native-resolution DLAA input and two distinct DLSS histories via the pair trace. Try a textured scene with visible foreground and background. Pan horizontally by about 10–20 packed-eye pixels per real pair. Hold the movement throughout each burst.
* Run the capture on the Lab host. Use a new private output folder per trial. A burst stores 16 raw images, about 506 MiB at 3840×2160. Keep the corresponding mod log and all images out of version control.

```sh
python3 tests/lab_burst.py INSTANCE OUT
python3 tests/mfg_output.py OUT --multiplier 4 --dlaa-log game.log
python3 tests/mfg_trace.py game.log --first 120 --last 239 --multiplier 4
python3 -B tests/test_mfg.py -v
```

Choose actual steady-state pair numbers from the same run. The first eight pixels of the last row of each half carry the low byte of the pair number. The next four carry eye and interpolation index. Index zero marks a real view. The final four carry a fixed pattern. These markers come after packing, and only lab builds can draw them. Match the reported sequence to a single trace interval, accounting for wrap at 256. Reject missing or ambiguous evidence. Test a swap with `--swap`. Use `--multiplier 1 --untagged` to inspect an older build with generation off. At 1× some implementations repeat a complete pair during the next left-eye render. The report lists those repeats.

Require consecutive successful Vulkan presents, both eyes at the same time sample, the ordered interpolations followed by the real pair, and no exact eye repeats. All presented images must pass the spatial checks above. Between consecutive real images, the checker tracks horizontal motion separately in each eye. At least 20 reliable moving patches must survive, including 25% of the selected tracks. Median progress must be within 0.45 output intervals of the requested phase, the 75th percentile error within 0.7 intervals, and median left and right progress within 0.35 intervals. A still or under-textured capture cannot establish interpolation. Inspect moving silhouettes, disocclusions and HUD elements manually too.

The trace checker independently requires distinct, stable NGX generation histories with successful evaluations for both eyes and one successful Present per requested time sample. Compare the measured base and output rates, interval percentiles and short or long gaps to Sight's pre-capture timing and a longer uninstrumented `quiver lab bench --frames` run. Do not infer smooth delivery from the selected multiplier. Repeat at gameplay resolution, across chapter changes and on both sides of a live multiplier change.

`--dlaa-log` joins the markers to full pair IDs by comparing Wine performance-counter timestamps to the Sight layer's monotonic raw clock. It rejects ambiguous wraps, differences of half a second or more, and missing camera, history or GPU checks. It requires native-resolution mode 6 and the requested multiplier throughout the sampled pairs. Use this only on the same host and run as the burst. For image-only diagnostics omit the log.

For a 4K profile requesting DLSS Quality with preset K, replace `--dlaa-log` with `--quality-log` in either the image or pacing test. This requires the recorded preset K request, mode 3, no custom scale and 2560×1440 DLSS inputs. Add `--neural` for the private build to verify two successful neural evaluations with separate histories in every generated group. Use a steady interval with **Show original** off.

```sh
python3 tests/lab_pacing.py TIMING --quality-log game.log --multiplier 4 --neural
```

To check a release build during a pan, use `python3 tests/mfg_output.py OUT --untagged`. This checks stereo geometry and flags any repeated eye without assuming a multiplier. A passing release burst cannot identify which frames were generated. Pair it with the tagged test above and a separate timing run.

### Finding one-eye artifacts

For a local SDR half-SBS burst with moving objects, rank the frames for
visual inspection. Start with the whole image or restrict the search to
an area of interest. The rectangle below covers the forearm in the
[Streets test](chapter-checks.md#fast-arm-motion-in-streets).

```sh
python3 -B tests/eye_outliers.py OUT
python3 -B tests/eye_outliers.py --box 370 220 190 180 OUT
python3 -B tests/test_eye_outliers.py -v
```

The tool scales each eye to 960×540 and checks whether each pixel is
brighter or darker than the entire search area in the opposite eye.
It allows horizontal disparity (left minus right) from −10 to +21
pixels and up to two rows of vertical error. Use `--swap` if the right
eye is packed first.

Each row gives the zero-based frame index, score, unmatched pixel
counts above 30 luminance levels per eye, and center of the strongest
20×20 region. The score averages the excess beyond 15 levels in that
region. The eye label indicates where the unmatched detail **appears**.
Check the other eye for missing detail. Genuine occlusion, specular
highlights and larger separations can also score highly. Low-contrast
or matching errors in both eyes can escape detection. Review the frames
in motion and use separate evidence to identify generated frames.

### Private neural builds

Enable `QUIVER_PAIR_TRACE=1` in the lab and select a steady stretch of
enhanced camera pairs after each mode change. For standalone neural
rendering use 1×. With generation active use the configured multiplier.

```sh
python3 tests/mfg_trace.py game.log --first 120 --last 239 --multiplier 1 --neural --simulation
python3 tests/mfg_trace.py game.log --first 440 --last 559 --multiplier 4 --neural --simulation
```

The checker requires one successful neural evaluation for each real eye
and a distinct, stable history per eye. At 4× the two evaluations must
precede the six interpolation evaluations. Both real markers must refer
to the same physical flip. Run the image checks too. Watch subtitles,
fine text, the pause screen and brightness during cuts and camera pans.

### Sustained pacing

Record a separate interval without screenshots. The first command runs on the Lab host with Python's standard library and `tests/lab_burst.py`. Copy the resulting private folder back for the second command.

```sh
python3 tests/lab_pacing.py TIMING --record INSTANCE --seconds 30
python3 tests/lab_pacing.py TIMING --dlaa-log game.log --multiplier 4
```

The recorder samples overlapping copies of the layer's timing ring. The reader requires consecutive successful Vulkan presents on a steady swapchain and checks the requested window for stalls at either end. Report average submissions per second, the rate over the slowest 1% of intervals, p99 milliseconds and counts of intervals shorter than half or longer than twice the mean. Also report the real pair rate from the mod trace. Repeat in separate chapters under the same display cap, including motion and gameplay beyond the opening shot. Exclude loading and setting transitions from steady samples and inspect them separately for stalls and failures.

With the two analysis options, the reader checks all real pairs in the window against the camera, GPU, DLAA and frame generation traces. It compares the expected presentation count with the Vulkan count, allowing a partial group at either end. Omit both analysis options to report layer timing alone for an uninstrumented run.
