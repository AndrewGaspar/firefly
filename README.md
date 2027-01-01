# Firefly and Jackson

Two experimental [Quiver](https://github.com/AndrewGaspar/quiver) mods for the Steam games on Linux under Proton.

| Mod | Game | Steam app |
| --- | --- | --- |
| Firefly | The Last of Us Part I | 1888930 |
| Jackson | The Last of Us Part II Remastered | 2531310 |

## Development goals

The first milestone is side-by-side 3D through the Part I prologue. The initial approach uses scene depth from the game's DLSS integration to reconstruct both views. This can leave artifacts at foreground edges and on transparencies. A stereo test needs to show different views of the same scene, consistent eye order, readable menus and stable depth during movement.

Both packages should use the same Quiver controls for stereo, DLAA, DLSS Multi Frame Generation and model selection. Native support and the settings that can change during play vary by game. Broader live settings and DLSS 5 integration are longer-term goals.

Use a licensed installation of each game. Keep game binaries, captures, private save fixtures and crash logs outside source control.
