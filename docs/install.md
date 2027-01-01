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

## Create a profile

In the desktop app, open the game's **Mods** page and choose **New profile**. Start from **Blank**, name it **Firefly Stereo** or **Jackson Stereo**, and tick just the corresponding mod. Leave **Its own game settings** unchecked to keep using the game's existing settings files. Choose **Create profile**. In Options for that profile, enable **Half side-by-side 3D**.

The equivalent commands for Part I are

```sh
quiver profiles steam:1888930 create "Firefly Stereo" --blank --shared-settings --mods firefly
quiver mods steam:1888930 options set firefly stereo.enabled=true --profile "Firefly Stereo" --no-live
quiver mods steam:1888930 plan "Firefly Stereo"
```

For Part II use

```sh
quiver profiles steam:2531310 create "Jackson Stereo" --blank --shared-settings --mods jackson
quiver mods steam:2531310 options set jackson stereo.enabled=true --profile "Jackson Stereo" --no-live
quiver mods steam:2531310 plan "Jackson Stereo"
```

Check the plan for the expected mod and `dxgi=n,b` override. No launch is needed. These steps leave the current Steam profile selected. The mod options belong to the new profile. In-game settings changes also affect Vanilla when using shared settings.

**Saves are shared.** Both games use their existing Steam Cloud saves in every profile. Creating these profiles leaves saves alone. Starting a game, loading chapters and autosaving can update your real progress. Use a private Quiver lab instance for tests that should be isolated.

## Select the profile

On the game's **Mods** page, choose the profile and **Use in Steam**. In the controller interface, select the profile under **What Play uses**. The equivalent CLI command for Part I is

```sh
quiver profiles steam:1888930 default "Firefly Stereo"
```

For Part II use `quiver profiles steam:2531310 default "Jackson Stereo"`. The selection persists across Steam launches. Press Play normally. In the game, select DLSS with a fixed quality level so the mod receives scene depth. See [stereo controls](stereo.md) for adjustments and limitations.

## Return to Vanilla

Exit the game and select **Vanilla** with the same profile control, or run the corresponding command below. If you previously used a different profile, substitute that profile's name for `vanilla`.

```sh
quiver profiles steam:1888930 default vanilla
quiver profiles steam:2531310 default vanilla
```

The next launch omits the mod. The stereo profile and its option values remain available.
