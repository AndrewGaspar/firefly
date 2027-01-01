# Rendering integration

The Steam executables import `CreateDXGIFactory2`. The local DXGI proxy forwards
to the system directory and installs hooks only in the matching game executable.
An installer, launcher or crash reporter that finds the same DLL only sees the
forwarded exports.

| Game | Streamline | App API | Depth observed at DLSS evaluation |
| --- | --- | --- | --- |
| Part I | 1.4.7 | The game's own GetProcAddress lookups | Legacy depth tag, D32 float + S8, COMMON |
| Part II | 2.7.2 | The game's own Streamline imports | Local depth tag, D32 float + S8, NON_PIXEL_SHADER_RESOURCE |

Both use the DLSS feature on viewport 0. A global tag is consumed once at
evaluation. A local tag takes priority and a volatile tag must be copied at the
tag call. The renderer receives the tagged extent and the near, far and depth
direction from the same viewport. The shader should tolerate a missing depth
tag, as movies and some loading screens have no DLSS evaluation.

The D3D12 command queue passed to DXGI is retained as private data on the
swapchain. Create private resources using **the queue's device**. The command
list passed to Streamline can be a wrapper whose address differs from the list
DXGI's queue executes. In the lab, the first evaluations mark the command list
with private data so the queue hook can identify the actual submission. In
both games the first scene lists reached the presentation queue. In Part II the
first evaluation can precede the first presentation. Creating the renderer
from this evaluation list stalled one startup with stereo enabled. Acquiring
the device from the queue at swapchain creation allowed stereo from launch.

## Game settings

The render job copies display settings into a frame-local object. The hook
verifies the PE timestamp, image size, call sequence and copy constructor, then
checks the specific caller, source and destination at runtime. Other invocations
of the same constructor, including menu settings copies, pass through unchanged.
A negative option value leaves the game's current value in the render copy.
An unknown executable disables the override.

| Field | Part I | Part II |
| --- | --- | --- |
| Settings pointer in frame | 0x13770 | 0x13548 |
| Chromatic aberration | 0x258 | 0x248 |
| Film grain | 0x25c | 0x24c |
| Lens dirt | 0x260 | 0x250 |

A lab verification should see `Graphics snapshot hook: MH_OK`, a first
snapshot and a later snapshot. After changing a slider, check the original and
overridden values in the next snapshot log. Setting the control back to the
game's value should immediately restore the original number.

## Part I flip chain experiment

The splash screen uses GetCurrentBackBufferIndex. Gameplay selects a texture
by frame number modulo three in the tested build. Extra presentations can
rotate DXGI to a different image from the one the engine writes. A 4×
multiplier happens to add one complete rotation.

For a dedicated lab run with the optional DLSS runtimes, set
`env.FIREFLY_FG_PROXY=1` on the instance **before launch**. Start in mono
with frame generation off. Check the first three virtual frames, the acquired
mask (0x7 means all three images), then check movement and transitions. The
game receives three committed textures through GetBuffer. Before presentation
the mod copies the logical image to DXGI's actual current buffer on the direct
queue. Internal buffer requests access the physical images. Only the final
successful game presentation advances the logical index. A resize discards
the virtual chain after its copies finish.

At 1920×1080 on the RTX 5090 the first three virtual indices followed the
physical indices through splash and menu. After enabling 2× in the intro
the log showed logical buffer 2 copied into physical buffer 1. Live switches
through 6× and back to disabled preserved movement and the pause screen.
These checks verify the engine's buffer rotation. See the [DLSS test
notes](dlss.md) for generation counts and pacing limitations.

This path is disabled outside Quiver Lab. Remove the instance override with
`quiver lab edit INSTANCE env.FIREFLY_FG_PROXY=` before other experiments.
