using System;
using System.Collections.Generic;
using UnityEngine;
using ModArena.Core;
using ModArena.Player;

namespace ModArena.Weapons
{
    public struct WeaponFireEvent
    {
        public WeaponDefinition Weapon;
        public Vector3 MuzzlePos;
        public Vector3 AimDir;
    }

    public class WeaponController : MonoBehaviour
    {
        public ThirdPersonMotor Motor;
        public ThirdPersonCamera CameraRig;
        public WeaponDefinition[] Arsenal;
        public int CurrentWeaponIndex { get; private set; }
        public WeaponDefinition CurrentWeapon => Arsenal[CurrentWeaponIndex];

        public int[] MagazineAmmo { get; private set; }
        public bool IsReloading { get; private set; }
        public float ReloadProgress01 { get; private set; }
        public float CurrentSpreadDegrees { get; private set; }

        public event Action<WeaponFireEvent> OnWeaponFired;

        private float _fireCooldown;
        private float _reloadTimer;
        private float _reloadDuration;
        private float _bloomDegrees;
        private Vector3 _weaponKickLocalOffset;
        private Transform[] _weaponModels;
        private Transform[] _muzzlePoints;

        private void Start()
        {
            if (Motor == null) Motor = GetComponent<ThirdPersonMotor>();
            if (Arsenal == null || Arsenal.Length == 0)
                Arsenal = WeaponDefinition.CreateDefaultArsenal();

            MagazineAmmo = new int[Arsenal.Length];
            for (int i = 0; i < Arsenal.Length; i++)
                MagazineAmmo[i] = Arsenal[i].MagazineSize;

            BuildWeaponModels();
            EquipWeapon(0);

            HealthComponent.OnAnyEntityDamaged += HandleAnyEntityDamaged;
        }

        private void OnDestroy()
        {
            HealthComponent.OnAnyEntityDamaged -= HandleAnyEntityDamaged;
        }

        private void HandleAnyEntityDamaged(DamageReport report)
        {
            if (report.Victim == null || report.Victim.IsPlayer) return;

            // Hitmarker audio feedback + LifeSteal mod hook
            if (report.WasHeadshot)
                ProceduralAudio.Play2D("headshot", 0.55f, 1.0f);
            else
                ProceduralAudio.Play2D("hit", 0.40f, 1.0f);

            if (Motor != null && Motor.Stats.LifeStealRatio > 0f && Motor.Health != null)
            {
                Motor.Health.Heal(report.FinalDamage * Motor.Stats.LifeStealRatio);
            }
        }

        public void RefillAllAmmo()
        {
            for (int i = 0; i < Arsenal.Length; i++)
                MagazineAmmo[i] = Arsenal[i].MagazineSize;
            IsReloading = false;
        }

        public void EquipWeapon(int index)
        {
            if (Arsenal == null || Arsenal.Length == 0) return;
            index = ((index % Arsenal.Length) + Arsenal.Length) % Arsenal.Length;
            CurrentWeaponIndex = index;
            IsReloading = false;
            _reloadTimer = 0f;
            _bloomDegrees = 0f;

            if (_weaponModels != null)
            {
                for (int i = 0; i < _weaponModels.Length; i++)
                {
                    if (_weaponModels[i] != null)
                        _weaponModels[i].gameObject.SetActive(i == CurrentWeaponIndex);
                }
            }

            if (CameraRig != null)
            {
                CameraRig.SetWeaponAdsZoom(CurrentWeapon.AdsZoomFactor);
            }
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (Arsenal == null || Arsenal.Length == 0) return;

            if (_fireCooldown > 0f)
                _fireCooldown -= dt;

            // Weapon switching (1-5 or ScrollWheel)
            if (!ThirdPersonCamera.CursorUnlockedForMenu)
            {
                if (Input.GetKeyDown(KeyCode.Alpha1)) EquipWeapon(0);
                if (Input.GetKeyDown(KeyCode.Alpha2)) EquipWeapon(1);
                if (Input.GetKeyDown(KeyCode.Alpha3)) EquipWeapon(2);
                if (Input.GetKeyDown(KeyCode.Alpha4)) EquipWeapon(3);
                if (Input.GetKeyDown(KeyCode.Alpha5)) EquipWeapon(4);

                float scroll = Input.GetAxis("Mouse ScrollWheel");
                if (scroll > 0.02f) EquipWeapon(CurrentWeaponIndex - 1);
                else if (scroll < -0.02f) EquipWeapon(CurrentWeaponIndex + 1);
            }

            var w = CurrentWeapon;
            var stats = Motor != null ? Motor.Stats : new PlayerStats();

            if (stats.NoReload)
            {
                MagazineAmmo[CurrentWeaponIndex] = w.MagazineSize;
                IsReloading = false;
            }

            // Reload logic
            if (IsReloading)
            {
                _reloadTimer += dt;
                ReloadProgress01 = Mathf.Clamp01(_reloadTimer / Mathf.Max(0.1f, _reloadDuration));
                if (_reloadTimer >= _reloadDuration)
                {
                    MagazineAmmo[CurrentWeaponIndex] = w.MagazineSize;
                    IsReloading = false;
                    ReloadProgress01 = 1f;
                }
            }
            else if (!ThirdPersonCamera.CursorUnlockedForMenu)
            {
                if (Input.GetKeyDown(KeyCode.R) && MagazineAmmo[CurrentWeaponIndex] < w.MagazineSize)
                {
                    StartReload();
                }
            }

            // Compute current dynamic spread
            bool aiming = CameraRig != null && CameraRig.IsAiming;
            float baseSpread = aiming ? w.AdsSpreadDegrees : w.HipSpreadDegrees;
            float movePenalty = (Motor != null ? Motor.PlanarVelocity.magnitude * 0.12f : 0f) + (Motor != null && !Motor.IsGrounded ? 1.1f : 0f);
            if (aiming) movePenalty *= 0.35f;

            _bloomDegrees = Mathf.MoveTowards(_bloomDegrees, 0f, dt * 6.5f);
            CurrentSpreadDegrees = (baseSpread + _bloomDegrees + movePenalty) * stats.SpreadMultiplier;

            // Trigger fire
            if (!ThirdPersonCamera.CursorUnlockedForMenu && !IsReloading)
            {
                bool trigger = w.Automatic ? Input.GetMouseButton(0) : Input.GetMouseButtonDown(0);
                if (trigger && _fireCooldown <= 0f)
                {
                    if (MagazineAmmo[CurrentWeaponIndex] <= 0 && !stats.InfiniteAmmo && !stats.NoReload)
                    {
                        StartReload();
                    }
                    else
                    {
                        FireCurrentWeapon(w, stats);
                    }
                }
            }

            // Animate weapon kickback recovery
            _weaponKickLocalOffset = Vector3.Lerp(_weaponKickLocalOffset, Vector3.zero, dt * 16f);
            if (_weaponModels != null && _weaponModels[CurrentWeaponIndex] != null)
            {
                float reloadTilt = IsReloading ? -28f : 0f;
                _weaponModels[CurrentWeaponIndex].localPosition = _weaponKickLocalOffset;
                _weaponModels[CurrentWeaponIndex].localRotation = Quaternion.Lerp(
                    _weaponModels[CurrentWeaponIndex].localRotation,
                    Quaternion.Euler(reloadTilt, 0f, 0f),
                    dt * 14f);
            }
        }

        public void StartReload()
        {
            if (IsReloading) return;
            var stats = Motor != null ? Motor.Stats : new PlayerStats();
            if (stats.NoReload) return;

            IsReloading = true;
            _reloadTimer = 0f;
            _reloadDuration = CurrentWeapon.ReloadDuration / Mathf.Max(0.2f, stats.ReloadSpeedMultiplier);
            ReloadProgress01 = 0f;
            ProceduralAudio.Play2D("reload", 0.45f, 1.0f);
        }

        private void FireCurrentWeapon(WeaponDefinition w, PlayerStats stats)
        {
            if (!stats.InfiniteAmmo && !stats.NoReload)
            {
                MagazineAmmo[CurrentWeaponIndex] = Mathf.Max(0, MagazineAmmo[CurrentWeaponIndex] - 1);
            }

            float rpm = w.FireRateRpm * Mathf.Max(0.15f, stats.FireRateMultiplier);
            _fireCooldown = 60f / rpm;

            Transform muzzle = (_muzzlePoints != null && _muzzlePoints[CurrentWeaponIndex] != null)
                ? _muzzlePoints[CurrentWeaponIndex]
                : transform;

            Vector3 muzzlePos = muzzle.position;
            Vector3 targetPoint = CameraRig != null ? CameraRig.AimWorldPoint : (muzzlePos + transform.forward * 80f);
            Vector3 baseAimDir = (targetPoint - muzzlePos).normalized;
            if (baseAimDir.sqrMagnitude < 0.01f) baseAimDir = transform.forward;

            ProceduralAudio.Play3D(w.SoundKey, muzzlePos, 0.72f, 0.05f);
            ImpactBurstVfx.Spawn(muzzlePos, baseAimDir, w.AccentColor, 0.22f, 0.06f);

            int totalPellets = Mathf.Max(1, w.PelletsPerShot + stats.BonusProjectiles);
            float dmgPerShot = w.Damage * stats.DamageMultiplier;

            for (int p = 0; p < totalPellets; p++)
            {
                Vector3 shotDir = ApplyConeSpread(baseAimDir, CurrentSpreadDegrees);

                if (w.UsesProjectile)
                {
                    float speed = w.ProjectileSpeed * stats.ProjectileSpeedMultiplier;
                    float radius = Mathf.Max(w.SplashRadius, stats.ExplosiveRadius);
                    PlasmaProjectile.Spawn(
                        muzzlePos,
                        shotDir * speed,
                        w.ProjectileGravity,
                        dmgPerShot,
                        radius,
                        w.Knockback,
                        stats.RicochetBounces,
                        gameObject,
                        w.AccentColor,
                        false);
                }
                else
                {
                    FireHitscanRay(muzzlePos, shotDir, w, dmgPerShot, stats.RicochetBounces, stats);
                }
            }

            // Recoil & bloom
            _bloomDegrees = Mathf.Min(w.MaxBloomDegrees, _bloomDegrees + w.BloomPerShot);
            _weaponKickLocalOffset += new Vector3(0f, 0.02f, -0.11f);
            if (CameraRig != null)
            {
                float recMul = stats.RecoilMultiplier * (CameraRig.IsAiming ? 0.72f : 1.0f);
                float hKick = UnityEngine.Random.Range(-w.HorizontalRecoil, w.HorizontalRecoil) * recMul;
                CameraRig.AddRecoil(w.VerticalRecoil * recMul, hKick);
            }

            OnWeaponFired?.Invoke(new WeaponFireEvent
            {
                Weapon = w,
                MuzzlePos = muzzlePos,
                AimDir = baseAimDir
            });

            if (MagazineAmmo[CurrentWeaponIndex] <= 0 && !stats.InfiniteAmmo && !stats.NoReload)
            {
                StartReload();
            }
        }

        private void FireHitscanRay(Vector3 origin, Vector3 dir, WeaponDefinition w, float dmg, int bouncesLeft, PlayerStats stats)
        {
            float remainingRange = w.Range;
            Vector3 currOrigin = origin;
            Vector3 currDir = dir;

            for (int seg = 0; seg <= bouncesLeft; seg++)
            {
                RaycastHit[] hits = Physics.RaycastAll(currOrigin, currDir, remainingRange, ~0, QueryTriggerInteraction.Ignore);
                Array.Sort(hits, (a, b) => a.distance.CompareTo(b.distance));

                bool stopRay = false;
                Vector3 endPoint = currOrigin + currDir * remainingRange;
                RaycastHit bounceHit = default;
                bool canBounce = false;

                for (int i = 0; i < hits.Length; i++)
                {
                    var h = hits[i];
                    if (h.transform.IsChildOf(transform)) continue;

                    endPoint = h.point;
                    var hb = h.collider.GetComponent<HitboxZone>();
                    var hc = hb != null ? hb.OwnerHealth : h.collider.GetComponentInParent<HealthComponent>();

                    if (hc != null && !hc.IsPlayer)
                    {
                        float zoneMul = (hb != null && hb.Zone == HitZoneType.Head) ? w.HeadshotMultiplier : (hb != null ? hb.DamageMultiplier : 1.0f);
                        hc.TakeDamage(new DamageInfo
                        {
                            BaseDamage = dmg * zoneMul,
                            HitPoint = h.point,
                            HitNormal = h.normal,
                            Direction = currDir,
                            Attacker = gameObject,
                            Zone = hb != null ? hb.Zone : HitZoneType.Body,
                            KnockbackForce = w.Knockback
                        });

                        ImpactBurstVfx.Spawn(h.point, h.normal, w.AccentColor, 0.26f, 0.12f);

                        if (stats.ExplosiveRadius > 0.2f)
                        {
                            ExplosionHelper.TriggerExplosion(
                                h.point,
                                stats.ExplosiveRadius,
                                dmg * stats.ExplosiveDamageRatio,
                                w.Knockback,
                                gameObject,
                                new Color(1f, 0.55f, 0.15f),
                                false);
                        }

                        if (!w.PiercingHitscan)
                        {
                            stopRay = true;
                            break;
                        }
                    }
                    else
                    {
                        // Hit world geometry or prop
                        var rb = h.collider.attachedRigidbody;
                        if (rb != null && !rb.isKinematic)
                        {
                            rb.AddForceAtPosition(currDir * (w.Knockback * 12f), h.point, ForceMode.Impulse);
                        }

                        ImpactBurstVfx.Spawn(h.point, h.normal, w.AccentColor, 0.22f, 0.12f);

                        if (stats.ExplosiveRadius > 0.2f)
                        {
                            ExplosionHelper.TriggerExplosion(
                                h.point,
                                stats.ExplosiveRadius,
                                dmg * stats.ExplosiveDamageRatio,
                                w.Knockback,
                                gameObject,
                                new Color(1f, 0.55f, 0.15f),
                                false);
                        }

                        bounceHit = h;
                        canBounce = seg < bouncesLeft;
                        stopRay = true;
                        break;
                    }
                }

                float tracerWidth = w.Archetype == WeaponArchetype.RailSniper ? 0.085f : 0.038f;
                float tracerLife = w.Archetype == WeaponArchetype.RailSniper ? 0.20f : 0.08f;
                TracerLineVfx.Spawn(currOrigin, endPoint, w.AccentColor, tracerWidth, tracerLife);

                if (canBounce)
                {
                    remainingRange = Mathf.Max(8f, remainingRange - bounceHit.distance);
                    currOrigin = bounceHit.point + bounceHit.normal * 0.05f;
                    currDir = Vector3.Reflect(currDir, bounceHit.normal);
                }
                else if (stopRay || seg == bouncesLeft)
                {
                    break;
                }
            }
        }

        private static Vector3 ApplyConeSpread(Vector3 dir, float spreadDegrees)
        {
            if (spreadDegrees <= 0.001f) return dir;
            float rad = spreadDegrees * Mathf.Deg2Rad;
            Vector2 circle = UnityEngine.Random.insideUnitCircle * Mathf.Tan(rad);
            Quaternion basis = Quaternion.LookRotation(dir);
            return (basis * new Vector3(circle.x, circle.y, 1f)).normalized;
        }

        private void BuildWeaponModels()
        {
            Transform mount = (Motor != null && Motor.WeaponMountPoint != null) ? Motor.WeaponMountPoint : transform;
            _weaponModels = new Transform[Arsenal.Length];
            _muzzlePoints = new Transform[Arsenal.Length];

            Material gunMetal = ProceduralVisuals.GetLitMaterial("GunMetal", new Color(0.14f, 0.16f, 0.20f), 0.65f, 0.55f);
            Material gunGrip = ProceduralVisuals.GetLitMaterial("GunGrip", new Color(0.08f, 0.09f, 0.11f), 0.30f, 0.15f);

            for (int i = 0; i < Arsenal.Length; i++)
            {
                var w = Arsenal[i];
                var root = new GameObject($"WeaponModel_{w.Id}").transform;
                root.SetParent(mount, false);

                Material accent = ProceduralVisuals.GetEmissiveMaterial($"WepAccent_{w.Id}", w.AccentColor, w.AccentColor, 2.2f);

                float barrelLen = 0.55f;
                float bodyLen = 0.42f;
                float bodyHeight = 0.13f;
                float barrelThickness = 0.055f;

                switch (w.Archetype)
                {
                    case WeaponArchetype.Shotgun:
                        barrelLen = 0.62f; bodyLen = 0.44f; barrelThickness = 0.08f;
                        break;
                    case WeaponArchetype.SubmachineGun:
                        barrelLen = 0.34f; bodyLen = 0.30f; bodyHeight = 0.12f;
                        break;
                    case WeaponArchetype.RailSniper:
                        barrelLen = 0.88f; bodyLen = 0.50f; barrelThickness = 0.048f;
                        break;
                    case WeaponArchetype.RocketLauncher:
                        barrelLen = 0.72f; bodyLen = 0.58f; bodyHeight = 0.18f; barrelThickness = 0.14f;
                        break;
                }

                ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Receiver", root, new Vector3(0f, 0f, 0.12f), new Vector3(0.09f, bodyHeight, bodyLen), gunMetal);
                ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Grip", root, new Vector3(0f, -0.10f, -0.02f), new Vector3(0.06f, 0.14f, 0.07f), gunGrip);
                ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Magazine", root, new Vector3(0f, -0.12f, 0.18f), new Vector3(0.055f, 0.16f, 0.08f), gunGrip);
                ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Barrel", root, new Vector3(0f, 0.02f, 0.16f + barrelLen * 0.5f), new Vector3(barrelThickness, barrelThickness, barrelLen), gunMetal);
                ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "EnergyStrip", root, new Vector3(0f, bodyHeight * 0.52f, 0.15f), new Vector3(0.045f, 0.025f, bodyLen * 0.8f), accent);

                if (w.Archetype == WeaponArchetype.RailSniper)
                {
                    ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Scope", root, new Vector3(0f, 0.11f, 0.14f), new Vector3(0.06f, 0.06f, 0.24f), gunGrip);
                }

                var muzzle = new GameObject("MuzzlePoint").transform;
                muzzle.SetParent(root, false);
                muzzle.localPosition = new Vector3(0f, 0.02f, 0.18f + barrelLen);

                _weaponModels[i] = root;
                _muzzlePoints[i] = muzzle;
            }
        }
    }
}
