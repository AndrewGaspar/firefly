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

A candidate stereo capture point is immediately after this stencil copy.
Read plane zero from the same source while the game still owns it in
COPY_SOURCE. Do not sample plane one itself as depth. Distinguish the two
D32S8 resources by the destination flags, full display dimensions and both
subresource indices. The repeated copy increases bandwidth but avoids a
CPU ordering assumption between recording workers. A production path
would need an explicit signal for switching to DLSS and for render scales
other than 100%, along with validated camera constants.

## Part I capture experiment

Use a separate Firefly lab proxy for this experiment. The census above
and the capture experiment both hook CopyTextureRegion and cannot be
compiled together.

```sh
cmake -S . -B build-native-check -G Ninja --toolchain cmake/mingw-w64.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-DQUIVER_NATIVE_DEPTH
cmake --build build-native-check --target firefly
```

Start an isolated Quiver Lab run with `env.QUIVER_NATIVE_DEPTH=1` and
a 1920×1080 SDR display. Set `stereo.enabled=1` and leave `dlaa`, `scale`,
`model`, `mfg` and `prepare_mfg` at zero. Start the game with its default
AA, 100% render scale, upscaling off and frame generation off. Keep those
choices fixed. Check for `Native depth candidate` followed by
`format=20 state=0x800` and compare the frame counts with stereo activity.

The copy predicate assumes the observed all-subresources transition still
holds. It cannot independently prove that plane zero is readable or that a
full-size allocation contains a full-size viewport. The guard checks for a
recognized executable, disabled frame generation and recent DLSS activity.
It cannot predict which AA path the next worker list will take. Changing AA
mid-run could mix depth sources. The prototype assumes standard depth,
near 0.24 and far 5000, even in shots with a shorter far plane.

The initial run 27 prototype used 1080p SDR with the latest-DLSS proxy and
DLSS inactive. The title yielded 280 matches, median disparity +11.899 px
and prompt centroid difference (+0.029, +0.007) px. Hometown yielded 244
matches, p05/median/p95 −4.914/+0.133/+12.865 px, with vertical p95 of 1 px.
One steady gameplay interval had 1,200 copies and 600 fresh depth frames in
600 presents. Loading sections without the copy retained flat stereo.
The stricter display and DLSS guards were added after this run. This path
is excluded from normal builds.
