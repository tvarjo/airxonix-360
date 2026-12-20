# AirXonix for Xbox 360

![AirXonix Xbox 360 cover](assets/cover.png)

Native Xbox 360 port. Download the prebuilt ZIP from [GitHub Releases](https://github.com/tvarjo/airxonix-360/releases).

## Play

1. Download and extract the ZIP.
2. From your own AirXonix installation, copy `music/00.mus` through `music/09.mus` and `music/29.mus` into `AirXonix/assets/music/`.
3. Copy the `AirXonix` folder to your Xbox 360 or open it in Xenia. Launch `default.xex`.

The ZIP includes the XEX, Aurora cover files, notices, and an empty music folder. The 11 `.mus` files are not included; the game needs them for music and sound effects.

To install the included cover, let Aurora scan AirXonix, then copy `GC41584F4E.asset` into the game's `41584F4E_...` folder under Aurora's `Data/GameData/`. Restart Aurora to reload the artwork.

## Build

Building also needs `AirXonix.exe`, `program.exe`, and `eng.gif` from your own game copy. Put them in the repository root and put the same 11 music files in its `music/` folder. The staging script checks these against the analyzed release.

With WSL Ubuntu and the XSDK/toolchain installed, run this from PowerShell, replacing the path with your clone location:

```powershell
wsl.exe -d Ubuntu-26.04 --cd /mnt/d/path/to/airxonix-360/airxonix-360 --exec bash build.sh
```

The XEX is written to `airxonix-360/build/airxonix.xex`. Xenia checks:

```powershell
.\airxonix-360\smoke-test.ps1 -Game
.\airxonix-360\smoke-test.ps1 -Performance
```

Controls: D-pad or left stick moves; A selects; B backs out; Start pauses; X restarts; Y saves; left bumper loads. F9 toggles the FPS meter with the keyboard launcher.
