# Firefly lab notes

The Steam version tested was 1.1.5.0. Use your own licensed installation and a
private [Quiver](https://github.com/AndrewGaspar/quiver) lab. The commands here
run on the game host. Steam must already be running for Quiver's Steam barrier.
Use a unique lab name and leave other instances alone.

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

Build the mod and use a private copy of the mod directory to change its INI.
The tested profile uses NVIDIA DLSS Super Resolution, Quality, with frame
generation off in **Options → Display**. At 1920×1080 the unmodified game
reported 1280×720 rendered. Enable stereo in the copy's `firefly.ini`.

```bash
lab launch firefly --mod build/firefly/mod --wait frame --bg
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

```bash
lab shot firefly /tmp/first.png
lab set firefly 'mod:[stereo]swap_eyes=1' --wait
lab shot firefly /tmp/swapped.png
lab set firefly 'mod:[stereo]enabled=0' 'mod:[stereo]swap_eyes=0' --wait
lab shot firefly /tmp/mono.png
lab set firefly 'mod:[stereo]enabled=1' 'mod:[stereo]separation=0.012' \
    'mod:[stereo]convergence=2' --wait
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

A 3840×2160 lab test using DLAA and preset K measured 248 matches in
the bedroom. Horizontal 5th, median and 95th percentiles were −13.3,
+0.2 and +26.7 pixels per 1920-pixel eye. After swapping eyes these
were −26.3, −0.7 and +10.1 pixels. Both captures had 95th-percentile
vertical offset of one pixel. Mono gave 30 matches and a full-width view.
These checks cover the game output in the lab, without testing display
hardware or comfort. The effect is depth reprojection, so occluded surfaces
and reflections can appear wrong. Menus and subtitles need visual review.

## Check HUD alignment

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

## Preset M at 4K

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
