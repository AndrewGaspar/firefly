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

## Two buffer rotations

Part I normally uses three images. Part II uses two on the measured
swapchain. A generated presentation advances DXGI's current image while the
game stays on the same render. A held left view advances the game while
DXGI keeps displaying the previous complete pair. Each therefore needs
its own buffer index.

For the optional direct NGX path, select `prepare_mfg=1` under `[dlss]`
before launching a build with the updated DLSS runtimes. The mod creates
all logical images before returning the first one to the game. The game
receives these textures through `GetBuffer` and sees the logical index
through `GetCurrentBackBufferIndex`. Internal presentation code sees the
physical buffers. A resize drains generation and releases the virtual
chain after its queued copies finish.

Private neural builds reserve the logical images at startup even with
`prepare_mfg=0`. This keeps the last enhanced pair visible while the
game renders the next left eye. Without the separate index, alternating
left and right calls could show the original and enhanced versions of
the same pair. Direct frame generation still requires `prepare_mfg=1`.
If allocation fails before the game receives a virtual image, standalone
mono inference can use the physical surface. Camera inference waits for
both eyes and a working virtual chain.

A game can write another buffer than the reported index. The compositor
identifies the logical image at the game's final transition to PRESENT.
It ignores the mod's own copy lists. The marker and image travel together
on the direct queue. Capture remains in camera order even if the player
swaps the displayed eyes.

| Event | Logical rotation | Physical rotation |
| --- | --- | --- |
| Startup, invalid pair or unpaired render | Once on success | Normal game presentation |
| New left view while a prior complete pair is visible | Once | Held on compatible virtual chains |
| New right view completing a pair | Once on success | One per generated pair, then one for the real pair |
| DXGI test | None | None |

Generating stereo requires all logical images to have been acquired, a
successful blit, a fresh pair, and matching guide and camera identities
from both eyes. An unknown camera token cannot borrow a neighboring
eye's projection. A repeated pair may remain visible but never seeds a
new generated output. Mono generation and depth stereo cannot supply
the independent pair input.

In the lab, start with `mfg=1` and the game's frame generation disabled.
Check the acquisition mask (`0x7` in Part I and `0x3` in Part II).
With `QUIVER_PAIR_TRACE=1`, verify that a repeat with `held=1` alternates
with a complete pair with `held=0` during continuous play. When testing an active
multiplier, compare each `MFG generated` entry with its eventual
`MFG real` pair ID. Their performance counter values measure presentation
calls. Display scanout must be measured separately.

### Stereo frame pacing

The game renders two independent views per simulation step. Only the
complete packed pair starts generation. The host keeps its original
simulation and input markers. Generated outputs add physical DXGI calls
inside that presentation sequence without advancing the game clock.

The pacer measures recent complete pair intervals before the first
generated flip. It rejects isolated timing spikes with a three-sample
median, smooths over successive pairs and budgets 97% of the estimate
across the requested multiplier. That small margin lets the next game
frame arrive early. A nonzero `mfg_hz` additionally limits physical
calls per second. Loading gaps, interrupted flips and changes of
multiplier restart the timing estimate.

For camera stereo at 3× and above, the last physical flip can overlap
rendering the next virtual left eye. The game thread submits the complete
packed image and all queue fences before scheduling that one flip. The
worker retains the chain and calls the original DXGI Present. No worker
is needed at 2×. In the isolated lab, set `QUIVER_MFG_ASYNC=0` before
launch to compare the fully synchronous path.

The next physical image access, resize or color-space change waits for
the prior real flip. A scheduling failure falls back to synchronous
presentation. The next Present reports any deferred failure. A 500 ms
wait timeout returns `DXGI_ERROR_WAS_STILL_DRAWING` and retains the
outstanding job until it finishes. Any of these errors disables further
deferrals for that process.

For a steady, unpaused trace with 2× enabled, select consecutive pairs
after history warm-up and compare timing across slots.

```sh
python3 tests/mfg_trace.py game.log --first 1700 --last 2400 --multiplier 2 --simulation
```

`slot_median_ms` covers the previous real flip to the first generated
one, each subsequent generated flip, and the return to real. Compare
`game_ms` to `wall_ms` over several seconds of ordinary gameplay.
The simulation and presentation jobs overlap, so their interval
boundaries need not coincide exactly. The checker rejects a right eye
whose clock advances independently. Measure the final presentation
layer separately with [the sustained pacing test](stereo-test-plan.md#sustained-pacing).

### Earlier mono testing

At 1920×1080 on the RTX 5090 the first three virtual indices followed the
physical indices through splash and menu. After enabling 2× in the intro
the log showed logical buffer 2 copied into physical buffer 1. Live switches
through 6× and back to disabled preserved movement and the pause screen.
These checks verify the engine's buffer rotation. See the [DLSS test
notes](dlss.md) for generation counts and pacing limitations.

The Part I lab override `env.FIREFLY_FG_PROXY=1` can also activate this path. Remove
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
