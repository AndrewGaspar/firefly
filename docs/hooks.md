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

The same queue hook tracks guide submission for optional frame generation
and neural rendering. Part II forwards the local motion and depth tags from
one evaluation and accounts for the missing legacy camera pause flag. The
swapchain starts in SDR. Successful `SetColorSpace1` calls update the HUD
and NGX paths. FSR frame generation suspends stereo. When either stereo is
off or separation is zero, the renderer still retires pending stereo work.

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
`prepare_mfg=1` under `[dlss]` in `firefly.ini` **before launch**. Start in mono
with frame generation off. Check the first three virtual frames, the acquired
mask (0x7 means all three images), then check movement and transitions. The
game receives three committed textures through GetBuffer. Before presentation
the mod copies the logical image to DXGI's actual current buffer on the direct
queue. Internal buffer requests access the physical images. Only the final
successful game presentation advances the logical index. A resize discards
the virtual chain after its copies finish. Generation waits until all three
images have been acquired and the current copy has succeeded. During stereo
the logical image still reaches DXGI, then stereo packs both eyes into that
physical buffer while generation stays suspended.

At 1920×1080 on the RTX 5090 the first three virtual indices followed the
physical indices through splash and menu. After enabling 2× in the intro
the log showed logical buffer 2 copied into physical buffer 1. Live switches
through 6× and back to disabled preserved movement and the pause screen.
These checks verify the engine's buffer rotation. See the [DLSS test
notes](dlss.md) for generation counts and pacing limitations.

The lab override `env.FIREFLY_FG_PROXY=1` can also activate this path. Remove
it with `quiver lab edit INSTANCE env.FIREFLY_FG_PROXY=` and turn off
`prepare_mfg` before testing normal buffer behavior on a new launch.

### Choosing the presentation rate

For mono frame generation, start with the active display rate. The
[Odyssey 3D G90XF](https://www.samsung.com/uk/support/displays/how-to-use-3d-on-the-odyssey-3d-gaming-monitor/)
supports 165 Hz. At that rate, a cap of 165 presentations per second leaves
82.5, 55 or 41.25 real frames per second at 2×, 3× or 4× respectively. Start
with 2× for responsiveness. At 120 Hz, use 120 as the target instead. The
240 Hz probe measured submission timing in the lab. It cannot establish
monitor cadence. With [DXGI sync interval zero](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-present),
newer frames can displace queued images before they reach the screen.
