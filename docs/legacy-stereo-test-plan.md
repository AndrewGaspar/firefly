# Stereo release checks

Use the isolated Quiver Lab saves. Keep real saves and all captured images
private. Test with the two games separately for GPU timing. The actual
display check also needs a person using the target stereo display.

Start at 3840×2160, SDR, 16:9 with DLSS on and native frame generation off.
In Quiver enable half side-by-side, HUD protection, separation 0.020,
convergence 3, maximum crossed disparity 0.020, normal eye order. Record
the mod revision, game build, DLSS mode, display size, active depth extent,
model and camera settings. Repeat at 1920×1080 with DLSS Quality to
exercise a smaller input texture.

| Test | What to look for |
| --- | --- |
| Splash, intro movie, menu, chapter load | Without tagged depth, both halves should be the same image. A 3D menu background should regain depth immediately. Check for remnants of the previous scene on the first frame after a cut. |
| Title, pause, settings and subtitles | Toggle HUD protection off and on. On the supported SDR path the protected title, button prompts and subtitles should line up between eyes while the background retains disparity. Look for ghosts on the opposite side of text and for transparency on dark panels. |
| Part I prologue | Check the cup, sofa, hands, hair and focus changes. Compare the same view with motion blur and depth of field disabled. Check for a single flash of mono during sustained 3D shots. |
| Part I Hometown | At the bedroom checkpoint examine both sleeves against the door, the lamp at the outer edge and the reflection in the mirror. Rotate to the door, walk forward, stop at the E prompt and interact. Check the shelf during the pan. |
| Part II Patrol | Hold the view behind the horse, then ride forward and pan across the stream. Check the rifle, horse legs, snow against tree branches, thin foliage and both sides of the packed seam. |
| Live transitions | Toggle swap, separation through zero, convergence, near limit, HUD protection and camera settings. Resize during a stationary shot. Re-enable stereo and check that the first frame has current colour. |
| Other display paths | Switch to HDR or a non-16:9 aspect ratio. The unverified UI path should disengage. Confirm normal scene reprojection and colour against mono. Return to SDR. |
| Missing depth | Disable DLSS in the game. Expect flat packing until a fresh depth tag returns. Re-enable DLSS, then compare a stationary foreground and background. |

For a reproducible numerical check run
`tests/disparity.py normal.png --edges --swapped swapped.png --mono mono.png`.
Use [the stereo guide](stereo.md) to interpret match counts and edge rows.
Record the 5th, median and 95th percentile disparities, vertical error and
the four repeated-row fractions. Mono images and uniform menus make poor
correspondence tests. Check actual HUD regions separately against both
halves. A good global match count can hide a displaced subtitle.

Inspect `stereo: HSBS` intervals after loading and on both sides of a cut.
Allow four frames for readback. On sustained DLSS gameplay, investigate
intermittent missing depth flags even if packed output continues. A HUD
flag indicates a fresh background copy, which can also occur during a
flat load. A full-screen movie can have neither scene depth nor a separate
interface. If tags disappear, duplicating the same frame is preferable to
applying the previous camera's depth.

## Known limitations to distinguish

* Hometown's reflection inherits depth from the mirror surface. A single
  source camera cannot supply the hidden room from the other viewpoint.
* Focus blur and moving hair can extend beyond a depth edge. Motion blur
  can soften the shelf during the Hometown turn in both eyes.
* A foreground silhouette can reveal a horizontal gap. Check the fill for
  stretched columns and reversed nearby detail, especially the left edge
  of the sleeve in Hometown. A fix for the outer edges alone cannot
  address these interior gaps.
* In the moving Patrol capture from run 9 the inner and outer edges had
  no repeated rows. There were 350 matched patches with −1.76 / −1.43 /
  −0.26% disparity. A screenshot cannot rule out temporal flicker. Watch
  the rifle and high-contrast branches through several frames.
