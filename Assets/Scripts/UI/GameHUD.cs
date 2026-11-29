using UnityEngine;
using ModArena.Core;
using ModArena.Player;
using ModArena.Weapons;
using ModArena.Arena;

namespace ModArena.UI
{
    /// <summary>
    /// Tactical HUD (health/shield, weapon slots, dynamic crosshair, hitmarkers, DPS telemetry)
    /// and a full Pause & Settings Menu opened with [ESC].
    /// </summary>
    public class GameHUD : MonoBehaviour
    {
        public ThirdPersonMotor Motor;
        public ThirdPersonCamera CameraRig;
        public WeaponController Weapons;
        public WaveSpawnerManager Spawner;

        private bool _menuOpen;
        private Texture2D _whiteTex;
        private GUIStyle _labelBold;
        private GUIStyle _labelSmall;
        private GUIStyle _labelCenter;
        private GUIStyle _popupStyle;
        private bool _stylesReady;

        private void Awake()
        {
            _whiteTex = new Texture2D(2, 2, TextureFormat.RGBA32, false);
            _whiteTex.SetPixels(new[] { Color.white, Color.white, Color.white, Color.white });
            _whiteTex.Apply();
        }

        private void Update()
        {
            CombatTelemetry.Tick();
            DamagePopupManager.Tick(Time.unscaledDeltaTime);

            if (Input.GetKeyDown(KeyCode.Escape))
            {
                SetMenuOpen(!_menuOpen);
            }
        }

        private void SetMenuOpen(bool open)
        {
            _menuOpen = open;
            ThirdPersonCamera.LockCursor(!_menuOpen);
            Time.timeScale = _menuOpen ? 0f : 1f;
            if (!_menuOpen)
            {
                GameSettings.Save(CameraRig);
            }
        }

        private void EnsureStyles()
        {
            if (_stylesReady) return;
            _stylesReady = true;

            _labelBold = new GUIStyle(GUI.skin.label)
            {
                fontStyle = FontStyle.Bold,
                fontSize = 15,
                normal = { textColor = Color.white }
            };

            _labelSmall = new GUIStyle(GUI.skin.label)
            {
                fontSize = 12,
                wordWrap = true,
                normal = { textColor = new Color(0.82f, 0.86f, 0.92f) }
            };

            _labelCenter = new GUIStyle(GUI.skin.label)
            {
                alignment = TextAnchor.MiddleCenter,
                fontStyle = FontStyle.Bold,
                fontSize = 13,
                normal = { textColor = Color.white }
            };

            _popupStyle = new GUIStyle(GUI.skin.label)
            {
                alignment = TextAnchor.MiddleCenter,
                fontStyle = FontStyle.Bold,
                fontSize = 16
            };
        }

        private void OnGUI()
        {
            EnsureStyles();

            Camera cam = CameraRig != null ? CameraRig.GetComponent<Camera>() : Camera.main;
            if (cam != null)
            {
                DrawWorldTargetOverlays(cam);
                DrawDamagePopups(cam);
            }

            if (!_menuOpen)
            {
                DrawCrosshairAndHitmarker();
            }

            DrawPlayerStatusPanel();
            DrawWeaponPanel();
            DrawTelemetryAndControlsTop();

            if (_menuOpen)
            {
                DrawSettingsModal();
            }
        }

        private void DrawRect(Rect r, Color c)
        {
            Color prev = GUI.color;
            GUI.color = c;
            GUI.DrawTexture(r, _whiteTex);
            GUI.color = prev;
        }

        private void DrawOutlineRect(Rect r, Color fill, Color border, float thickness = 1f)
        {
            DrawRect(r, fill);
            DrawRect(new Rect(r.x, r.y, r.width, thickness), border);
            DrawRect(new Rect(r.x, r.yMax - thickness, r.width, thickness), border);
            DrawRect(new Rect(r.x, r.y, thickness, r.height), border);
            DrawRect(new Rect(r.xMax - thickness, r.y, thickness, r.height), border);
        }

        private void DrawCrosshairAndHitmarker()
        {
            float cx = Screen.width * 0.5f;
            float cy = Screen.height * 0.5f;

            float spread = Weapons != null ? Weapons.CurrentSpreadDegrees : 1.2f;
            float gap = Mathf.Clamp(6f + spread * 5.2f, 5f, 46f);
            float len = 9f;
            float thick = 2f;

            Color c = (CameraRig != null && CameraRig.IsAiming)
                ? new Color(0.25f, 0.95f, 1f, 0.92f)
                : new Color(1f, 1f, 1f, 0.85f);

            DrawRect(new Rect(cx - 1.5f, cy - 1.5f, 3f, 3f), c);
            DrawRect(new Rect(cx - gap - len, cy - thick * 0.5f, len, thick), c);
            DrawRect(new Rect(cx + gap, cy - thick * 0.5f, len, thick), c);
            DrawRect(new Rect(cx - thick * 0.5f, cy - gap - len, thick, len), c);
            DrawRect(new Rect(cx - thick * 0.5f, cy + gap, thick, len), c);

            float sinceHit = Time.unscaledTime - CombatTelemetry.LastHitTime;
            if (sinceHit < 0.16f)
            {
                float alpha = 1f - (sinceHit / 0.16f);
                Color hc = CombatTelemetry.LastHitWasKill
                    ? new Color(1f, 0.25f, 0.25f, alpha)
                    : (CombatTelemetry.LastHitWasHeadshot ? new Color(1f, 0.85f, 0.15f, alpha) : new Color(1f, 1f, 1f, alpha));

                for (int d = 5; d <= 12; d += 2)
                {
                    DrawRect(new Rect(cx - d - 1f, cy - d - 1f, 2.5f, 2.5f), hc);
                    DrawRect(new Rect(cx + d - 1f, cy - d - 1f, 2.5f, 2.5f), hc);
                    DrawRect(new Rect(cx - d - 1f, cy + d - 1f, 2.5f, 2.5f), hc);
                    DrawRect(new Rect(cx + d - 1f, cy + d - 1f, 2.5f, 2.5f), hc);
                }
            }
        }

        private void DrawWorldTargetOverlays(Camera cam)
        {
            for (int i = 0; i < HealthComponent.ActiveEntities.Count; i++)
            {
                var hc = HealthComponent.ActiveEntities[i];
                if (hc == null || hc.IsPlayer || hc.IsDead) continue;

                Vector3 worldTop = hc.transform.position + Vector3.up * 2.15f;
                float dist = Vector3.Distance(cam.transform.position, hc.transform.position);
                if (dist > 55f) continue;

                bool damaged = hc.CurrentHealth < hc.MaxHealth || hc.CurrentShield < hc.MaxShield;
                if (!damaged && dist > 22f) continue;

                Vector3 sp = cam.WorldToScreenPoint(worldTop);
                if (sp.z <= 0.5f) continue;

                float guiX = sp.x;
                float guiY = Screen.height - sp.y;

                float barW = 74f;
                float barH = 6f;
                Rect bg = new Rect(guiX - barW * 0.5f, guiY - 12f, barW, barH);
                DrawRect(bg, new Color(0.05f, 0.07f, 0.10f, 0.82f));

                float hpPct = Mathf.Clamp01(hc.CurrentHealth / Mathf.Max(1f, hc.MaxHealth));
                Color hpCol = hc.IsTrainingDummy ? new Color(0.20f, 0.88f, 1.0f) : new Color(1.0f, 0.30f, 0.32f);
                DrawRect(new Rect(bg.x + 1f, bg.y + 1f, (barW - 2f) * hpPct, barH - 2f), hpCol);

                if (hc.MaxShield > 0f)
                {
                    float shPct = Mathf.Clamp01(hc.CurrentShield / hc.MaxShield);
                    DrawRect(new Rect(bg.x, bg.y - 4f, barW * shPct, 3f), new Color(0.35f, 0.72f, 1f));
                }
            }
        }

        private void DrawDamagePopups(Camera cam)
        {
            float now = Time.unscaledTime;
            for (int i = 0; i < DamagePopupManager.ActivePopups.Count; i++)
            {
                var p = DamagePopupManager.ActivePopups[i];
                Vector3 sp = cam.WorldToScreenPoint(p.WorldPos);
                if (sp.z <= 0.2f) continue;

                float alpha = 1f - Mathf.Clamp01((now - p.SpawnTime) / p.Duration);
                float gx = sp.x;
                float gy = Screen.height - sp.y;

                _popupStyle.fontSize = p.IsCrit ? 19 : 15;
                _popupStyle.normal.textColor = new Color(0f, 0f, 0f, alpha * 0.85f);
                GUI.Label(new Rect(gx - 59f, gy - 11f, 120f, 26f), p.Text, _popupStyle);

                _popupStyle.normal.textColor = new Color(p.Color.r, p.Color.g, p.Color.b, alpha);
                GUI.Label(new Rect(gx - 60f, gy - 12f, 120f, 26f), p.Text, _popupStyle);
            }
        }

        private void DrawPlayerStatusPanel()
        {
            if (Motor == null || Motor.Health == null) return;
            var h = Motor.Health;

            Rect panel = new Rect(22f, Screen.height - 96f, 270f, 74f);
            DrawOutlineRect(panel, new Color(0.06f, 0.08f, 0.12f, 0.86f), new Color(0.22f, 0.65f, 0.95f, 0.55f), 1.5f);

            float shPct = h.MaxShield > 0f ? Mathf.Clamp01(h.CurrentShield / h.MaxShield) : 0f;
            GUI.Label(new Rect(panel.x + 12f, panel.y + 8f, 240f, 18f), $"SHIELD  {Mathf.CeilToInt(h.CurrentShield)} / {Mathf.RoundToInt(h.MaxShield)}", _labelSmall);
            DrawRect(new Rect(panel.x + 12f, panel.y + 26f, 246f, 8f), new Color(0.14f, 0.18f, 0.24f));
            DrawRect(new Rect(panel.x + 12f, panel.y + 26f, 246f * shPct, 8f), new Color(0.22f, 0.78f, 1.0f));

            float hpPct = Mathf.Clamp01(h.CurrentHealth / Mathf.Max(1f, h.MaxHealth));
            GUI.Label(new Rect(panel.x + 12f, panel.y + 38f, 240f, 18f), $"HEALTH  {Mathf.CeilToInt(h.CurrentHealth)} / {Mathf.RoundToInt(h.MaxHealth)}", _labelBold);
            DrawRect(new Rect(panel.x + 12f, panel.y + 58f, 246f, 10f), new Color(0.14f, 0.18f, 0.24f));
            DrawRect(new Rect(panel.x + 12f, panel.y + 58f, 246f * hpPct, 10f), new Color(0.22f, 0.95f, 0.56f));
        }

        private void DrawWeaponPanel()
        {
            if (Weapons == null || Weapons.Arsenal == null) return;
            var w = Weapons.CurrentWeapon;
            int mag = Weapons.MagazineAmmo[Weapons.CurrentWeaponIndex];

            Rect panel = new Rect(Screen.width - 302f, Screen.height - 104f, 280f, 82f);
            DrawOutlineRect(panel, new Color(0.06f, 0.08f, 0.12f, 0.86f), new Color(w.AccentColor.r, w.AccentColor.g, w.AccentColor.b, 0.7f), 1.5f);

            GUI.Label(new Rect(panel.x + 14f, panel.y + 8f, 200f, 22f), $"[{Weapons.CurrentWeaponIndex + 1}] {w.DisplayName}", _labelBold);
            GUI.Label(new Rect(panel.x + 14f, panel.y + 30f, 180f, 22f), Weapons.IsReloading ? "RELOADING..." : $"AMMO: {mag} / {w.MagazineSize}", _labelSmall);

            if (Weapons.IsReloading)
            {
                DrawRect(new Rect(panel.x + 14f, panel.y + 52f, 252f, 6f), new Color(0.18f, 0.20f, 0.26f));
                DrawRect(new Rect(panel.x + 14f, panel.y + 52f, 252f * Weapons.ReloadProgress01, 6f), w.AccentColor);
            }
            else
            {
                for (int i = 0; i < Weapons.Arsenal.Length; i++)
                {
                    bool sel = i == Weapons.CurrentWeaponIndex;
                    Rect slot = new Rect(panel.x + 14f + i * 51f, panel.y + 54f, 46f, 18f);
                    DrawOutlineRect(
                        slot,
                        sel ? new Color(w.AccentColor.r, w.AccentColor.g, w.AccentColor.b, 0.35f) : new Color(0.12f, 0.15f, 0.20f, 0.8f),
                        sel ? w.AccentColor : new Color(0.3f, 0.35f, 0.42f),
                        1f);
                    GUI.Label(slot, $"{i + 1}", _labelCenter);
                }
            }
        }

        private void DrawTelemetryAndControlsTop()
        {
            Rect topBar = new Rect(20f, 16f, 520f, 54f);
            DrawOutlineRect(topBar, new Color(0.06f, 0.08f, 0.12f, 0.82f), new Color(0.25f, 0.35f, 0.48f, 0.6f), 1f);
            GUI.Label(new Rect(topBar.x + 12f, topBar.y + 6f, 500f, 20f),
                "SANDBOX SHOOTER  |  [ESC] Pause & Settings   [V] Swap Shoulder   [1-5] Weapons", _labelBold);
            GUI.Label(new Rect(topBar.x + 12f, topBar.y + 28f, 500f, 20f),
                "[F5] Toggle Enemy Waves   [F6] Spawn Bot   [F7] Clear Bots   [F8] Reset Dummies & DPS", _labelSmall);

            var eac = EasyAntiCheatService.Instance;
            if (eac != null)
            {
                Color eacBorder = eac.HasIntegrityViolation
                    ? new Color(1f, 0.25f, 0.25f, 0.9f)
                    : (eac.IsProtectedSessionActive || eac.IsLaunchedUnderEac
                        ? new Color(0.22f, 0.92f, 0.52f, 0.75f)
                        : new Color(0.95f, 0.72f, 0.22f, 0.65f));
                Rect eacPill = new Rect(20f, 74f, 520f, 24f);
                DrawOutlineRect(eacPill, new Color(0.06f, 0.08f, 0.12f, 0.82f), eacBorder, 1f);
                GUI.Label(new Rect(eacPill.x + 12f, eacPill.y + 3f, 496f, 18f),
                    $"ANTI-CHEAT: {eac.StatusLabel}   |   Product: {eac.ProductIdShort}", _labelSmall);

                if (eac.HasIntegrityViolation)
                {
                    Rect alert = new Rect((Screen.width - 620f) * 0.5f, 108f, 620f, 42f);
                    DrawOutlineRect(alert, new Color(0.45f, 0.06f, 0.08f, 0.95f), new Color(1f, 0.3f, 0.3f, 1f), 2f);
                    GUI.Label(alert, $"EASY ANTI-CHEAT VIOLATION: {eac.LastViolationMessage}", _labelCenter);
                }
            }

            Rect tele = new Rect(Screen.width - 250f, 16f, 230f, 78f);
            DrawOutlineRect(tele, new Color(0.06f, 0.08f, 0.12f, 0.85f), new Color(1f, 0.65f, 0.18f, 0.65f), 1.5f);
            GUI.Label(new Rect(tele.x + 12f, tele.y + 6f, 210f, 20f), $"LIVE DPS:  {CombatTelemetry.RollingDps:0.0}  (Peak {CombatTelemetry.PeakDps:0})", _labelBold);
            GUI.Label(new Rect(tele.x + 12f, tele.y + 28f, 210f, 18f), $"Kills: {CombatTelemetry.TotalKills}   |   Crits: {CombatTelemetry.TotalHeadshots}", _labelSmall);

            string waveTxt = (Spawner != null && Spawner.WavesActive)
                ? $"WAVE {Spawner.CurrentWave} ACTIVE ({Spawner.BotsRemaining} Bots)"
                : $"Waves Idle ({(Spawner != null ? Spawner.BotsRemaining : 0)} Bots)";
            GUI.Label(new Rect(tele.x + 12f, tele.y + 48f, 210f, 18f), waveTxt, _labelSmall);
        }

        private void DrawSettingsModal()
        {
            DrawRect(new Rect(0f, 0f, Screen.width, Screen.height), new Color(0.02f, 0.03f, 0.05f, 0.74f));

            float w = Mathf.Min(860f, Screen.width - 60f);
            float h = Mathf.Min(560f, Screen.height - 60f);
            Rect modal = new Rect((Screen.width - w) * 0.5f, (Screen.height - h) * 0.5f, w, h);
            DrawOutlineRect(modal, new Color(0.07f, 0.09f, 0.14f, 0.98f), new Color(0.22f, 0.82f, 1.0f, 0.85f), 2f);

            GUI.Label(new Rect(modal.x + 22f, modal.y + 14f, 400f, 28f), "PAUSED  —  SETTINGS & ARENA CONTROLS", _labelBold);

            if (GUI.Button(new Rect(modal.xMax - 126f, modal.y + 12f, 106f, 28f), "Resume [ESC]"))
            {
                SetMenuOpen(false);
                return;
            }

            // Left Panel: Full Settings
            Rect left = new Rect(modal.x + 22f, modal.y + 52f, w - 280f, h - 110f);
            DrawOutlineRect(left, new Color(0.04f, 0.06f, 0.09f, 0.92f), new Color(0.20f, 0.28f, 0.38f), 1f);

            float lx = left.x + 18f;
            float lw = left.width - 36f;
            float y = left.y + 14f;

            GUI.Label(new Rect(lx, y, lw, 22f), "AIM & CAMERA", _labelBold);
            y += 26f;

            // Mouse Sensitivity
            GUI.Label(new Rect(lx, y, 220f, 20f), $"Mouse Sensitivity:  {GameSettings.MouseSensitivity:0.00}", _labelSmall);
            float newSens = GUI.HorizontalSlider(new Rect(lx + 225f, y + 4f, lw - 225f, 18f), GameSettings.MouseSensitivity, 0.20f, 8.0f);
            if (!Mathf.Approximately(newSens, GameSettings.MouseSensitivity))
            {
                GameSettings.MouseSensitivity = newSens;
                GameSettings.Apply(CameraRig);
            }
            y += 28f;

            // ADS Sensitivity Multiplier
            GUI.Label(new Rect(lx, y, 220f, 20f), $"ADS Sensitivity Scale:  {GameSettings.AdsSensitivityMultiplier:0.00}x", _labelSmall);
            float newAds = GUI.HorizontalSlider(new Rect(lx + 225f, y + 4f, lw - 225f, 18f), GameSettings.AdsSensitivityMultiplier, 0.20f, 1.50f);
            if (!Mathf.Approximately(newAds, GameSettings.AdsSensitivityMultiplier))
            {
                GameSettings.AdsSensitivityMultiplier = newAds;
                GameSettings.Apply(CameraRig);
            }
            y += 28f;

            // Field of View
            GUI.Label(new Rect(lx, y, 220f, 20f), $"Field of View (FOV):  {Mathf.RoundToInt(GameSettings.FieldOfView)}°", _labelSmall);
            float newFov = GUI.HorizontalSlider(new Rect(lx + 225f, y + 4f, lw - 225f, 18f), GameSettings.FieldOfView, 55f, 105f);
            if (!Mathf.Approximately(newFov, GameSettings.FieldOfView))
            {
                GameSettings.FieldOfView = Mathf.Round(newFov);
                GameSettings.Apply(CameraRig);
            }
            y += 30f;

            // Invert Y & Camera Shoulder toggles
            bool newInvert = GUI.Toggle(new Rect(lx, y, 190f, 22f), GameSettings.InvertY, " Invert Mouse Y-Axis");
            if (newInvert != GameSettings.InvertY)
            {
                GameSettings.InvertY = newInvert;
                GameSettings.Apply(CameraRig);
            }

            if (GUI.Button(new Rect(lx + 225f, y - 2f, 185f, 24f), GameSettings.RightShoulder ? "Shoulder: Right [V]" : "Shoulder: Left [V]"))
            {
                GameSettings.RightShoulder = !GameSettings.RightShoulder;
                GameSettings.Apply(CameraRig);
            }
            y += 38f;

            GUI.Label(new Rect(lx, y, lw, 22f), "AUDIO & VIDEO", _labelBold);
            y += 26f;

            // Master Volume
            GUI.Label(new Rect(lx, y, 220f, 20f), $"Master Volume:  {Mathf.RoundToInt(GameSettings.MasterVolume * 100f)}%", _labelSmall);
            float newVol = GUI.HorizontalSlider(new Rect(lx + 225f, y + 4f, lw - 225f, 18f), GameSettings.MasterVolume, 0f, 1f);
            if (!Mathf.Approximately(newVol, GameSettings.MasterVolume))
            {
                GameSettings.MasterVolume = newVol;
                GameSettings.Apply(CameraRig);
            }
            y += 32f;

            // FPS Cap Buttons
            GUI.Label(new Rect(lx, y + 2f, 140f, 22f), "Frame Rate Cap:", _labelSmall);
            int[] fpsOpts = { 60, 144, 240, 0 };
            string[] fpsLabels = { "60", "144", "240", "Unlimited" };
            for (int i = 0; i < fpsOpts.Length; i++)
            {
                Rect fr = new Rect(lx + 145f + i * 92f, y, 86f, 24f);
                bool active = !GameSettings.VSync && GameSettings.TargetFps == fpsOpts[i];
                if (active) DrawRect(fr, new Color(0.18f, 0.55f, 0.85f, 0.55f));
                if (GUI.Button(fr, fpsLabels[i]))
                {
                    GameSettings.VSync = false;
                    GameSettings.TargetFps = fpsOpts[i];
                    GameSettings.Apply(CameraRig);
                }
            }
            y += 34f;

            // VSync & Fullscreen
            bool newVsync = GUI.Toggle(new Rect(lx, y, 160f, 22f), GameSettings.VSync, " Enable VSync");
            if (newVsync != GameSettings.VSync)
            {
                GameSettings.VSync = newVsync;
                GameSettings.Apply(CameraRig);
            }

            bool isFs = Screen.fullScreen;
            if (GUI.Button(new Rect(lx + 225f, y - 2f, 185f, 24f), isFs ? "Display: Fullscreen" : "Display: Windowed"))
            {
                Screen.fullScreen = !isFs;
            }
            y += 34f;

            // Quality Level
            if (QualitySettings.names.Length > 0)
            {
                GUI.Label(new Rect(lx, y + 2f, 140f, 22f), "Graphics Quality:", _labelSmall);
                int maxQ = Mathf.Min(3, QualitySettings.names.Length);
                for (int q = 0; q < maxQ; q++)
                {
                    Rect qr = new Rect(lx + 145f + q * 124f, y, 118f, 24f);
                    if (GameSettings.QualityIndex == q) DrawRect(qr, new Color(0.18f, 0.55f, 0.85f, 0.55f));
                    if (GUI.Button(qr, QualitySettings.names[q]))
                    {
                        GameSettings.QualityIndex = q;
                        GameSettings.Apply(CameraRig);
                    }
                }
            }
            y += 38f;

            GUI.Label(new Rect(lx, y, lw, 22f), "ANTI-CHEAT PROTECTION", _labelBold);
            y += 22f;
            var eacState = EasyAntiCheatService.Instance;
            string eacSummary = eacState != null
                ? $"{eacState.StatusLabel}  (Product: {eacState.ProductIdShort} / Deploy: {eacState.DeploymentIdShort})"
                : "EasyAntiCheatService unavailable";
            GUI.Label(new Rect(lx, y, lw, 34f), eacSummary, _labelSmall);

            // Right Sidebar: Arena Teleport & Enemy Spawner
            Rect side = new Rect(left.xMax + 14f, left.y, 222f, left.height);
            DrawOutlineRect(side, new Color(0.05f, 0.07f, 0.11f, 0.95f), new Color(0.22f, 0.30f, 0.42f), 1f);

            float sy = side.y + 12f;
            GUI.Label(new Rect(side.x + 12f, sy, 200f, 22f), "FAST TELEPORT ZONES", _labelBold);
            sy += 26f;

            if (GUI.Button(new Rect(side.x + 12f, sy, 198f, 28f), "Central Hub & Supply"))
            {
                Motor?.TeleportTo(new Vector3(0f, 1.2f, 0f));
                SetMenuOpen(false);
            }
            sy += 32f;
            if (GUI.Button(new Rect(side.x + 12f, sy, 198f, 28f), "North Ballistics Range"))
            {
                Motor?.TeleportTo(new Vector3(0f, 1.2f, 10f));
                SetMenuOpen(false);
            }
            sy += 32f;
            if (GUI.Button(new Rect(side.x + 12f, sy, 198f, 28f), "East Tower Summit (19m)"))
            {
                Motor?.TeleportTo(new Vector3(55f, 20.5f, 14f));
                SetMenuOpen(false);
            }
            sy += 32f;
            if (GUI.Button(new Rect(side.x + 12f, sy, 198f, 28f), "South Combat Bunker"))
            {
                Motor?.TeleportTo(new Vector3(-20f, 5.2f, -40f));
                SetMenuOpen(false);
            }
            sy += 42f;

            GUI.Label(new Rect(side.x + 12f, sy, 200f, 22f), "ENEMY & RANGE TOOLS", _labelBold);
            sy += 26f;

            if (Spawner != null)
            {
                if (GUI.Button(new Rect(side.x + 12f, sy, 198f, 28f), Spawner.WavesActive ? "Stop Wave Survival [F5]" : "Start Wave Survival [F5]"))
                    Spawner.ToggleWaves();
                sy += 32f;
                if (GUI.Button(new Rect(side.x + 12f, sy, 96f, 26f), "+ Striker"))
                    Spawner.SpawnSingleTestBot(BotArchetype.Striker);
                if (GUI.Button(new Rect(side.x + 114f, sy, 96f, 26f), "+ Rusher"))
                    Spawner.SpawnSingleTestBot(BotArchetype.Rusher);
                sy += 30f;
                if (GUI.Button(new Rect(side.x + 12f, sy, 96f, 26f), "+ Heavy"))
                    Spawner.SpawnSingleTestBot(BotArchetype.Juggernaut);
                if (GUI.Button(new Rect(side.x + 114f, sy, 96f, 26f), "+ Sniper"))
                    Spawner.SpawnSingleTestBot(BotArchetype.Marksman);
                sy += 32f;
                if (GUI.Button(new Rect(side.x + 12f, sy, 198f, 26f), "Clear All Bots [F7]"))
                    Spawner.ClearAllBots();
                sy += 30f;
                if (GUI.Button(new Rect(side.x + 12f, sy, 198f, 26f), "Reset Dummies & DPS [F8]"))
                    Spawner.ResetAllDummies();
            }

            // Bottom Action Bar
            float by = modal.yMax - 44f;
            if (GUI.Button(new Rect(modal.x + 22f, by, 140f, 30f), "Reset Defaults"))
            {
                GameSettings.ResetToDefaults(CameraRig);
            }
            if (GUI.Button(new Rect(modal.x + 174f, by, 140f, 30f), "Save & Resume"))
            {
                SetMenuOpen(false);
            }
            if (GUI.Button(new Rect(modal.xMax - 142f, by, 120f, 30f), "Quit Game"))
            {
                GameSettings.Save(CameraRig);
                Application.Quit();
            }
        }
    }
}
