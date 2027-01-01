# Build and verify both mods

Build on x86-64 Linux with Bash, curl, GNU tar and coreutils, CMake 3.24 or later, Ninja, and a MinGW-w64 x86-64 GCC toolchain with C++20 support. The package checker uses Python 3.11 or later and MinGW binutils. You can build without a Windows installation, a GPU, Quiver, or either game.

```sh
scripts/build
scripts/check-package
```

Use `scripts/build firefly` or `scripts/build jackson` to build one mod. Pass the same name to `scripts/check-package`. The checker verifies mod and game identifiers, the native DXGI override, DLL architecture, exports and runtime dependencies. It checks that both package formats agree and that the Quiver pages, schema and INI defaults match.

| Output | Purpose |
| --- | --- |
| `build/firefly/package` | Installable Quiver mod for Part I |
| `build/jackson/package` | Installable Quiver mod for Part II Remastered |
| `build/firefly/mod` and `build/jackson/mod` | Flat overlays for `quiver lab launch --mod` |

## Local tests

Run `scripts/test` to build and check both stock packages and exercise the projection math and DLSS controls with a native C++20 compiler. Use `scripts/test --wine` to also exercise the Windows SDK and configuration reloads for both runtime variants in a temporary Wine prefix. These checks require no game, GPU, or NVIDIA runtime download.

## Optional NVIDIA runtime overrides

The default build leaves the game's DLSS DLLs in place. To test the pinned NVIDIA 310.9.16 release, use a separate build.

```sh
scripts/build --latest-dlss
scripts/check-package --latest-dlss
```

These outputs live in `build-latest/` with the same layout. Both include NVIDIA's Super Resolution and Frame Generation DLLs. The presence of a DLL alone does not indicate that a feature works in a particular game. The switch selects the version pinned in `scripts/fetch-dlss`. If you have that SDK locally, set `DLSS_SDK` to its root to copy the DLLs from it. Keep these binaries local and review NVIDIA's terms before redistribution.

## Quiver

Quiver can lint the generated settings against the INI files on a machine where the games are installed.

```sh
quiver mods steam:1888930 options lint build/firefly/package
quiver mods steam:2531310 options lint build/jackson/package
```

See [Install a stereo profile](install.md) for installation, activation and returning to Vanilla.

In the lab, use the flat overlay with a native-first DXGI override on your own running instance. The following commands assume a Part I instance named `firefly`.

```sh
quiver lab edit firefly dll.dxgi=n,b
quiver lab launch firefly --mod build/firefly/mod --wait frame
```

Build outputs are regenerated. Keep customized lab configurations in a separate copy of the overlay.

## Dependency provenance

- `scripts/build` runs `scripts/fetch-deps` to download MinHook 1.3.4 and the Linux DirectX Shader Compiler 1.10.2611. The script checks SHA-256 before extraction into `build/deps/`, shared by both builds. DXC compiles the shaders into the DLL. MinHook is statically linked and its license is included in each package.
- `third_party/quiver_mod.h` is the 0BSD SDK header from Quiver commit `3823aed6c2153be53b82c907da61940bb1090421`. Its license appears in the header.
