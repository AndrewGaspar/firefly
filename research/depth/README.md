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
