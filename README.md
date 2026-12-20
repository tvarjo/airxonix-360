# AirXonix for Xbox 360

![AirXonix Xbox 360 cover](assets/cover.png)

Native Xbox 360 port. The prebuilt XEX is in [`releases/v0.5.3`](releases/v0.5.3/).

## Play the prebuilt version

1. Download [`default.xex`](releases/v0.5.3/default.xex).
2. From your own AirXonix installation, copy `music/00.mus` through `music/09.mus` and `music/29.mus` into this layout:

   ```text
   AirXonix/
   ├── default.xex
   └── assets/music/  (the 11 copied .mus files)
   ```

3. Copy the `AirXonix` folder to your Xbox 360 or open it in Xenia. Launch `default.xex`.

The release folder also has `cover.png` and `boxart.png` for Aurora. The game needs all 11 files for music and sound effects.

## Build from source

Building additionally needs `AirXonix.exe`, `program.exe`, and `eng.gif` from your own copy of the game. Put them in the repository root, and put the same 11 music files in a root `music/` folder. The asset staging script checks these files against the analyzed release.

Install WSL Ubuntu, Python 3, CMake, Ninja, and the XSDK/toolchain. Then run from PowerShell, replacing the path with your clone location:

```powershell
wsl.exe -d Ubuntu-26.04 --cd /mnt/d/path/to/airxonix-360/airxonix-360 --exec bash build.sh
```

The XEX is written to `airxonix-360/build/airxonix.xex`. Run the Xenia checks with:

```powershell
.\airxonix-360\smoke-test.ps1 -Game
.\airxonix-360\smoke-test.ps1 -Performance
```

## Controls

D-pad or left stick moves. A selects, B backs out, Start pauses, X restarts, Y saves, and left bumper loads. F9 toggles the FPS meter when using the included keyboard launcher.
