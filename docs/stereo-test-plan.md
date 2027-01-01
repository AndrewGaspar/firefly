# Verifying camera pairs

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

## Spatial disparity and occlusion

```sh
python3 tests/pair_views.py stereo.png
python3 tests/pair_views.py stereo.png --wide wider.png --center mono.png
python3 tests/disparity.py stereo.png --swapped swapped.png --edges --gaps
```

Use a locked, textured scene without animated foregrounds or UI. Take `stereo.png` at 0.020, `wider.png` at 0.040 with unchanged convergence, and `mono.png` with stereo off at the same viewpoint. If the scene moves between captures, repeat it. For a specific edge, add `--roi X Y WIDTH HEIGHT` in pixels of one packed eye.

* A textured pair needs at least 20 reliable, mutually consistent matches and 12% of sampled textured patches. The central 90% of horizontal offsets must span at least two packed pixels and 0.2% of the eye width. Inspect depth order and check that swapping eyes reverses the disparities.
* Long vertical edges can match at multiple heights. The report keeps the raw vertical error and separately counts patches where the best vertical match has less than half the mean squared error of any offset more than one row away. At least 20 patches and one third of the horizontal matches must meet that condition. Their 95th percentile absolute vertical mismatch must be at most one pixel. The fixtures check both directions of an injected two-pixel error and reject a scene made of vertical stripes.
* The wider capture check looks for texture absent from the opposite eye and, when supplied, from the center image. It must match in the wider same-side eye and move like a nearby background patch. Inspect the reported coordinates on at least three distinct rows in one eye. Look for a continuous surface uncovered behind a foreground edge. Reject moving shadows, reflection changes, stretched columns and HUD transitions. A match is a candidate for review, never proof of an independent render.
* A single warped image can pass the disparity check. Run the comparison on a known depth-reprojection control too. The legacy 0.3.0 package remains testable with `tests/disparity.py` and the image checks. It has no independent camera trace.

## Moving zero-baseline control

Launch another Lab run with `env.QUIVER_PAIR_ZERO=1` **and** `env.QUIVER_PAIR_TRACE=1`. Keep stereo enabled with positive separation. This lab override forces two renders at the same viewpoint. A normal zero on the separation slider can select mono and invalidate the control.

```sh
python3 tests/pair_trace.py moving.log --zero --first 120 --last 239 --minimum 120
python3 tests/pair_views.py --zero move-01.png move-02.png move-03.png move-04.png move-05.png
```

Use consecutive completed pairs during a pan, in time order. At zero baseline the 95th percentile absolute disparity must be at most one packed pixel. At least three transitions must change by 0.5 luminance levels or more on average out of 255. The 90th percentile mean absolute eye difference divided by the same-eye change between frames must be at most 0.5. Inspect clips with substantial subject motion and camera motion separately. A still picture is inconclusive.

For consecutive raw back buffers, configure a separate lab build with `-DCMAKE_CXX_FLAGS=-DQUIVER_PAIR_BURST`. Set `env.QUIVER_PAIR_BURST=1` at launch, touch `pair.capture` in the lab run directory and compare the files with `python3 research/pairs/check.py moving.log pair-*.raw`. Convert captures to PNG with `python3 research/pairs/unpack.py pair-*.raw`. Check repeat events against the prior complete frame. Use the trace's `action=pair` serials for the motion test. A flat fallback or a stale eye is a failure in the gameplay interval. A zero-baseline image alone cannot distinguish independent identical views from a duplicated screen, so include the nonzero run and trace checks in the result.
