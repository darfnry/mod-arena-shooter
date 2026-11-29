# Quartz

## Quartz — External C++ 3D Overlay (`Quartz.exe`)

An external native C++ Win32 overlay (`src/`) that reads live enemy positions, full body-part transforms (`Head`, `Torso`, `LeftArm`, `RightArm`, `LeftLeg`, `RightLeg`, joints), and camera matrices from `ModArenaShooter.exe` via `ReadProcessMemory` and draws them on a transparent, click-through window. Rendering uses GDI+ with per-pixel alpha.

### Build
```bat
build.bat
```
Compiles `src\main.cpp`, `Loader.cpp`, `ProcessReader.cpp`, `MonoHelper.cpp`, `Overlay.cpp`, `ControlPanel.cpp` and `Shared.cpp` with MinGW-w64 `g++` (`C:\Tools\w64devkit\bin\g++.exe`) into `Quartz.exe` (links `gdiplus`).

### Run & Verify
1. Run `Quartz.exe`. The **loader** opens: a short boot animation, then the game library with the Mod Arena Shooter card.
2. Press **Launch** (or `Enter`). It starts `Build\ModArenaShooter.exe`, waits for its window, then fades out and the overlay + menu take over. If the game is already running the button reads **Attach**.
3. Optionally pass `Quartz.exe --verify` from a terminal to check live Mono offsets, entity positions, and world-to-screen projections. `--no-loader` skips the loader.

### The loader (`Loader.*`)
- Finds the game via `GamePath=` in `Quartz.ini`, else `Build\ModArenaShooter.exe` / `ModArenaShooter.exe` next to `Quartz.exe`. The folder button (bottom right) picks a different exe and saves it as `GamePath`.
- Cover art is embedded from `src\assets\cover.jpg` (`src\Quartz.rc`). Drop a `QuartzCover.png` / `.jpg` next to `Quartz.exe` to override it.
- Version shown comes from `GameVersion=` in `Quartz.ini` (default `0.1.0`, the Unity bundle version). `Esc` or × closes Quartz.

### The menu
Press **`Insert`** in game to open the menu. It runs on its own thread, takes focus from the game (which frees the cursor), and centres itself over the game window. Press `Insert` or `Esc` to close it; focus goes back to the game. If the game grabs focus while the menu is open, `Insert` brings the menu back instead of closing it. Drag the title area to move it; the position is remembered.

| Page | What's there |
| :--- | :--- |
| Visuals | Boxes / corner boxes, names, distance, health bars, skeleton, hitbox cages, head marker, snaplines, max distance, plus a live layout preview |
| Targets | Filter (bots + dummies / bots only / everything), distance fade, hide when tabbed out, status badge, live counts |
| Radar | Minimap overlay (top-right of the game): enable, bots / dummies / barrels, range, size, opacity, plus a live preview |
| Style | Appearance (White, the default, or Black), accent (Mono, Rose Quartz, Garnet, Amethyst, Clear Quartz, Citrine, Aventurine), glow, line weight, text size |
| Settings | Rebindable keybinds (click, then press a key or mouse 3/4/5; `Esc` cancels), reset, hide, unload |
| System | Overlay FPS graph, camera readout, process info |

`1`–`6` or `Tab` switch pages while the menu is focused. Everything saves to `Quartz.ini` next to `Quartz.exe`.

### Default hotkeys (rebindable in Settings)

| Key | Action |
| :--- | :--- |
| `Insert` | Show / hide the menu |
| `F1` | Toggle overlay |
| `F2` | Toggle snaplines |
| `F3` | Cycle target filter |
| `F4` | Toggle health bars |
| `End` | Unload Quartz |

### Source layout
- `main.cpp`: entry point, `--verify` / `--no-loader` flags
- `Loader.*`: game library / launch window
- `ProcessReader.*`, `MonoHelper.*`: process memory reads and Mono offset resolution
- `Overlay.*`: ESP window, game-window tracking, hotkeys, radar and HUD badge (main thread)
- `ControlPanel.*`: the menu (own UI thread)
- `Shared.*`: settings, telemetry, `Quartz.ini` persistence, key names
- `Theme.h`, `UiKit.h`, `Radar.h`: palettes and drawing helpers
