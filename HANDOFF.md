# Project Handoff — Mod Arena Shooter (Unity 6 URP / C#)

## Overview
- **Project Path:** `C:\Users\dario\.gemini\antigravity\scratch\mod-arena-shooter`
- **Engine:** Unity `6000.6.11f1` (Unity 6) with Universal Render Pipeline (URP) & C# (Mono).
- **Standalone Build:** `Build\ModArenaShooter.exe` (Desktop shortcut: `ModArenaShooter.lnk`).
- **Current State:** Clean 3D Third-Person Shooter Sandbox with **all built-in mods removed** and a **persistent `[ESC]` Pause & Settings Menu** ready for new features/mods to be added.

## Key Scripts
- `Assets/Scripts/Core/GameBootstrap.cs` — Auto-bootstraps lighting, arena, player, camera, weapons, settings, wave spawner, and HUD at runtime (`RuntimeInitializeOnLoadMethod`).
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
- `Assets/Editor/ProjectBuilder.cs` — `ModArena.EditorTools.ProjectBuilder.BuildAll` for headless/menu `.exe` builds.

## Rebuilding `ModArenaShooter.exe`
```powershell
& "C:\Program Files\Unity\Hub\Editor\6000.6.11f1\Editor\Unity.exe" -batchmode -nographics -quit -projectPath "C:\Users\dario\.gemini\antigravity\scratch\mod-arena-shooter" -executeMethod ModArena.EditorTools.ProjectBuilder.BuildAll -logFile "C:\Users\dario\.gemini\antigravity\scratch\mod-arena-shooter\unity_build.log"
```
*(Requires Unity Hub to be signed in on the machine.)*
