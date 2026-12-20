# AirXonix Xbox 360 port

Open `build/airxonix.xex` in Xenia Canary Netplay. Keep `build/assets/music` in
place beside the game. The playable version uses the original five mode tables
and all 82 level records from the Windows executable.

- **D-pad or left stick** moves the craft. **D-pad** navigates the menus.
- **A** selects. **B** goes back. **Start** pauses and resumes.
- **Y** opens Save Game. **Left bumper** opens Load Game.
- **X** restarts the current level. **Right bumper** changes the level music.
- **Right stick click** toggles the FPS meter. On a keyboard, launch with
  `powershell -NoProfile -File .\airxonix-360\play-with-f9.ps1` and press **F9**.
  The launcher uses Xenia's keyboard input and a separate configuration.

The PowerPC code is based on game routines recovered in Ghidra, including level
initialization, region capture, enemy rules, score updates, and checkpoint
serialization. The 3D renderer uses the original craft, rotor, enemies, bonuses,
trail, menu meshes, texture sets, and HUD art. The level theme selection follows
the original least-used texture rotation. The scene uses the original vertical
camera framing across a 16:9 framebuffer. Difficulty and volume settings, nine
checkpoint slots, and per-mode high scores use the original file layouts in Xbox
360 save storage.

The port uses the original arrival descent, death arc, impact flash and
particles, loose rotor, and respawn sequence. The last life triggers the
original camera roll and rotating Game Over mesh, with the input gate at four
seconds. Standard levels advance automatically after the completion animation.
The final level uses the separate orbit and Game Complete sequence. The in-game
menu uses the original four 3D labels, green tint, and slide animation. Sound
cues use the shipped samples, including the looping flight and death effects.

The title and main menu start with `00.mus`. Opening game selection fades it
out. Each level entry and manual track change chooses among the least-played
tracks in the current run. The opening theme receives one initial play in the
count, so all nine other tracks play before it can come up during a level. The
Help screen and campaign ending use `07.mus`.

Powerups have independent spawn timers. Territory captured across levels
counts toward the next heart. Items drop into pickup range near the board.
Pickup checks use the displayed craft position, a radius of 2.24 field tiles,
and altitude limits for both the craft and the item. Most powerups turn once
every 1.024 seconds. The heart turns at half that speed and pulses in size.

The audio mixer feeds the console from its own thread so rendering and GPU
waits can run without interrupting playback. In Options, **Effects Filter**
starts on Soft, which rolls off treble in sound effects and rounds off loud
peaks when sounds overlap. The menu plays a sample after each toggle. Your
selection is saved when you leave Options.

Balls start at separate open-board positions. Mines descend at staggered
heights from the same entry point, then roll off in alternating directions.

The renderer groups adjacent
tiles and uses the original playfield light for rotating actors and board
faces. Shadows follow that light's direction and the actor's height.
Shiny objects have view-dependent highlights, and the open field shows more
of the reflections underneath. The Xbox 360 GPU draws the 3D scene at
1920×1080 with 2× MSAA, resolving four bands to fit eDRAM. The renderer reuses
projected mesh vertices, groups draws by consecutive materials, and keeps the
original scene textures in GPU memory. The build generates 3× versions of the
title, menus, pause labels, banners, font, and HUD bitmaps from the original
art. The GPU draws the UI directly at output resolution. A monotonic frame
deadline paces the game at 60 FPS.

The renderer and audio mixer are native Xbox 360 implementations. Pixel-level
parity with Windows, the full Direct3D lighting and blend behavior, and the
original spatial audio mix remain unverified.

Run the build from the AirXonix folder in PowerShell.

```powershell
wsl.exe -d Ubuntu-26.04 --cd /mnt/d/Games/AirXonix/airxonix-360 -- bash build.sh
.\airxonix-360\smoke-test.ps1 -Game
.\airxonix-360\smoke-test.ps1 -Performance
```

After building, run `python airxonix-360/package_console.py` to create the USB
transfer ZIP in `build/`. It includes `default.xex`, the staged soundtrack and
sound bank, and the Aurora cover image beside the executable.

The test uses the installed Xenia Canary Netplay executable in isolated test
storage. It initializes every shipped level, navigates the menus, exercises
flight, capture, timeout, burned-trail death, mine collision, respawn, and level
advancement. It checks powerup timers, pickup bounds, shattering, spin and the
campaign ending, then relaunches Xenia to check the save, settings, and named
high score. It verifies music
changes in the menu, at level entry, on Right Bumper, and at the campaign ending.
The game test captures native 1080p frames. The performance test disables
diagnostic GPU readback and logs the elapsed time, longest frame interval,
and audio underruns over 600 paced gameplay frames. Logs and captures are
retained under the run's `build/xenia-...` directory. Use `-Gpu vulkan` to
run with the Vulkan backend.

`build/airxonix-title.xex` is the separate title diagnostic. Run the same
smoke-test command without `-Game` to test its original title bitmap.

`build/assets/manifest.json` records SHA-256 digests for the staged bytes. The
build verifies the input executable identities and all 19 embedded resource
payloads, and copies and checks the original GIF and 11 music files. The staged
music and sound data are preserved in their shipped formats for the port.

`original-meshes.axm` contains 31 mesh records from the original Windows
release. `capture-meshes.ps1` exports the records from the isolated copy of
that release using the model locations identified in Ghidra. Source normals
keep each powerup’s lighting moving with its mesh. The build embeds
the mesh pack in the XEX. The Xenia smoke test also captures the rendered
menu, gameplay, and animation frames in its isolated test storage.

`build/ghidra-gameplay-evidence.json`, `build/ghidra-cinematic-evidence.json`,
`build/ghidra-music-evidence.json`, and `build/ghidra-powerup-evidence.json`
contain the Ghidra evidence from the Windows release. The original game data
and music remain byte-exact. The port reads the ten music tracks and the
sound-effects bank as 22,050 Hz
unsigned PCM and resamples for the Xbox 360 audio output.
