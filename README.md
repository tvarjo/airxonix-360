# AirXonix for Xbox 360

A native Xbox 360 port of AirXonix, built as a PowerPC XEX. The port includes the game, graphics, audio, menus, level data, power-ups, enemy behavior, and save support.

## Repository layout

- `airxonix-360/` — port source, assets, build and test scripts, and console packaging script.
- `airxonix-360/art/cover.png` — cover image included in the console package.

Generated build output is kept out of Git. The original Windows game files and local analysis/build artifacts are not part of this repository.

## Build

The build scripts use WSL with Ubuntu and the Xbox 360 SDK/toolchain installed at:

```text
~/.local/share/signal-yard-xsdk/xsdk
~/.local/share/signal-yard-xsdk/toolchain
```

From PowerShell at the repository root:

```powershell
wsl.exe -d Ubuntu-26.04 --cd /mnt/d/Games/AirXonix/airxonix-360 --exec bash build.sh
```

The build produces `airxonix-360/build/default.xex` and the required runtime assets.

## Test

Run the Xenia game smoke test:

```powershell
powershell.exe -NoProfile -File .\airxonix-360\smoke-test.ps1 -Game
```

To select the Vulkan renderer:

```powershell
powershell.exe -NoProfile -File .\airxonix-360\smoke-test.ps1 -Game -Gpu vulkan
```

Run the performance test with:

```powershell
powershell.exe -NoProfile -File .\airxonix-360\smoke-test.ps1 -Performance
```

The smoke-test script expects Xenia Canary at `D:\Games\xenia_canary_netplay_windows\xenia_canary_netplay.exe`. Adjust the script or install Xenia at that path if your setup differs.

## Package for Xbox 360

After building, create a console-ready ZIP with:

```powershell
python .\airxonix-360\package_console.py
```

The package is written to `airxonix-360/build/AirXonix-Xbox360-0.5.3-with-cover.zip`. Extract it to a folder on a FAT32 USB drive or the console's `Hdd1:\Games` directory, then launch `AirXonix\default.xex` from Aurora or XeXMenu. The package includes the game assets, license notices, and cover image files alongside the XEX for launcher cover discovery.

## Notes

- Target hardware is an Xbox 360 running homebrew such as Aurora or XeXMenu. Xenia is used for testing; passing an emulator test does not guarantee testing on every console configuration.
- Source and asset notices are included under `airxonix-360/`.
