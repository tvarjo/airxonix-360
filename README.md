# AirXonix for Xbox 360

![AirXonix Xbox 360 cover](assets/cover.png)

Native Xbox 360 port. Download the prebuilt ZIP from [GitHub Releases](https://github.com/tvarjo/airxonix-360/releases).

## Play

1. Extract the v0.5.5 ZIP and install Python 3.10 or later on your PC.
2. Open PowerShell in the extracted `AirXonix` folder. Run this command with the path to your own Windows installation, which must contain `program.exe` and `music/`.

   ```powershell
   python .\extract_assets.py "C:\Games\AirXonix"
   ```

3. Keep the generated `assets/art/` and `assets/music/` beside `default.xex`. On Xbox 360, copy the folder to a path Aurora scans, such as `Hdd1:\Apps\AirXonix`, and launch the game. In Xenia, open `default.xex` directly.

The extractor supports the Windows release used by the port. It prepares the original 2D textures, upscaled title and UI bitmaps, soundtrack, and sound effects. The 3D mesh pack is embedded in the XEX.

To install the included cover, let Aurora scan AirXonix, then copy `GC41584F4E.asset` into the game's `41584F4E_...` folder under Aurora's `Data/GameData/`. Restart Aurora to reload the artwork.

## Build

Building also needs `AirXonix.exe`, `program.exe`, and `eng.gif` from your own game copy. Put them in the repository root and put the same 11 music files in its `music/` folder. The staging script checks these against the analyzed release.

With WSL Ubuntu and the XSDK/toolchain installed, run this from PowerShell, replacing the path with your clone location:

```powershell
wsl.exe -d Ubuntu-26.04 --cd /mnt/d/path/to/airxonix-360/airxonix-360 --exec bash build.sh
```

The build writes `airxonix-360/build/airxonix.xex` and stages the runtime assets beside it. Run the Xenia checks from the repository root.

```powershell
.\airxonix-360\smoke-test.ps1 -Game
.\airxonix-360\smoke-test.ps1 -Performance
```

To prepare the public ZIP, run `python .\airxonix-360\package_console.py --without-game-assets`. It includes the extractor and Aurora cover art, with empty folders for the extracted assets.

## Controls

Move with the D-pad or left stick. Press A to select, B to go back, Start to pause, X to restart, Y to save, or left bumper to load. Click the right stick to toggle the FPS meter, or press F9 with the included keyboard launcher.
