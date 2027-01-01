# Firefly lab notes

The Steam version tested was 1.1.5.0. Use your own licensed installation and a
private [Quiver](https://github.com/AndrewGaspar/quiver) lab. The commands here
run on the game host. Steam must already be running for Quiver's Steam barrier.
Use a unique lab name and leave other instances alone.

For independent cameras, see the [4K gameplay results](#4k-gameplay-on-050),
[stereo frame generation](#independent-cameras-with-frame-generation)
and [camera test procedure](stereo-test-plan.md). The measurements from
0.2 through 0.4 below cover the earlier depth reprojection mode.

## Prepare Part I

```bash
lab() { quiver --source agent:firefly lab "$@"; }
lab create steam:1888930 --name firefly --display 3840x2160@120 --sight \
    --exe tlou-i.exe --proton GE-Proton11-19-x86_64
lab edit firefly net=quiver-only dll.dxgi=n,b file.mod=install:firefly.ini \
    log_file=run:firefly.log 'reload_pattern=settings reloaded'
lab up firefly
lab show firefly
```

The Steam lab began with a fresh Proton prefix. The first launch reached
the spinning dog tag, then crashed at a null function call. The bundled
`CChromaEditorLibrary64.dll` imports `mfc140u.dll`. Copying that runtime from
the working Steam game's own prefix to the lab prefix resolved the crash.
This was only needed inside the lab. Don't redistribute the DLL.

Set `steamapps` to the Steam library containing Part I and `clone` to the
**lab prefix clone** printed by `lab show`. The original Steam prefix is
only a source. Choose the numeric user directory with the desired progress.

```bash
steamapps=/path/to/steamapps
clone=/path/to/quiver-lab/instances/firefly/prefix
steam_prefix="$steamapps/compatdata/1888930/pfx"
cp -n "$steam_prefix/drive_c/windows/system32/mfc140u.dll" \
    "$clone/drive_c/windows/system32/"
saves='drive_c/users/steamuser/Saved Games/The Last of Us Part I/users'
ls "$steam_prefix/$saves"
user_dir="$saves/REPLACE_WITH_YOUR_USER_NUMBER"
lab fixture import firefly hometown "$steam_prefix/$user_dir" --into "$user_dir"
lab fixture install firefly hometown
```

The fixture includes `screeninfo.cfg` and all save slots. Install fixtures
only while the lab game is stopped. Reinstalling a fixture rewinds the
corresponding lab files. Keep these files, screenshots and logs private.

## Reach the intro

Build the mod and make a private copy of its `mod` directory. For example,
use `scripts/build --latest-dlss firefly` and copy `build-latest/firefly/mod`.
The tested profile uses NVIDIA DLSS Super Resolution, Quality, with frame
generation off in **Options → Display**. At 1920×1080 the unmodified game
reported 1280×720 rendered. In the copy's `firefly.ini`, use `enabled=1`,
`method=cameras`, `separation=0.006` and `convergence=3` under `[stereo]`.
In a latest-runtime build, `scale=3`, `model=11` and `dlaa=0` under
`[dlss]` select Quality K. Keep `mfg=0` for the unprepared baseline.
For stereo with generated frames on 0.6.0, use the
[DLSS-G setup](dlss.md#setting-up-frame-generation) before launch.

```bash
lab launch firefly --mod /path/to/private/mod --wait frame --bg
# Substitute the ID printed above.
lab job wait JOB_ID
lab shot firefly
```

* If the previous game ended abruptly, the safe-mode prompt may appear.
  Choose **No** using `lab key firefly Right Return` to keep the test settings.
* Wait for **Press any key** over the window and curtains. A first frame
  alone can still be the dog tag animation.
* For a current **Hometown – Prologue** autosave, press Return to dismiss the
  title and Return to choose **The Last of Us**. Dismiss **Building Shaders**
  with Return only if present. Choose **Continue** with Return. From the
  title with the shader warning, `lab key firefly Return Return Return Return --hold 500`
  worked. Without that warning use three presses.
* The earlier Hometown checkpoint starts with the opening titles and a
  cinematic. Escape → Skip Cinematic → Yes advances to the bedroom.
  A later checkpoint opens on the playable character facing a mirror.
  `lab key firefly w --hold 900` moves toward the dresser.
* The current New Game+ prologue save did not expose chapter selection.
  In the lab, **Load Game → Complete → Yes** returned to the title. Opening
  **The Last of Us** again revealed **Chapters**, **Encounters** and
  **Cinematics**. The chapter list ran from Hometown to Jackson. Keep
  a separate completed save as progress determines which chapters appear.

## Check live stereo

Once the player can move, leave the camera still on a textured scene with
objects at several distances. Keep the screenshots outside the repository.
Check `lab sight firefly` and collect `lab logs firefly` while playing.
For 0.5.0 cameras, run the following SDK check on the downloaded run.

```bash
tests/lab-sdk /path/to/private/mod /path/to/run/sdk.json --cameras --no-right-first
```

Check normal, swapped and mono views in the same scene.

```bash
lab shot firefly /tmp/first.png
lab set firefly 'mod:[stereo]swap_eyes=1' --wait
lab shot firefly /tmp/swapped.png
lab set firefly 'mod:[stereo]enabled=0' 'mod:[stereo]swap_eyes=0' --wait
lab shot firefly /tmp/mono.png
lab set firefly 'mod:[stereo]enabled=1' --wait
python3 tests/disparity.py /tmp/first.png --swapped /tmp/swapped.png --mono /tmp/mono.png
lab kill firefly
lab down firefly
```

The script estimates signed horizontal disparities and absolute vertical
offsets in packed pixels. It checks alignment over ±4 rows for each accepted
patch. Eye swap should negate and reverse the horizontal percentiles.
Motion, lighting changes and repeated textures introduce outliers. The
mono capture should have far fewer matches. Its remaining matches are
usually coincidental, so their disparities aren't meaningful.

## Legacy depth reprojection

A 3840×2160 lab test using DLAA and preset K measured 248 matches in
the bedroom. Horizontal 5th, median and 95th percentiles were −13.3,
+0.2 and +26.7 pixels per 1920-pixel eye. After swapping eyes these
were −26.3, −0.7 and +10.1 pixels. Both captures had 95th-percentile
vertical offset of one pixel. Mono gave 30 matches and a full-width view.
These checks cover the game output in the lab, without testing display
hardware or comfort. The effect is depth reprojection, so occluded surfaces
and reflections can appear wrong. Menus and subtitles need visual review.

### Check HUD alignment in depth mode

On the English 1920×1080 SDR title screen, the **Press any key** text
appeared over a dark patch of wall. Toggle protection without moving
the pointer into the crop.

```bash
lab shot firefly /tmp/protected.png
lab set firefly 'mod:[stereo]protect_hud=0' --wait
lab shot firefly /tmp/unprotected.png
lab set firefly 'mod:[stereo]protect_hud=1' --wait
lab shot firefly /tmp/restored.png
for image in /tmp/protected.png /tmp/unprotected.png /tmp/restored.png; do
    python3 tests/disparity.py "$image" --hud-crop 20 420 200 90
done
```

The rectangle is X, Y, width, height in one packed eye. The optional
check subtracts the right centroid of pixels brighter than 160/255 from
the left centroid. It omits offsets for empty or clipped text. Inspect
the crop first. Bright scenery or different glyphs invalidate the test.
In a 1080p DLAA preset M run, the horizontal text offset was −0.05 pixels
with protection, +17.60 without, and 0 after restoring it. The median
scene disparity stayed near +12 pixels throughout.

### Preset M at 4K in depth mode

With commit `5c67e2e` built using `scripts/build --latest-dlss`, the
Hometown run used stereo from startup, separation and near limit 0.020,
convergence 3, DLAA and preset M. The only driver override was
`DXVK_NVAPI_DRS_NGX_DLSS_SR_OVERRIDE=off`. This lets the mod request the
preset through NGX. Native-resolution DLAA produced 3840×2160 depth and
the NGX creation call succeeded. The gameplay capture had 254 matching
patches with horizontal 5th, median and 95th percentiles of −13.66, +0.83
and +23.38 pixels per eye. The 95th-percentile absolute vertical offset
was one pixel. The GPU depth flag was set in all 600 frames of a sample
that included 67 overlapping CPU recordings. That measurement applies
to this interval of 3D rendering. A loading screen or video may have no
depth at all.

## 0.2.0 release check

The clean `a9e6793` latest-runtime build used `dxgi.dll` with SHA-256
`02d998a81eee82afe380baf4bb72d340e8e1862d8ab53f0b98fc83fbc8e1c237`.
The test changed three INI entries from the package defaults.

```ini
[stereo]
enabled=1

[dlss]
dlaa=1
model=13
```

HUD protection stayed on, separation and near limit were 0.020,
convergence was 3, frame generation and preparation were off, and
`DXVK_NVAPI_DRS_NGX_DLSS_SR_OVERRIDE=off` remained in effect. The lab's
`screeninfo.cfg` matched the original Steam configuration byte for byte.
The game used 3840×2160 SDR, the DLSS Quality setting, VSync on and
native frame generation off. The mod requested DLAA and preset M.
NGX returned success for preset 13 and the depth buffer was 3840×2160.

With shaders already built, three Return presses from the title reached
**Continue** and loaded the Hometown prologue. The opening cinematic had
600 valid depth flags in a 600-frame interval. **Escape → Skip Cinematic
→ Yes** advanced to the bedroom sequence. Turning stereo off produced
a full-width image. Restoring it returned to depth stereo. The playable
bedroom then had 600 valid depth flags and 600 HUD copies in 600 frames,
including 68 overlapping CPU recordings.

| Capture | Matching patches | 5th / median / 95th horizontal offsets | 95th absolute vertical offset |
| --- | ---: | ---: | ---: |
| Cinematic close-up | 182 | +20.22 / +29.62 / +31.73 px | 1 px |
| Bedroom facing the mirror | 292 | −7.13 / +0.35 / +27.03 px | 1 px |

Each eye was 1920 pixels wide. The interaction marker near the dresser
aligned to within 0.1 pixel on both axes. The cinematic pause menu
showed a separate issue. The **Skip Cinematic** label had roughly
20 pixels of horizontal disparity with HUD protection on. Its confirmation
dialog looked aligned. Some cutscenes lack an independent HUD copy.
This run had subtitles off. Foreground silhouettes can show stretched
pixels where the other eye needs detail hidden from the original camera.

Quiver Sight saw Firefly connect via SDK protocol 3 (`quiver_mod.h` 3.8).
The run's `sdk.json` listed exactly the 28 live option IDs declared in
`quiver-options.toml`, with zero refusals. The remaining setting,
`dlss.prepare_mfg`, requires a restart.
The reported output changed from **Half SBS, flat** during load to
**Half SBS, depth** during the cinematic, then **Mono** and back to
**Half SBS, depth** during the live toggle. The DLSS metric remained
**DLAA, preset M** during that toggle. Check with `lab sight firefly`
and the run's `sdk-metrics.json`. The lab SDK endpoint is read-only.
These changes used `lab set` to reload the INI. They exercise SDK
reporting independently of desktop profile writes.

To repeat the SDK check, collect `lab logs firefly` while the game is
running in a stable 3D scene. The first line of the output gives the
local run directory. Use the exact build's `mod` or `package` directory.

```bash
tests/lab-sdk build-latest/firefly/mod /path/to/run/sdk.json --depth --no-right-first
```

The script reads only those files. It compares live option IDs, version,
refusals, metric kinds and reported values. Replace `--depth` with
`--layout mono` after disabling stereo, or use `--layout hsbs` on a flat
video. Pass `--right-first` when checking a swap. The version string
alone cannot verify the DLL digest.

## Follow-up on 0.3.0 development builds

An alternate HUD capture path in the 0.3.0 development build kept the
**Options** label on the bedroom pause menu aligned to within 0.06
pixel at 4K. A **Story Dialogue** subtitle aligned at zero pixels while
the adjacent scene shifted by 21 pixels. The earlier 0.2.0 cinematic
pause result above is a separate test case. Select **Options →
Subtitles → Story Dialogue** in the private fixture to test dialogue.

With the game's DLSS setting at Quality, Force DLAA off, preset M
and stereo on, `dlss.scale` changed live through Performance, Balanced,
Quality, Ultra Performance, DLAA and Game. The corresponding render
sizes for 3840×2160 output were 1920×1080, 2227×1253, 2560×1440,
1280×720, 3840×2160 and 2560×1440. The SDK reported depth stereo
after each transition and registered 29 live controls.

## 0.3.0 release check

Commit `8548c82` used the clean latest-runtime DLL with SHA-256
`f4980634238f41d685b16bea33b29970f2271f5d837c84a0775dc7d9caf07294`.
The 4K SDR lab had no DRS environment overrides. The profile used
`stereo.enabled=1`, `dlss.scale=6` (DLAA), `dlss.model=13` (M) and
`dlss.dlaa=0`. The game retained DLSS Quality, VSync on and frame
generation off. Story Dialogue subtitles were enabled for the test.
For normal story audio, check **Extras → Commentary → Director Commentary**
if the completed save has commentary enabled.

The initial cinematic pause label now had zero horizontal and vertical
offset. The story dialogue caption measured +0.005 pixels horizontally
and zero vertically. NGX accepted preset M at 3840×2160. The SDK reported
29 live controls, five metrics and depth stereo.

**Keep the preset fixed during cutscenes.** Switching to Recommended
during the opening cinematic took about 11.6 seconds to create the new
NGX feature in one run. It also interrupted HUD protection, even after
restoring M. Depth remained active and the pause label shifted about
3.5 pixels horizontally. Loading the bedroom restored HUD protection
automatically. The next two 600-frame intervals each had 600 depth and
600 HUD frames. After walking to the dresser the interaction marker
aligned within 0.06 pixel on both axes. Change presets at the title or
during ordinary gameplay.

A separate run from the bedroom checkpoint kept preset M unchanged.
The game rendered stereo through the walk to the interaction prompt.
One 600-frame sample showed 600 valid depth flags and 600 HUD copies.
The stationary capture had 281 matched patches with horizontal offsets
of −14.35 / −0.01 / +21.15 pixels at the 5th, 50th and 95th percentiles,
a 95th-percentile absolute vertical offset of one pixel and no repeated
rows at the four eye boundaries.

## 0.4.0 development checks for custom render sizes

For 3840×2160 output, set the game to fixed DLSS Quality with frame
generation off. The following measurements come from the depth texture
submitted to DLSS on the latest runtime. Each change took effect live
and the SDK reported depth stereo. The game aligns some dimensions
to a multiple of eight pixels.

| Render resolution | DLSS mode | Measured input |
| --- | --- | --- |
| 75% | Quality | 2880×1624 |
| 55% | Balanced | 2112×1192 |
| 33% | Ultra Performance | 1280×720 |
| 100% | DLAA | 3840×2160 |
| Game setting | Quality | 2560×1440 |

The runtime reported a 50–100% range for Performance, Balanced and
Quality. Ultra Performance accepted only 1280×720. A request for 45%
left the active configuration unchanged.

**The stock Part I runtime reported 0×0 for DLAA.** The updated stock
build omits the named DLAA control. It uses Quality at 100% for
full-resolution rendering, within the reported range. A separate stock
launch at 100% evaluated 3840×2160 in Quality mode, with 600 depth
frames and 600 HUD copies over a 600-frame interval. The SDK registered
25 live controls and three metrics, including **DLSS 100%, game preset**.
Use the latest runtime for explicit DLAA and model selection.

## Independent camera development checks

The earlier 0.2–0.4 measurements used depth reprojection. For the
independent camera path select `stereo.method=cameras`, leave frame
generation off and follow [Verifying camera pairs](stereo-test-plan.md).
Keep the two private Hometown checkpoints separate. A fixture install
overwrites matching files but can leave a newer lab autosave in
`gamedata`. To replay the opening, use a fresh copy of the earlier
checkpoint or preserve the extra files outside the stopped lab prefix
before reinstalling that fixture.

One 1920×1080 SDR development run with DLAA, preset K and convergence
3.0 gave the following measurements in the stationary bedroom. Each
percentage uses the width of one packed eye. The shoulder region also
includes the character's hair and upper back. Positive disparity is
in front of the screen.

| Separation | Whole scene 5th / 50th / 95th percentile | Shoulder median |
| --- | --- | --- |
| 0.006 | −0.25% / +0.08% / +1.14% | +0.73% |
| 0.008 | −0.35% / +0.03% / +1.68% | +0.94% |

During the walk to the dresser at 0.008, 261 consecutive pairs had
matching simulation clocks, 522 matching GPU eye markers and separate
DLSS histories. A burst of ten presents contained five moving pairs.
Each had a 95th-percentile vertical offset of one pixel on unambiguous
patches, versus three pixels across all horizontal matches.

These measurements cover one launch. Separate diagnostic launches
found that the buffer the engine wrote could differ from the current
swap-chain index. Check the displayed eye order with foreground
geometry on each launch, including after a live reset.

In an instrumented 1080p run the game wrote buffers 1, 2 and 0
while DXGI reported 0, 1 and 2 respectively. A diagnostic camera
offset applied once per four renders appeared on the intended phase
in both ten-present samples. `research/pairs/pulse.py --require-offset`
measured 7.52 times the next largest response at the title and 3.67
times in the bedroom. The test used a stationary camera in each scene.

The opening cinematic passed the clock, camera, history and presentation
trace checks across 3,351 consecutive pairs. All 6,702 GPU markers
matched. Five resets started fresh histories in both eyes, with no
extra history resets inside continuous shots.

At 0.006 and 3.0 the cinematic placed a face close-up 7–8
pixels in front of the screen, about 0.8% of the 960-pixel packed
eye. A hand resting on the couch was eight pixels in front. A passing
arm was nearer, at a median of 16 pixels and a 95th percentile of
19 pixels. The vertical 95th percentile was one pixel on the face,
the resting hand and the full frame containing the arm. The moving,
blurred arm alone yielded 2.45 pixels on just 32 of 150 patches.
This region lacked enough unambiguous vertical texture to pass.

To isolate animation timing, another run forced both camera origins
to coincide while still rendering twice. The game and GPU trace
matched for 401 consecutive pairs. In five moving views of the walk
to the dresser, the 95th percentile absolute horizontal offset and
the reliable vertical offset were both zero pixels. The brightness
difference between eyes relative to the change between frames was
0.525 at the 90th percentile, above the 0.5 test threshold. A repeat
walk with `graphics.film_grain=0` and `graphics.motion_blur=0` gave
0.175 and passed all three checks. A separate pan with those effects
disabled gave 0.034. These runs sampled different moments in the
animation. They do not separate the effect of each setting.

## 4K gameplay on 0.5.0

The build from [commit a65dcef](https://github.com/AndrewGaspar/firefly/commit/a65dcef)
with the updated runtime used `dxgi.dll` SHA-256
`3ad96f12541852152f0e1562ea1ee06703ca40661de8c954c5e4ae1769df478f`.
No DRS or diagnostic environment overrides were present. On an RTX 5090,
the stationary Hometown bedroom ran at 3840×2160 SDR, 120 Hz, with VSync
on, fixed DLSS Quality in game and frame generation off. The profile used
independent cameras at 0.006 and 3.0, eye swap off, film grain and
motion blur zero. No other game was running.

**Start with Quality M for detail or Quality K for motion.** DLAA M retained the finest individual
hair strands. Quality M kept more detail in hair and lettering during
a pan than Quality K. Performance M reached the 120 Hz display limit
but made distant detail softer. The sampled pans showed no obvious
duplicate silhouettes. These are observations from one room.

Quiver Lab measured two rounds of 12 seconds per setting with four
seconds to settle. The second round below excludes the first use of
each setting. The frame time is the interval between Vulkan presents.
For every 600 presents in steady gameplay, Firefly reported 300 new
pairs and 300 repeats. Pair rates therefore equal half the present
rates. No generated frames are included.

| DLSS mode and preset | Presents/s | New pairs/s | 99th percentile present interval |
| --- | ---: | ---: | ---: |
| Quality M | 107.12 | 53.56 | 11.32 ms |
| Quality K | 115.41 | 57.70 | 10.77 ms |
| Performance M | 120.00 | 60.00 | 8.43 ms |
| DLAA M | 70.32 | 35.16 | 16.28 ms |

The first live switch to Quality K took 9.44 seconds from the engine
reconfiguration request to creation of both eye features. The same
transition took 53 ms the second time. Choose the preset before playing
and let initialization finish at the title.

To repeat, start in DLAA M and let the view settle in the bedroom. Each
variant changes at least one value so Quiver can observe the reload.

```bash
lab bench firefly --frames --rounds 2 --samples 0 --settle 4 --window 12 \
  --variant 'QualityM=mod:[dlss]scale=3;mod:[dlss]model=13' \
  --variant 'QualityK=mod:[dlss]scale=3;mod:[dlss]model=11' \
  --variant 'PerformanceM=mod:[dlss]scale=1;mod:[dlss]model=13' \
  --variant 'DLAAM=mod:[dlss]scale=6;mod:[dlss]model=13'
```

The SDK reported 30 live controls, six metrics and separate DLSS histories.
The initial DLAA M bedroom view had 282 matched patches. The 5th,
50th and 95th percentiles were −5, 0 and +15 packed pixels. On 243
patches with a reliable vertical match, the 95th percentile vertical
error was one pixel. Switching through mono, depth and independent
cameras succeeded. A fresh capture after restoring cameras measured
−4.94 / +0.09 / +15.34 pixels with `tests/disparity.py`. Swapping eyes
live reversed this to −18.22 / −0.36 / +4.92 pixels. The character's
idle animation continued between captures. After restoring normal eye
order and walking with Quality K, the interaction marker's offset was
−0.97 pixels horizontally and +0.15 vertically. The pause menu's
**Options** label aligned exactly.

## Independent cameras with frame generation

The 0.6.0 development build ran both cameras at 3840×2160 SDR with
DLAA preset K on the RTX 5090. The game used fixed DLSS Quality with
its own frame generation off. The mod used a separate DLSS-G feature
per eye and overlapped the final presentation wait with game rendering
at 3× and above. The scene was the same Hometown bedroom, with
separation 0.006, convergence 3, film grain and motion blur zero.

Quiver Sight recorded the intervals between final Vulkan presents
without saving pictures during each timed window. The lab display
was set to 240 Hz and VSync was off. These rates describe the game's
output in the lab. Actual monitor scan-out and input latency were
outside this test.

| Multiplier | Cap | Sample | New pairs/s | Presents/s | 99th percentile interval |
| --- | --- | ---: | ---: | ---: | ---: |
| 2× | None | 15 s | 34.44 | 68.87 | 15.88 ms |
| 3× | None | 16 s | 34.60 | 103.81 | 10.90 ms |
| 4× | None | 30 s | 31.86 | 127.45 | 11.49 ms |
| 4× | 165 Hz | 16 s | 31.94 | 127.74 | 11.12 ms |

The SDK confirmed the requested multiplier in all four windows.
Pair rates use the measured output rate divided by the multiplier.
The uncapped 4× trace also confirmed 956 real pairs, 2,868 interpolated
pairs and separate DLAA and generation histories. During a separate
horizontal pan, 16 tagged Vulkan presents showed the three intermediate
positions in both eyes. See the [capture checks](../research/pairs/README.md)
for the procedure.

On the same launch, changes from 4× to 3× to off and back to 4×
worked during movement. Short 5× and 6× checks reached their requested
ratios. Returning to 2× and changing the render resolution from DLAA
to 75% gave 2880×1624 inputs. Returning to DLAA restored 3840×2160.
In another launch with VSync on in the game, the launch override
`dxgi.syncInterval = 0` allowed 2× at the title and 4× in the bedroom.
The game's saved VSync preference stayed on.

### Release verification at 165 Hz

We tested the updated runtime from [commit dc2a363](https://github.com/AndrewGaspar/firefly/commit/dc2a363)
with `dxgi.dll` SHA-256
`e62ba838b62b1ef4347aa8be6136cd9182e417f86ad053df2616087e11fc1a95`.
The 3840×2160 SDR profile used independent cameras, DLAA K, 4×
generation, a 165 Hz cap and Quiver's VSync-off launch override.

* In the traced run, swapping eyes, switching to mono and back,
  and switching from 4× to 3× to off and back to 4× all worked live.
  Switching between DLAA, Quality and 75% produced two pairs whose
  eyes had different input sizes. The compositor held the previous
  complete pair both times. Changing the game's display resolution to
  2560×1440 and back to 3840×2160 rebuilt both eyes and restored 4×.
* We restarted without diagnostic flags. Hometown averaged 127.05
  presents/s (31.76 new pairs/s) over 30 seconds with an 11.71 ms
  99th percentile interval. From pause, loading **Complete** in the
  lab and opening **The Last of Us → Chapters → Bill's Town** let us
  start the first section on Moderate. Across 24 seconds outdoors we
  measured 128.74 presents/s (32.19 new pairs/s) and a 9.27 ms
  99th percentile interval. A separate 16-present pan showed
  motion between every frame and a 95th percentile vertical difference
  of at most one pixel on unambiguous matches in each frame.
