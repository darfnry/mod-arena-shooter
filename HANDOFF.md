# Project Handoff — Mod Arena Shooter (Unity 6 URP / C#)

## Overview
- **Project Path:** `C:\Users\dario\.gemini\antigravity\scratch\mod-arena-shooter`
- **Engine:** Unity `6000.6.11f1` (Unity 6) with Universal Render Pipeline (URP) & C# (Mono).
- **Standalone Build:** `Build\ModArenaShooter.exe` (with EAC launcher `Build\EACLauncher.exe` and `Build\EOSBootstrapper.exe`; Desktop shortcut: `ModArenaShooter.lnk`).
- **Anti-Cheat:** Official **EOS Plugin (`com.playeveryware.eos` v6.3.0)** with **Easy Anti-Cheat** enabled (`etc\config\eos_plugin_tools_config.json`, `Assets\StreamingAssets\EOS\`).
- **Current State:** Clean 3D Third-Person Shooter Sandbox with **all built-in mods removed**, a **persistent `[ESC]` Pause & Settings Menu**, and **EOS Easy Anti-Cheat** build pipeline + runtime status service integrated.

## Key Scripts
- `Assets/Scripts/Core/GameBootstrap.cs` — Auto-bootstraps lighting, arena, player, camera, weapons, settings, wave spawner, Easy Anti-Cheat service, and HUD at runtime (`RuntimeInitializeOnLoadMethod`).
- `Assets/Scripts/Core/EasyAntiCheatService.cs` — Initializes `EOSManager` / `AntiCheatClientInterface` when real Epic Dev Portal credentials are present, subscribes to integrity violation callbacks, and tracks EAC launch/session state.
- `Assets/Scripts/Core/GameSettings.cs` — Persistent `PlayerPrefs` settings (Mouse Sensitivity, ADS Scale, FOV, Invert Y, Shoulder Side, Master Volume, FPS Cap, VSync, Graphics Quality).
- `Assets/Scripts/Core/HealthAndDamage.cs` — `HealthComponent`, `HitboxZone` (`Head` / `Body` / `Prop`), `CombatTelemetry` (live/peak DPS, kills, crits), and `DamagePopupManager`.
- `Assets/Scripts/Core/PlayerStats.cs` — Movement & weapon stat multipliers.
- `Assets/Scripts/Core/ProceduralAudio.cs` — Runtime synthesized SFX (`rifle`, `shotgun`, `smg`, `sniper`, `launcher`, `explosion`, `hit`, `headshot`, `reload`, `dash`, `jumppad`, `grapple`, `wave`).
- `Assets/Scripts/Core/ProceduralVisuals.cs` — Runtime URP Lit/Unlit/Emissive materials and procedural grid textures.
- `Assets/Scripts/Player/ThirdPersonMotor.cs` — 3D character controller (`CharacterController`), articulated operator rig, sprint, crouch, multi-jump, and impulse physics.
- `Assets/Scripts/Player/ThirdPersonCamera.cs` — Over-the-shoulder ADS camera, `V` shoulder swap, wall spherecast collision, recoil spring, and FOV zoom.
- `Assets/Scripts/Weapons/WeaponDefinition.cs` — 5-weapon arsenal (`Vanguard AR-7`, `Breacher M90 SG`, `Kestrel SMG-9`, `Longbow Rail-DMR`, `Helios PlasmaGL`).
- `Assets/Scripts/Weapons/WeaponController.cs` — Firing, reload, spread/bloom, hitscan/projectile dispatch, and weapon models.
- `Assets/Scripts/Weapons/BallisticsAndVfx.cs` — `TracerLineVfx`, `ImpactBurstVfx`, `ExplosionHelper`, and `PlasmaProjectile`.
- `Assets/Scripts/Arena/ArenaBuilder.cs` — 160m × 160m 4-zone arena (`Central Hub`, `North Ballistics Range`, `East Parkour Course`, `South/West Combat Arena`).
- `Assets/Scripts/Arena/InteractiveProps.cs` — `JumpPadTrigger`, `SupplyStationPad`, `MovingRailTarget`, `ExplosiveBarrel`.
- `Assets/Scripts/Arena/EnemyAndWaves.cs` — `EnemyBotAI` (`Striker`, `Rusher`, `Juggernaut`, `Marksman`) and `WaveSpawnerManager` (`F5`–`F8`).
- `Assets/Scripts/UI/GameHUD.cs` — Tactical HUD + `[ESC]` Pause & Settings Menu + Arena Teleport/Spawner sidebar.
- `Assets/Editor/ProjectBuilder.cs` — `ModArena.EditorTools.ProjectBuilder.BuildAll` for headless/menu `.exe` builds, `EnsureEOSConfiguration` (EOS/EAC config setup), and EAC artifact verification.

## Easy Anti-Cheat Notes
- Replace placeholder EOS credentials in **EOS Plugin → EOS Configuration** (`Assets/StreamingAssets/EOS/eos_product_config.json` and `eos_windows_config.json`) before testing live EAC sessions.
- Put Epic Dev Portal EAC integrity keys (`base_private.key`, `base_certificate.cer`) under `etc/config/eac_certs/` (ignored for `.key` by `.gitignore`) so `BuildAll` signs the build catalog via `anticheat_integritytool.exe`.
- Install the EAC Windows service once per machine from `Build\EasyAntiCheat\` as Administrator: `.\EasyAntiCheat_EOS_Setup.exe install <ProductID>`. Launch with `Build\EACLauncher.exe` (or `Build\EOSBootstrapper.exe`).

## Rebuilding `ModArenaShooter.exe`
```powershell
& "C:\Program Files\Unity\Hub\Editor\6000.6.11f1\Editor\Unity.exe" -batchmode -nographics -quit -projectPath "C:\Users\dario\.gemini\antigravity\scratch\mod-arena-shooter" -executeMethod ModArena.EditorTools.ProjectBuilder.BuildAll -logFile "C:\Users\dario\.gemini\antigravity\scratch\mod-arena-shooter\unity_build.log"
```
*(Requires Unity Hub to be signed in on the machine.)*
