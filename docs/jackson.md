# Jackson lab notes

## Part II startup on RTX 5090

The failure was on Part II Remastered 1.6.10721.0105, NVIDIA 620.85.02
and Steam's Proton Experimental 11.0 build 20261221. The symptom was
`DXGI_ERROR_DEVICE_REMOVED` shortly after renderer initialization. The
kernel logged NVIDIA Xid 109 (context switch timeout) for `tlou-ii.exe`
and later Xid 31 (GPU memory fault). The game still reported over 20 GB
of video memory available.

For this configuration, test the descriptor buffer path with
`VKD3D_CONFIG=no_descriptor_heap`. This takes effect when the D3D12 device
is created. Restart the game after changing it. In a lab run with
`VKD3D_DEBUG=info`, check `vkd3d.log` for `VK_EXT_descriptor_buffer`
and the absence of `VK_EXT_descriptor_heap enabled`.

If Steam starts the game through `quiver steam-run`, use Quiver on the
gaming machine. Check for existing flags first and preserve them in a
comma-separated list. When the variable was previously unset, these
commands set the workaround and undo it, respectively.

```sh
quiver set steam:2531310 env.VKD3D_CONFIG=no_descriptor_heap
quiver set steam:2531310 env.VKD3D_CONFIG=
```

## Chapter checks

On a completed original playthrough, **Story → Original → Chapters** offers
the whole campaign, including the separate Seattle days. For an outdoor
scene use **Jackson → Patrol**. Select a difficulty and confirm Start.
Chapter select writes a new autosave. Use a lab fixture and restore the
completed save between tests.

The Steam lab starts from a fresh prefix. With the game stopped, import
the corresponding Steam prefix's
`drive_c/users/steamuser/Documents/The Last of Us Part II/<SteamID>/savedata`
folder via `quiver lab fixture import`. Specify the same prefix-relative
path with `--into` and use `quiver lab fixture install`. Keep the fixture
private. The lab can display a PlayStation PC SDK missing-runtime dialog
on startup. Confirm it with Return to continue to the offline story.
