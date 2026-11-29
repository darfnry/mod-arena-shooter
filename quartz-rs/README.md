# Quartz (Rust) — internal overlay for Mod Arena Shooter

A ground-up Rust rewrite of Quartz as an **internal** (injected DLL) overlay,
replacing the external `Quartz.exe` (ReadProcessMemory + transparent window).

- **Target:** `ModArenaShooter.exe` — Unity `6000.6.11f1`, **Direct3D 12**, **Mono**
- **Render:** [`hudhook`](https://crates.io/crates/hudhook) `0.9` hooks the D3D12
  swapchain `Present` and draws an [`imgui`](https://crates.io/crates/imgui) `0.12`
  overlay *inside* the game process — no separate window, no focus/alt-tab juggling.
- **Read:** direct pointer dereferences + FFI into the game's `mono-2.0-bdwgc.dll`
  (calling the real `mono_*` API instead of hand-walking metadata like the C++ build).
- **Aim:** write view angles directly (we already resolve `ThirdPersonMotor` → camera).

## Toolchain (one-time)

Internal D3D12 work wants the **MSVC** ABI + **nightly** (what hudhook's CI uses).

```powershell
# 1. Rust via rustup (https://rustup.rs) — pick the x86_64-pc-windows-msvc host.
# 2. The MSVC linker + Windows SDK (~2–4 GB):
winget install Microsoft.VisualStudio.2022.BuildTools `
  --override "--quiet --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
# 3. rust-toolchain.toml in this folder pins nightly + the msvc target automatically.
```

## Build & run

```powershell
cd quartz-rs
cargo build --release              # -> target\release\quartz_rs.dll + quartz-inject.exe
# Launch the game, then:
cargo run --release --bin quartz-inject
```

Press the overlay's **Eject** button (or call `hudhook::eject()`) to unload.

## Staged plan

| Stage | Goal | Status |
| :-- | :-- | :-- |
| **0** | D3D12 `Present` hook draws an imgui window + crosshair (proves the path) | **scaffolded** |
| 1 | `mono.rs`: FFI to `mono_*`, resolve domain/image/classes, read `HealthComponent.ActiveEntities` | todo |
| 2 | `game.rs` + `math.rs`: port `EntityData`/`CameraData`/skeleton + world→screen | todo |
| 3 | `esp.rs`: boxes / skeleton / health / snaplines via the background draw list | todo |
| 4 | `menu.rs`: port the 7 control-panel pages (Visuals/Targets/Radar/Style/Settings/System) to imgui | todo |
| 5 | `radar.rs`: minimap | todo |
| 6 | aim assist: write yaw/pitch (replaces external `SendInput`) | todo |
| 7 | `settings.rs`: `Quartz.ini` → serde/toml persistence; rebindable keys | todo |

### Mapping from the C++ build (`../src`)

| C++ | Rust fate |
| :-- | :-- |
| `ProcessReader.*` (RPM) | **deleted** — in-process direct reads |
| `MonoHelper.*` (manual metadata walk) | **shrinks** — call `mono_*` exports via FFI |
| `MathUtils.h` | port → `math.rs` (pure, low-risk) |
| `Overlay.*` (GDI+ window) | replaced → hudhook render loop + `esp.rs` |
| `ControlPanel.*` (Win32 menu) | replaced → `menu.rs` (imgui) |
| `Shared.*` (`Quartz.ini`) | port → `settings.rs` (serde/toml) |
| `Loader.*` (launcher) | replaced → `quartz-inject` (and later a loader UI if wanted) |
