# Mod Arena Shooter (Unity 6 URP — C#)

A clean **3D Third-Person Shooter Sandbox** built on **Unity 6 (`6000.6.11f1`) + Universal Render Pipeline (URP) + C#**.

## Quick Launch
- Build the game (see **Opening the Project** below), then launch with Easy Anti-Cheat via `Build/EACLauncher.exe` (or `Build/EOSBootstrapper.exe`, which chains into `EACLauncher.exe`). Direct launch via `Build/ModArenaShooter.exe` runs without the EAC client module loaded.

## Easy Anti-Cheat (EOS) Setup
The project integrates **Epic Online Services (`com.playeveryware.eos` v6.3.0)** and packages the Easy Anti-Cheat launcher and runtime files into `Build/`.
1. **Configure Epic Dev Portal Credentials:** Replace the placeholder IDs (`ProductId`, `SandboxId`, `DeploymentId`, `ClientId`, `ClientSecret`) in Unity via **EOS Plugin → EOS Configuration** (stored in `Assets/StreamingAssets/EOS/eos_product_config.json` and `eos_windows_config.json`).
2. **Add Integrity Signing Keys (for Integrity Catalog):** Place your `base_private.key` and `base_certificate.cer` from the Epic Dev Portal into `etc/config/eac_certs/` (or configure them in **EOS Plugin → Configuration**). Running **ModArena → Build Windows Standalone** will then automatically run `anticheat_integritytool.exe` to sign the build.
3. **Install EAC Service (first run on Windows):** Open an Administrator terminal in `Build/EasyAntiCheat/` and run:
   ```powershell
   .\EasyAntiCheat_EOS_Setup.exe install <ProductID>
   ```
   (Replace `<ProductID>` with the 32-character hex `productid` in `Build/EasyAntiCheat/Settings.json`.)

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
