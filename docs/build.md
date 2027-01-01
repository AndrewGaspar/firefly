# Build and verify both mods

Build on x86-64 Linux with Bash, curl, GNU tar and coreutils, CMake 3.24 or later, Ninja, and a MinGW-w64 x86-64 GCC toolchain with C++20 support. The package checker uses Python 3.11 or later and MinGW binutils. You can build without a Windows installation, a GPU, Quiver, or either game.

```sh
scripts/build
scripts/check-package
```

Use `scripts/build firefly` or `scripts/build jackson` to build one mod. Pass the same name to `scripts/check-package`. The checker verifies mod and game identifiers, the native DXGI override, DLL architecture, exports and runtime dependencies. It checks that both package formats agree and that the Quiver pages, schema and INI defaults match. It also verifies the DLSS Tweaks mappings and which changes require a restart for each variant.

Rebuilding refreshes `mod/` and `package/`. The build moves unexpected files to a nearby `stale-*` directory and reports its location. Keep your own overrides in a separate copy.

| Output | Purpose |
| --- | --- |
| `build/firefly/package` | Installable Quiver mod for Part I |
| `build/jackson/package` | Installable Quiver mod for Part II Remastered |
| `build/firefly/mod` and `build/jackson/mod` | Flat overlays for `quiver lab launch --mod` |

## Local tests

Run `scripts/test` to build and check both stock packages and exercise the projection math and DLSS controls with a native C++20 compiler. Use `scripts/test --wine` to also check MinHook trampolines, the Windows SDK and configuration reloads for both runtime variants in a temporary Wine prefix. These checks require no game, GPU, or NVIDIA runtime download.

After building Firefly with updated DLSS and Jackson with updated Streamline below, use `tests/providers` to check live Tweaks routing. This optional test uses local `quiver` and `quiverd` executables, a temporary game fixture and a simulated mod connection.

## Optional NVIDIA runtime overrides

The default build leaves the game's DLSS DLLs in place. To test the pinned NVIDIA 310.9.16 release, use a separate build.

```sh
scripts/build --latest-dlss
scripts/check-package --latest-dlss
```

These outputs live in `build-latest/` with the same layout. Both include NVIDIA's Super Resolution and Frame Generation DLLs. The presence of a DLL alone does not indicate that a feature works in a particular game. The switch selects the version pinned in `scripts/fetch-dlss`. If you have that SDK locally, set `DLSS_SDK` to its root to copy the DLLs from it. Keep these binaries local and review NVIDIA's terms before redistribution.

### Optional Streamline build for Jackson

To test Part II with [Streamline 2.14.16](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16), install `unzip` and use both flags.

```sh
scripts/build --latest-dlss --streamline jackson
scripts/check-package --latest-dlss --streamline jackson
```

This produces `build-sl214/jackson/mod` and `build-sl214/jackson/package`. Stock and `--latest-dlss` builds continue to use the game's own Streamline version. Part I uses a different API and does not support this option.

The build checks the original SDK ZIP, then extracts six matching release DLLs and four license notices. Set `STREAMLINE_ARCHIVE` to an existing SDK ZIP to skip downloading it. The package checker compares both layouts and verifies each NVIDIA runtime, plugin and notice against its pinned SHA-256 digest offline. The installable package keeps the notices outside the game overlay. Keep these experimental packages private. When testing alongside an existing version, use a distinct Quiver version label such as `0.2.0-sl214` and `--no-update`.

### Private neural rendering builds

The [neural rendering experiment](dlss.md#dlss-5-lab-experiment) requires your own compatible runtime and permission to use it. The build accepts the unmodified RTX Remix 1.6.1 library and verifies its SHA-256 digest before staging it. It never downloads that library. Set `DLSSNR_LIBRARY` to its absolute path in the shell. Keep that location private.

For an isolated build, run these commands at the repository root. They export the current commit to a private directory outside the checkout and produce the two configurations used by the [private profiles](install.md#add-a-private-dlss-5-profile).

```sh
: "${DLSSNR_LIBRARY:?Set this to your compatible local library first}"
export DLSSNR_LIBRARY
umask 077
private_build=$(mktemp -d "$HOME/quiver-private.XXXXXXXX")
git archive HEAD | tar -xf - -C "$private_build"
cd "$private_build"
scripts/build --latest-dlss --neural firefly
scripts/check-package --latest-dlss --neural firefly
scripts/build --latest-dlss --streamline --neural jackson
scripts/check-package --latest-dlss --streamline --neural jackson
```

The checker verifies both staged copies, the eight live DLSS 5 controls and their defaults. Keep the build directory, library and packages private. The ordinary builds omit the neural rendering library, blend shader and DLSS 5 controls. For Jackson with the game's own Streamline, omit `--streamline` from both Jackson commands and use `build-neural/jackson/`.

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
- CMake checks the original [MinHook 1.3.4 trampoline source](https://github.com/TsudaKageyu/minhook/blob/v1.3.4/src/trampoline.c) and generates a local copy with one condition changed. Both camera shake routines use a VEX instruction immediately after their six-byte prologue. MinHook's decoder rejects its `0xc5` prefix even when MinHook only needs to jump back there. The generated copy allows that prefix once enough whole instructions have been copied. It still rejects unsupported instructions within the copied bytes. The original source and its license notice stay intact.
- `third_party/quiver_mod.h` is the 0BSD SDK header from Quiver commit `3823aed6c2153be53b82c907da61940bb1090421`. Its license appears in the header.
