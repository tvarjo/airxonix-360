# AirXonix for Xbox 360

![AirXonix Xbox 360 cover](assets/cover.png)

Native Xbox 360 port. Download the prebuilt ZIP from [GitHub Releases](https://github.com/tvarjo/airxonix360/releases).

## Play

1. Extract the v0.5.6 ZIP and install Python 3.10 or later on your Windows PC.
2. Open PowerShell in the extracted `airxonix360` folder. Run this command with the path to your own Windows installation, which must contain `program.exe` and `music/`.

   ```powershell
   python .\extract_assets.py "C:\Games\AirXonix"
   ```

3. Keep the generated `assets/` folder beside `default.xex`. On Xbox 360, copy the folder to a path Aurora scans, such as `Hdd1:\Apps\airxonix360`, and launch the game. In Xenia, open `default.xex` directly.

The extractor supports the Windows release used by the port. It prepares the 2D and 3D art, music, sound effects, and game data. It briefly launches a temporary copy of the original game to capture the meshes.

To install the included cover, let Aurora scan AirXonix, then copy `GC41584F4E.asset` into the game's `41584F4E_...` folder under Aurora's `Data/GameData/`. Restart Aurora to reload the artwork.

## Build from source

The [prebuilt ZIP](https://github.com/tvarjo/airxonix360/releases) only needs Windows and Python for asset extraction. Use these steps if you want to compile the XEX yourself.

1. On Windows, clone this repo to a Windows drive. Inside WSL 2, set up XSDK, its PowerPC compiler, and the `glslang-xenon` shader compiler. Follow sections 1–4 of the [XSDK setup guide](https://github.com/xenosworks/xsdk/blob/main/docs/GETTING_STARTED.md). The paths in step 3 below match the guide's defaults.
2. Copy these files from your Windows installation to the **repository root**, next to `README.md`.

   ```text
   airxonix360/
     src/
     AirXonix.exe
     program.exe
     eng.gif
     music/       00.mus through 09.mus, plus 29.mus
   ```

3. Open PowerShell in the repository root and enter `wsl.exe`. In the WSL shell, run:

   ```bash
   XSDK_ROOT="$HOME/xsdk" XSDK_TOOLCHAIN="$HOME/xsdk-gcc" bash ./src/build.sh
   ```

   If you installed XSDK elsewhere, point `XSDK_ROOT` at its checkout and `XSDK_TOOLCHAIN` at the directory containing `bin/powerpc-xsdk-elf-gcc`.

The script verifies the Windows inputs, extracts the assets using Windows PowerShell for the mesh capture, and writes `src/build/airxonix.xex` with `src/build/assets/` beside it. To try the build in Xenia, open `src/build/airxonix.xex`.

### Optional checks and packaging

Run these commands from PowerShell at the repository root. Replace the example Xenia path with the location of your emulator.

```powershell
.\src\smoke-test.ps1 -Game -Xenia "C:\Tools\Xenia\xenia_canary.exe"
.\src\smoke-test.ps1 -Performance -Xenia "C:\Tools\Xenia\xenia_canary.exe"
```

To build the public ZIP with the extractor and empty asset folders, run:

```powershell
python .\src\package_console.py --without-game-assets
```

The ZIP is written to `src/build/AirXonix-Xbox360-v0.5.6.zip`.

## Controls

Move with the D-pad or left stick. Press A to select, B to go back, Start to pause, X to restart, Y to save, or left bumper to load. Click the right stick to toggle the FPS meter, or press F9 with the included keyboard launcher.

## License

The port source and tools use [WTFPL v2](LICENSE). See [NOTICE.md](NOTICE.md) for original game credits and third-party terms.
