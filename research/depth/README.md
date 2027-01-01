# Native depth census

The stereo compositor can only use fresh scene depth. The normal build
copies a tagged resource at DLSS evaluation. This probe compares the
resource lifetime with and without DLSS, to identify a possible capture
point for native TAA. It records metadata only and never injects an
additional copy or modifies a barrier.

After preparing the build dependencies, compile a separate proxy.

```sh
cmake -S . -B build-depth -G Ninja --toolchain cmake/mingw-w64.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-DQUIVER_DEPTH_PROBE
cmake --build build-depth --target firefly
```

In Quiver Lab enable stereo, disable HUD protection and set
`env.QUIVER_DEPTH_PROBE=1`. Use an isolated install and a 1920×1080
SDR view. Once the UI is steady, create an empty `depth.capture` file
in the active run directory. Each change to its timestamp records four
Present intervals to a numbered `depth-N.tsv` file. Collect comparable
samples with DLAA and with DLSS off. The latter should be flat side by
side on this build. Keep raw traces private.

Run `research/depth/summarize.py path/to/depth-1.tsv` on each sample.
The output groups transitions and copies by texture in observed submission
order. Queue and resource addresses are shortened to the last eight hex
digits. A resource may alternate with another identically shaped one.
Look for a full-size depth image, the matching projection direction, the
queue that consumes the image and an unambiguous barrier at which a copy
would be safe. Equal dimensions alone cannot identify the scene.

The first and last intervals can be partial. Command recording overlaps
Present and a worker can start before tracing begins. A list never seen
in ExecuteCommandLists remains unsubmitted in the report. A Streamline
wrapper can give a DLSS tag a different list identity from the underlying
barriers. The probe logs up to 32,768 events per sample and the mod log
indicates truncation. These diagnostics are compiled out of normal builds.

## Part I trace

The 1080p Part I lab sampled the title with DLAA, switched to the game's
default 100% scaling and AA settings, and collected the same title and
a Hometown checkpoint with DLSS disabled. Run 26 recorded 1,496, 1,448
and 2,166 events respectively. The normal stereo build showed essentially
zero disparity without fresh tags, with 224 matched patches and a median
of 0.001 px in Hometown.

Two rotating full-size D32S8 resources were passed to Streamline while
DLSS was active. Each received depth from a primary surface. Later, the
game copied its stencil plane twice per frame to a companion D32S8 surface
with ALLOW_DEPTH_STENCIL and DENY_SHADER_RESOURCE. All subresources of the
source were in COPY_SOURCE for those operations. The presentation queue
submitted both copies. The same sequence continued without DLSS at the
title and in Hometown, although resource addresses changed.

The initial prototype (commit `d62592c`) used the stencil copy to identify
the rotating resource and copied its depth plane immediately afterwards.
This assumed that both planes remained in COPY_SOURCE. It added two depth
copies per frame.

Run 27 used 1080p SDR with the latest-DLSS proxy and DLSS inactive.
The title yielded 280 matches, median disparity +11.899 px and prompt
centroid difference (+0.029, +0.007) px. Hometown yielded 244 matches,
p05/median/p95 −4.914/+0.133/+12.865 px, with vertical p95 of 1 px.
One steady gameplay interval had 1,200 copies and 600 fresh depth frames in
600 presents. Loading sections without the copy retained flat stereo.
The stricter display and DLSS guards were added after this run.

## Part II trace

Run 18 sampled the Part II menu at 3840×2160 with DLAA (1,616 events)
and with the game's scaling method set to None at 100% (1,568 events).
Patrol at 100% with DLSS off yielded 2,112 events and flat stereo.
Both games showed the same rotating D32S8 resources, identified by DLSS
tags during DLAA and by their copy and barrier sequence without DLSS.

## Capture experiment for both games

The current experiment copies the primary surface earlier in the frame.
It follows the game's own plane-zero read into a rotating D32S8 resource.
Both source and destination must be full-size, single-sample, one mip
and one array layer with only ALLOW_DEPTH_STENCIL. The game has just read
the same plane in COPY_SOURCE, so capture requires no additional barrier
or assumptions about stencil transitions. Our own typeless destination
cannot match this predicate.

The census found one such depth copy on the presentation queue in each of
24 sampled intervals, 12 per game. Patrol has two additional depth copies
from a surface with DENY_SHADER_RESOURCE that this predicate excludes.

Use a separate Quiver Lab proxy. The census above and this experiment
both hook CopyTextureRegion and CopyResource and cannot be compiled together.

```sh
cmake -S . -B build-native-check -G Ninja --toolchain cmake/mingw-w64.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-DQUIVER_NATIVE_DEPTH
cmake --build build-native-check --target firefly jackson
```

Start an isolated run with `env.QUIVER_NATIVE_DEPTH=1` and SDR at
1920×1080 for Part I or 3840×2160 for Part II. Set `stereo.enabled=1`
and leave `dlaa`, `scale`, `model`, `mfg` and `prepare_mfg` at zero.
Start the game with its default AA, 100% render scale, upscaling off
and frame generation off. Keep those choices fixed. Check for
`Native depth candidate` followed by
`format=20 state=0x800` and compare the frame counts with stereo activity.

### Visual checks

Both games ran with the latest-DLSS package, stock Streamline and DLSS
inactive. Disparities are packed pixels measured by `tests/disparity.py`.

| Scene | Matches | p05 / median / p95 | Vertical p95 |
| --- | ---: | ---: | ---: |
| Part I run 32, Hometown | 244 | −5.201 / +0.151 / +10.779 | 0 |
| Part I run 32, moving | 255 | −0.132 / +0.171 / +10.110 | 1 |
| Part II run 20, Patrol | 415 | −34.346 / −26.720 / −5.919 | 0 |
| Part II run 20, moving | 347 | −32.012 / −25.784 / −4.989 | 0 |

Part I showed 600 depth recordings and 600 fresh depth frames in 600
steady gameplay presents, halving the copy count from run 27. The hair
and shirt moved by about +10.4 px in both runs. The bedroom wall moved
by about −2 px. A narrow bright rim was more visible on the lampshade.
Loading sections stayed flat. Two consecutive 600-present intervals in
Patrol each had 600 recordings, 600 fresh depth frames and 600 HUD frames.
Part II separated the rider's back at about −8 px from the trees at
about −33 px. The title prompts in both games
aligned to within 0.04 px horizontally. Use `--hud-crop 20 420 200 90`
on Part I and `--hud-crop 80 360 155 96` on Part II.

### Limits

The game can write additional depth after this copy. Check foreground
edges against the Streamline version. The guard checks for a recognized
executable, disabled frame generation and recent DLSS activity. A full-size
texture may contain a smaller viewport. The detector cannot predict which
AA path the next worker list will take. Changing AA mid-run could mix
depth sources. The prototype assumes standard depth, near 0.24 and far
5000. The far plane can vary. For example, the Patrol camera reported
15000 on restoring DLSS after the test.

This path is excluded from normal builds.
