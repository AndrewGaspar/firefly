# Install a stereo profile

These instructions are for Steam on Linux with a recent Quiver that supports half side-by-side display hints. Steam needs to launch the game through Quiver. Check the hook and the current profile on the machine that runs the game.

```sh
quiver steam hook steam:1888930 status
quiver profiles steam:1888930 list
quiver steam hook steam:2531310 status
quiver profiles steam:2531310 list
```

If Quiver reports the hook is off, enable **Start through Quiver** in the game's Steam launch settings in Quiver. Wait for any pending Steam changes to apply. If the stereo profile already exists, skip to [Select the profile](#select-the-profile).

## Install the package

[Build](build.md) the variant you want. For the optional NVIDIA runtimes, replace `build/` with `build-latest/` below. If you built elsewhere, copy the entire `package/` folder to the gaming machine and run the install command there with its local path. Run just the line for the game you're installing.

```sh
quiver mods steam:1888930 install build/firefly/package
quiver mods steam:2531310 install build/jackson/package
```

The package contains both the mod files and instructions for Quiver. It appears in the game's Mods library. Installation leaves the Steam install directory and the selected profile intact.

The version labels below refer to local **0.9.0 builds from source**. Use the label that matches your installed package. For an existing install, add the new package as a version. To upgrade only the stereo profile, use the commands below after checking that the profile contains just this mod. Setting `mods=` replaces the profile's mod list. The commands assume a build with the [updated runtimes](build.md#optional-nvidia-runtime-overrides).

```sh
quiver mods steam:1888930 version add firefly build-latest/firefly/package --label 0.9.0 --no-update
quiver profiles steam:1888930 set "Firefly Stereo" mods=firefly@0.9.0

quiver mods steam:2531310 version add jackson build-sl214/jackson/package --label 0.9.0 --no-update
quiver profiles steam:2531310 set "Jackson Stereo" mods=jackson@0.9.0
```

Under **Options**, confirm **Independent cameras**, separation `0.006` and convergence `3`. Older profiles can carry a larger separation into the new version. See [rollback instructions](settings.md#return-to-version-030) for the original depth method.

## Create a profile

In the desktop app, open the game's **Mods** page and choose **New profile**. Start from **Blank**, name it **Firefly Stereo** or **Jackson Stereo**, and tick just the corresponding mod. Leave **Its own game settings** unchecked to keep using the game's existing settings files. Choose **Create profile**. In **Options**, leave [Stereo 3D](settings.md#stereo-3d) on **Auto** to follow the display. Choose **Enable** for a viewer that needs a half side-by-side signal even when Quiver cannot detect it. Choose **Disable** for mono. All three choices work during play.

On **0.7.0** use the live **Half side-by-side 3D** toggle. Replace `stereo.enabled=auto` in the commands below with `stereo.enabled=true` on that version. An explicit on or off choice carries over when upgrading to 0.9.0.

The equivalent commands for Part I are

```sh
quiver profiles steam:1888930 create "Firefly Stereo" --blank --shared-settings --mods firefly
quiver mods steam:1888930 options set firefly stereo.enabled=auto --profile "Firefly Stereo" --no-live
quiver mods steam:1888930 plan "Firefly Stereo"
```

For Part II use

```sh
quiver profiles steam:2531310 create "Jackson Stereo" --blank --shared-settings --mods jackson
quiver mods steam:2531310 options set jackson stereo.enabled=auto --profile "Jackson Stereo" --no-live
quiver mods steam:2531310 plan "Jackson Stereo"
```

Check the plan for the expected mod and `dxgi=n,b` override. No launch is needed. These steps leave the current Steam profile selected. The mod options belong to the new profile. In-game settings changes also affect Vanilla when using shared settings.

**Saves are shared.** Both games use their existing Steam Cloud saves in every profile. Creating these profiles leaves saves alone. Starting a game, loading chapters and autosaving can update your real progress. Use a private Quiver lab instance for tests that should be isolated.

## Choose the 3D monitor

On a HypXRland desktop, choose the monitor's **3D** entry under **Play on** for the stereo profile. This gives **Auto** a 3D target even on an Odyssey 3D panel that reports `sr` on the desktop. Automatic placement can open the game on a flat display. For example, if the 3D panel is on DP-1, run the corresponding command below.

```sh
quiver profiles steam:1888930 set "Firefly Stereo" play_on=3d:DP-1
quiver profiles steam:2531310 set "Jackson Stereo" play_on=3d:DP-1
```

**Play on** chooses the monitor and can set a temporary stereo value for that launch. A 2D launch can start in mono even when the profile requests stereo. If a saved **Disable** blocks a 3D launch, choose **Auto** or **Enable** in that profile first. Use `play_on=` to clear the monitor choice.

For [Odyssey head tracking](head-tracking.md), use the **XR** display with eye tracking or leave **3D** selected and enable **Miniature world** for that display. Both use the same panel and half side-by-side format.

Keep the game at the panel's normal resolution. The mod packs two horizontally squeezed views into that frame. With `hypr-tags` enabled in `quiver desktop`, Quiver uses the mod's SDK report to tag the game window `stereo-hsbs`. HypXRland needs a matching half side-by-side window rule. If two squeezed images remain visible, check the game's actual monitor, the window tag, and `quiver sight status` for the reported layout.

## Optional DLSS overrides

From 0.3.0, use **Quiver Tweaks** for supported DLSS controls. Quiver sends these to the mod and omits the corresponding driver overrides. For example, request DLAA with preset M in a Firefly profile using the [updated NVIDIA runtime](build.md#optional-nvidia-runtime-overrides). Check that the resulting plan names Firefly as the provider.

```sh
quiver tweaks set steam:1888930 dlss.sr.scale=dlaa dlss.sr.model=M --profile "Firefly Stereo" --all-displays
quiver tweaks plan steam:1888930 --profile "Firefly Stereo"
```

This sets the profile's defaults across displays. To choose a scale for a specific display, use `--display "Name"` in place of `--all-displays`. Run `quiver displays list` to find the name.

For Jackson use `steam:2531310`, `"Jackson Stereo"` and `jackson`. Explicit choices under **Options** take priority. See [Quiver Tweaks and DLSS](settings.md#quiver-tweaks-and-dlss) for supported values, timing and precedence.

If you upgraded a profile that used the old preset M and Force DLAA workaround, reset those overrides before using Tweaks. Only clear settings you want Tweaks to control. Restart after changing the launch environment.

```sh
quiver profiles steam:1888930 set "Firefly Stereo" env.DXVK_NVAPI_DRS_NGX_DLSS_SR_OVERRIDE=
quiver mods steam:1888930 options set firefly dlss.dlaa= dlss.model= --profile "Firefly Stereo" --no-live
```

**Earlier packages only.** If `quiver tweaks plan` shows a forced driver preset or scale overriding your mod's requests, set `env.DXVK_NVAPI_DRS_NGX_DLSS_SR_OVERRIDE=off` on that profile and choose the preset and Force DLAA directly under **Options**. This leaves the game's and global Tweaks unchanged.

## Add a separate Stereo MFG profile

Both mods support generation between completed camera pairs with the [updated NVIDIA runtimes](build.md#optional-nvidia-runtime-overrides) from 0.6.1 onward. These examples target a 165 Hz display and an RTX 5090. Use DLSS in the game, with in-game frame generation and HDR off. The profile turns VSync off for this launch without changing the game's saved VSync setting. The examples set motion blur and film grain to zero in the mod. Choose **Game setting** for either control to restore your preference.

Start with a working Stereo profile containing only the corresponding mod. These commands copy its display selection, stereo controls and other profile settings. The copy shares in-game settings and saves. It has its own version pin and Quiver overrides. The original profile and Steam selection stay unchanged. Skip the first command if the specified version is already installed.

**Part I**

```sh
quiver mods steam:1888930 version add firefly build-latest/firefly/package --label 0.9.0 --no-update
quiver profiles steam:1888930 create "Firefly Stereo MFG" --from "Firefly Stereo" --shared-settings --mods firefly@0.9.0
quiver mods steam:1888930 options set firefly dlss.prepare_mfg=true dlss.mfg_hz=165 graphics.film_grain=0 graphics.motion_blur=0 --profile "Firefly Stereo MFG" --no-live
quiver tweaks set steam:1888930 sync.vsync=off dlss.sr.scale=dlaa dlss.sr.model=K dlss.fg.frames=4x --profile "Firefly Stereo MFG" --all-displays
quiver tweaks plan steam:1888930 --profile "Firefly Stereo MFG"
```

**Part II**

```sh
quiver mods steam:2531310 version add jackson build-sl214/jackson/package --label 0.9.0 --no-update
quiver profiles steam:2531310 create "Jackson Stereo MFG" --from "Jackson Stereo" --shared-settings --mods jackson@0.9.0
quiver mods steam:2531310 options set jackson dlss.prepare_mfg=true dlss.mfg_hz=165 graphics.film_grain=0 graphics.motion_blur=0 --profile "Jackson Stereo MFG" --no-live
quiver tweaks set steam:2531310 sync.vsync=off dlss.sr.scale=dlaa dlss.sr.model=K dlss.fg.frames=3x --profile "Jackson Stereo MFG" --all-displays
quiver tweaks plan steam:2531310 --profile "Jackson Stereo MFG"
```

If your **Jackson Stereo MFG** profile already exists, add the local version above and update the pin. This example assumes Jackson is the only mod in the profile.

```sh
quiver profiles steam:2531310 set "Jackson Stereo MFG" mods=jackson@0.9.0
```

Check the plan for the mod providing the DLSS scale, preset and multiplier. If a setting is blocked, check the copy for explicit [mod overrides](#optional-dlss-overrides). Confirm **Independent cameras** and [Stereo 3D](settings.md#stereo-3d) set to **Auto** or **Enable**, then [select the new profile](#select-the-profile) and launch. Preparation requires a restart. Check **Presents per frame/pair** for the measured multiplier during gameplay. A 165 Hz cap at 4× permits at most 41.25 new camera pairs per second. Try 3× if movement feels sluggish.

To stop generation live, choose **Game's choice** for the frame multiplier in Tweaks with in-game generation off. For example, run

```sh
quiver tweaks set steam:1888930 dlss.fg.frames=app --profile "Firefly Stereo MFG" --all-displays
quiver tweaks set steam:2531310 dlss.fg.frames=app --profile "Jackson Stereo MFG" --all-displays
```

Run only the line for your game. Return to the original Stereo profile at the next launch to remove preparation and the VSync override.

## Add a private DLSS 5 profile

Start with the [Stereo MFG profile](#add-a-separate-stereo-mfg-profile) for your game. Build the [private packages](build.md#private-neural-rendering-builds) using your own compatible runtime. Stay in the private build directory and run the commands for your game. Skip the first command if that exact private version is already installed.

The copy keeps the original monitor selection, independent cameras, prepared generation, 165 Hz cap and profile VSync override. It shares in-game settings and saves. The new profile enables neural rendering and switches from DLAA to **DLSS Quality with preset K** to leave more GPU time for the two neural passes. The Stereo MFG profile stays on DLAA. Keep the library and generated files private.

**Part I**

```sh
quiver mods steam:1888930 version add firefly build-neural/firefly/package --label 0.9.0-private --no-update
quiver profiles steam:1888930 create "Firefly Stereo DLSS 5" --from "Firefly Stereo MFG" --shared-settings --mods firefly@0.9.0-private
quiver mods steam:1888930 options set firefly dlss.neural=true --profile "Firefly Stereo DLSS 5" --no-live --all-displays
quiver tweaks set steam:1888930 dlss.sr.scale=quality dlss.sr.model=K dlss.fg.frames=4x --profile "Firefly Stereo DLSS 5" --all-displays
quiver tweaks plan steam:1888930 --profile "Firefly Stereo DLSS 5"
```

**Part II**

```sh
quiver mods steam:2531310 version add jackson build-sl214-neural/jackson/package --label 0.9.0-private --no-update
quiver profiles steam:2531310 create "Jackson Stereo DLSS 5" --from "Jackson Stereo MFG" --shared-settings --mods jackson@0.9.0-private
quiver mods steam:2531310 options set jackson dlss.neural=true --profile "Jackson Stereo DLSS 5" --no-live --all-displays
quiver tweaks set steam:2531310 dlss.sr.scale=quality dlss.sr.model=K dlss.fg.frames=4x --profile "Jackson Stereo DLSS 5" --all-displays
quiver tweaks plan steam:2531310 --profile "Jackson Stereo DLSS 5"
```

Check that the plan routes Quality (`dlss.scale = 3`), preset K (`dlss.model = 11`) and 4× generation to the mod in both games.

**If the plan shows a conflict or the wrong values**, check the copy for inherited overrides under **Options**. Explicit values there take priority over Tweaks. To clear Force DLAA and let Tweaks control scale, preset and multiplier, run the matching line below on the copy and check the plan again. Omit any setting you want to keep pinned.

```sh
quiver mods steam:1888930 options set firefly dlss.dlaa= dlss.scale= dlss.model= dlss.mfg= --profile "Firefly Stereo DLSS 5" --no-live --all-displays
quiver mods steam:2531310 options set jackson dlss.dlaa= dlss.scale= dlss.model= dlss.mfg= --profile "Jackson Stereo DLSS 5" --no-live --all-displays
```

[Select the copy](#select-the-profile) before launch. Use DLSS in the game, **SDR** (HDR off) and **in-game frame generation off**. In Quiver, open **DLSS 5** and check **Neural rendering** while playing. Use [Show original](settings.md#compare-dlss-5-with-the-original-image) to compare the result without changing your look. Return to **Stereo MFG** for a launch without the private runtime.

## Try the custom scale preview

Version 0.5.0 includes [custom DLSS render percentages](settings.md#quiver-tweaks-and-dlss). The instructions here reproduce the older [v0.4.0-preview](https://github.com/AndrewGaspar/firefly/tree/v0.4.0-preview), which uses depth reprojection only. To keep the Stereo profile intact, first check which versions are installed in Quiver.

```sh
quiver mods steam:1888930 version list firefly
quiver mods steam:2531310 version list jackson
```

Use the commands below only if your game's list includes the Quiver label `0.4.0-preview` and you already have its Stereo profile. The Git tag alone does not install a Quiver version. Each example copies that profile, pins the copy to the preview and requests 67% render resolution. Run the block for your game once.

**Part I**

```sh
quiver profiles steam:1888930 create "Firefly Preview" --from "Firefly Stereo" --shared-settings --mods firefly@0.4.0-preview
quiver tweaks set steam:1888930 dlss.sr.scale=custom dlss.sr.ratio=67 --profile "Firefly Preview" --all-displays
quiver mods steam:1888930 plan "Firefly Preview"
```

**Part II**

```sh
quiver profiles steam:2531310 create "Jackson Preview" --from "Jackson Stereo" --shared-settings --mods jackson@0.4.0-preview
quiver tweaks set steam:2531310 dlss.sr.scale=custom dlss.sr.ratio=67 --profile "Jackson Preview" --all-displays
quiver mods steam:2531310 plan "Jackson Preview"
```

Check that the plan shows `0.4.0-preview`. The Steam selection stays unchanged until you [select the preview profile](#select-the-profile). Use fixed-quality DLSS with dynamic resolution and frame generation off. Choose 33% or 50–100% in Tweaks. Return to the original Stereo profile for the stable version. Both profiles share in-game settings and saves.

## Select the profile

On the game's **Mods** page, choose the profile and **Use in Steam**. In the controller interface, select the profile under **What Play uses**. The equivalent CLI command for Part I is

```sh
quiver profiles steam:1888930 default "Firefly Stereo"
```

For Part II use `quiver profiles steam:2531310 default "Jackson Stereo"`. The selection persists across Steam launches. Press Play normally. In the game, turn frame generation off and select DLSS so each camera can use its own temporal history. In gameplay, check **Stereo output** for **Half SBS, cameras** and **Eye pair** for a completed pair with split DLSS history. See [stereo controls](stereo.md) for adjustments and limitations.

## Return to Vanilla

Exit the game and select **Vanilla** with the same profile control, or run the corresponding command below. If you previously used a different profile, substitute that profile's name for `vanilla`.

```sh
quiver profiles steam:1888930 default vanilla
quiver profiles steam:2531310 default vanilla
```

The next launch omits the mod. The stereo profile and its option values remain available.
