# Build and verify both mods

Build on x86-64 Linux with Bash, curl, GNU tar and coreutils, CMake 3.24 or later, Ninja, and a MinGW-w64 x86-64 GCC toolchain with C++20 support. The package checker uses Python 3.11 or later and MinGW binutils. You can build without a Windows installation, a GPU, Quiver, or either game.

```sh
scripts/build
scripts/check-package
```

Use `scripts/build firefly` or `scripts/build jackson` to build one mod. Pass the same name to `scripts/check-package`. The checker verifies the mod and game identifiers, settings path, native DXGI override, file lists, agreement between the two package formats, DLL architecture, exports and runtime dependencies.

| Output | Purpose |
| --- | --- |
| `build/firefly/package` | Installable Quiver mod for Part I |
| `build/jackson/package` | Installable Quiver mod for Part II Remastered |
| `build/firefly/mod` and `build/jackson/mod` | Flat overlays for `quiver lab launch --mod` |

## Optional NVIDIA runtime overrides

The default build leaves the game's DLSS DLLs in place. To test the pinned NVIDIA 310.9.16 release, use a separate build.

```sh
scripts/build --latest-dlss
scripts/check-package --latest-dlss
```

These outputs live in `build-latest/` with the same layout. Both include NVIDIA's Super Resolution and Frame Generation DLLs. The presence of a DLL alone does not indicate that a feature works in a particular game. The switch selects the version pinned in `scripts/fetch-dlss`. If you have that SDK locally, set `DLSS_SDK` to its root to copy the DLLs from it. Keep these binaries local and review NVIDIA's terms before redistribution.

## Quiver

Run the following on a machine with Quiver and the corresponding games installed. The first two commands lint the settings against the generated INI files. The last two add the mods to your Quiver library. Choose the new mod in the appropriate game profile.

```sh
quiver mods steam:1888930 options lint build/firefly/package
quiver mods steam:2531310 options lint build/jackson/package
quiver mods steam:1888930 install build/firefly/package
quiver mods steam:2531310 install build/jackson/package
```

To test the optional runtimes, substitute `build-latest` for `build`. In the lab, use the flat overlay with a native-first DXGI override on your own running instance. For example, with a Part I instance named `firefly`:

```sh
quiver lab edit firefly dll.dxgi=n,b
quiver lab launch firefly --mod build/firefly/mod --wait frame
```

Build outputs are regenerated. Keep customized lab configurations in a separate copy of the overlay.

## Dependency provenance

- `scripts/build` runs `scripts/fetch-deps` to download MinHook 1.3.4 and the Linux DirectX Shader Compiler 1.10.2611. The script checks SHA-256 before extraction into `build/deps/`, shared by both builds. DXC compiles the shaders into the DLL. MinHook is statically linked and its license is included in each package.
- `third_party/quiver_mod.h` is the 0BSD SDK header from Quiver commit `3823aed6c2153be53b82c907da61940bb1090421`. Its license appears in the header.
