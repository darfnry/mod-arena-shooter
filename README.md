# Mod Arena Shooter (Unity 6 URP — C#)

A clean **3D Third-Person Shooter Sandbox** built on **Unity 6 (`6000.6.11f1`) + Universal Render Pipeline (URP) + C#**.

## Quick Launch
- Build the game (see **Opening the Project** below), then run `Build/ModArenaShooter.exe`. Builds are not stored in the repo.

## Controls

| Input | Action |
| :--- | :--- |
| `W A S D` | Move |
| `Left Shift` | Sprint |
| `Space` | Jump |
| `Left Ctrl` / `C` | Crouch |
| `Left Mouse` | Fire Weapon |
| `Right Mouse` | Aim Down Sights (ADS) |
| `V` | Swap Over-the-Shoulder Camera (Right / Left) |
| `1` – `5` / `Scroll` | Switch Weapon (`AR`, `Shotgun`, `SMG`, `Rail-DMR`, `PlasmaGL`) |
| `R` | Reload |
| **`ESC`** | **Pause & Settings Menu** (Sensitivity, ADS Scale, FOV, Invert Y, Volume, FPS Cap, VSync, Quality, Arena Teleports) |
| `F5` | Toggle Enemy Wave Survival |
| `F6` | Spawn Single Test Bot in front of you |
| `F7` | Clear All Active Bots |
| `F8` | Reset Training Dummies & DPS Meter |

## Opening the Project
1. Install **Unity `6000.6.11f1`** through Unity Hub.
2. Clone this repo, then in Unity Hub choose **Add → Add project from disk** and pick the cloned folder.
3. The first open re-imports assets and rebuilds the `Library/` folder, which takes a few minutes.
4. Open `Assets/Scenes/SandboxArena.unity` and press Play, or build with **ModArena → Build Windows Standalone** (`Assets/Editor/ProjectBuilder.cs`).

## Quartz Overlay
`src/` contains **Quartz**, an external C++ Win32 overlay for the game (ESP, radar and the in-game menu). Build it with `build.bat` (MinGW-w64 `g++`). See [QUARTZ.md](QUARTZ.md) for details.
