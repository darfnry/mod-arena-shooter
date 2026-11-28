using System;
using System.Collections.Generic;
using UnityEngine;

namespace ModArena.Core
{
    public enum HitZoneType
    {
        Body,
        Head,
        Limb,
        Prop
    }

    public struct DamageInfo
    {
        public float BaseDamage;
        public Vector3 HitPoint;
        public Vector3 HitNormal;
        public Vector3 Direction;
        public GameObject Attacker;
        public HitZoneType Zone;
        public bool IsExplosion;
        public float KnockbackForce;
    }

    public struct DamageReport
    {
        public HealthComponent Victim;
        public float FinalDamage;
        public Vector3 HitPoint;
        public bool WasHeadshot;
        public bool Killed;
    }

    public class HitboxZone : MonoBehaviour
    {
        public HealthComponent OwnerHealth;
        public HitZoneType Zone = HitZoneType.Body;
        public float DamageMultiplier = 1.0f;

        public DamageReport ApplyHit(DamageInfo info)
        {
            if (OwnerHealth == null) return default;
            info.Zone = Zone;
            info.BaseDamage *= DamageMultiplier;
            return OwnerHealth.TakeDamage(info);
        }
    }

    public class HealthComponent : MonoBehaviour
    {
        [Header("Health & Shield")]
        public string EntityName = "Target";
        public bool IsPlayer = false;
        public bool IsTrainingDummy = false;
        public float MaxHealth = 100f;
        public float CurrentHealth = 100f;
        public float MaxShield = 0f;
        public float CurrentShield = 0f;
        public float ShieldRegenDelay = 4.0f;
        public float ShieldRegenRate = 20.0f;
        public bool AutoReviveDummy = false;
        public float DummyReviveDelay = 2.2f;

        public bool IsDead { get; private set; }
        public Transform HeadTransform;

        public event Action<DamageReport> OnDamaged;
        public event Action<HealthComponent> OnDied;
        public event Action<HealthComponent> OnRevived;

        private float _lastDamageTime;
        private float _deadTimer;
        private Renderer[] _renderers;
        private Color[] _baseColors;
        private float _flashTimer;

        public static readonly List<HealthComponent> ActiveEntities = new List<HealthComponent>();
        public static event Action<DamageReport> OnAnyEntityDamaged;

        private void Awake()
        {
            CurrentHealth = MaxHealth;
            CurrentShield = MaxShield;
            CacheRenderers();
        }

        public void CacheRenderers()
        {
            _renderers = GetComponentsInChildren<Renderer>(true);
            _baseColors = new Color[_renderers.Length];
            for (int i = 0; i < _renderers.Length; i++)
            {
                if (_renderers[i] != null && _renderers[i].sharedMaterial != null && _renderers[i].sharedMaterial.HasProperty("_BaseColor"))
                {
                    _baseColors[i] = _renderers[i].sharedMaterial.GetColor("_BaseColor");
                }
                else
                {
                    _baseColors[i] = Color.white;
                }
            }
        }

        private void OnEnable()
        {
            if (!ActiveEntities.Contains(this))
                ActiveEntities.Add(this);
        }

        private void OnDisable()
        {
            ActiveEntities.Remove(this);
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (IsDead)
            {
                if (AutoReviveDummy)
                {
                    _deadTimer += dt;
                    if (_deadTimer >= DummyReviveDelay)
                    {
                        Revive();
                    }
                }
                return;
            }

            if (MaxShield > 0f && CurrentShield < MaxShield && Time.time - _lastDamageTime >= ShieldRegenDelay)
            {
                CurrentShield = Mathf.Min(MaxShield, CurrentShield + ShieldRegenRate * dt);
            }

            if (_flashTimer > 0f)
            {
                _flashTimer -= dt;
                if (_flashTimer <= 0f)
                {
                    RestoreColors();
                }
            }
        }

        public DamageReport TakeDamage(DamageInfo info)
        {
            if (IsDead) return default;

            _lastDamageTime = Time.time;
            float dmg = Mathf.Max(0.5f, info.BaseDamage);
            float remaining = dmg;

            if (CurrentShield > 0f)
            {
                float absorbed = Mathf.Min(CurrentShield, remaining);
                CurrentShield -= absorbed;
                remaining -= absorbed;
            }

            CurrentHealth = Mathf.Max(0f, CurrentHealth - remaining);
            bool killed = CurrentHealth <= 0.001f;

            TriggerHitFlash();

            var report = new DamageReport
            {
                Victim = this,
                FinalDamage = dmg,
                HitPoint = info.HitPoint,
                WasHeadshot = info.Zone == HitZoneType.Head,
                Killed = killed
            };

            if (!IsPlayer)
            {
                DamagePopupManager.SpawnPopup(info.HitPoint, dmg, report.WasHeadshot, killed);
                CombatTelemetry.RecordDamage(dmg, report.WasHeadshot, killed);
            }

            OnDamaged?.Invoke(report);
            OnAnyEntityDamaged?.Invoke(report);

            if (killed)
            {
                Die();
            }

            return report;
        }

        public void Heal(float amount)
        {
            if (IsDead || amount <= 0f) return;
            CurrentHealth = Mathf.Min(MaxHealth, CurrentHealth + amount);
        }

        public void RestoreFull()
        {
            IsDead = false;
            CurrentHealth = MaxHealth;
            CurrentShield = MaxShield;
            RestoreColors();
        }

        private void Die()
        {
            IsDead = true;
            _deadTimer = 0f;
            RestoreColors();
            OnDied?.Invoke(this);

            if (AutoReviveDummy)
            {
                // Tilt dummy backward visually while knocked down
                transform.localRotation *= Quaternion.Euler(-75f, 0f, 0f);
            }
        }

        public void Revive()
        {
            if (AutoReviveDummy)
            {
                Vector3 euler = transform.localEulerAngles;
                transform.localRotation = Quaternion.Euler(0f, euler.y, 0f);
            }
            RestoreFull();
            OnRevived?.Invoke(this);
        }

        private void TriggerHitFlash()
        {
            if (_renderers == null || IsPlayer) return;
            _flashTimer = 0.07f;
            for (int i = 0; i < _renderers.Length; i++)
            {
                var r = _renderers[i];
                if (r == null) continue;
                var mat = r.material;
                if (mat.HasProperty("_BaseColor"))
                    mat.SetColor("_BaseColor", Color.white);
            }
        }

        private void RestoreColors()
        {
            if (_renderers == null) return;
            for (int i = 0; i < _renderers.Length && i < _baseColors.Length; i++)
            {
                var r = _renderers[i];
                if (r == null) continue;
                var mat = r.material;
                if (mat.HasProperty("_BaseColor"))
                    mat.SetColor("_BaseColor", _baseColors[i]);
            }
        }
    }

    public static class CombatTelemetry
    {
        private struct HitSample
        {
            public float Time;
            public float Damage;
        }

        private static readonly List<HitSample> Samples = new List<HitSample>();
        public static float RollingDps { get; private set; }
        public static float PeakDps { get; private set; }
        public static int TotalKills { get; private set; }
        public static int TotalHeadshots { get; private set; }
        public static float LastHitTime { get; private set; }
        public static bool LastHitWasHeadshot { get; private set; }
        public static bool LastHitWasKill { get; private set; }

        public static void RecordDamage(float damage, bool headshot, bool killed)
        {
            float now = Time.unscaledTime;
            Samples.Add(new HitSample { Time = now, Damage = damage });
            LastHitTime = now;
            LastHitWasHeadshot = headshot;
            LastHitWasKill = killed;
            if (headshot) TotalHeadshots++;
            if (killed) TotalKills++;
        }

        public static void Tick()
        {
            float now = Time.unscaledTime;
            const float window = 3.0f;
            float sum = 0f;
            for (int i = Samples.Count - 1; i >= 0; i--)
            {
                if (now - Samples[i].Time > window)
                    Samples.RemoveAt(i);
                else
                    sum += Samples[i].Damage;
            }
            RollingDps = sum / window;
            if (RollingDps > PeakDps) PeakDps = RollingDps;
        }

        public static void ResetStats()
        {
            Samples.Clear();
            RollingDps = 0f;
            PeakDps = 0f;
            TotalKills = 0;
            TotalHeadshots = 0;
        }
    }

    public static class DamagePopupManager
    {
        public struct PopupEntry
        {
            public Vector3 WorldPos;
            public string Text;
            public Color Color;
            public float SpawnTime;
            public float Duration;
            public bool IsCrit;
        }

        public static readonly List<PopupEntry> ActivePopups = new List<PopupEntry>();

        public static void SpawnPopup(Vector3 pos, float dmg, bool headshot, bool killed)
        {
            if (ActivePopups.Count > 45)
                ActivePopups.RemoveAt(0);

            ActivePopups.Add(new PopupEntry
            {
                WorldPos = pos + new Vector3(UnityEngine.Random.Range(-0.25f, 0.25f), 0.35f, UnityEngine.Random.Range(-0.25f, 0.25f)),
                Text = headshot ? $"{Mathf.RoundToInt(dmg)} CRIT!" : Mathf.RoundToInt(dmg).ToString(),
                Color = killed ? new Color(1f, 0.28f, 0.25f) : (headshot ? new Color(1f, 0.85f, 0.15f) : Color.white),
                SpawnTime = Time.unscaledTime,
                Duration = 0.85f,
                IsCrit = headshot || killed
            });
        }

        public static void Tick(float unscaledDt)
        {
            float now = Time.unscaledTime;
            for (int i = ActivePopups.Count - 1; i >= 0; i--)
            {
                var p = ActivePopups[i];
                if (now - p.SpawnTime >= p.Duration)
                {
                    ActivePopups.RemoveAt(i);
                    continue;
                }
                p.WorldPos += Vector3.up * (1.35f * unscaledDt);
                ActivePopups[i] = p;
            }
        }
    }
}
