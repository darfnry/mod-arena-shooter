using System.Collections.Generic;
using UnityEngine;
using ModArena.Core;

namespace ModArena.Weapons
{
    public class TracerLineVfx : MonoBehaviour
    {
        private LineRenderer _line;
        private Color _baseColor;
        private float _duration;
        private float _elapsed;

        public static void Spawn(Vector3 start, Vector3 end, Color color, float width = 0.045f, float duration = 0.09f)
        {
            var go = new GameObject("BulletTracer");
            var vfx = go.AddComponent<TracerLineVfx>();
            vfx.Init(start, end, color, width, duration);
        }

        private void Init(Vector3 start, Vector3 end, Color color, float width, float duration)
        {
            _baseColor = color;
            _duration = duration;
            _line = gameObject.AddComponent<LineRenderer>();
            _line.positionCount = 2;
            _line.SetPosition(0, start);
            _line.SetPosition(1, end);
            _line.startWidth = width;
            _line.endWidth = width * 0.35f;
            _line.material = new Material(ProceduralVisuals.GetUnlitShader());
            ProceduralVisuals.SetColor(_line.material, color);
            _line.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
            _line.receiveShadows = false;
        }

        private void Update()
        {
            _elapsed += Time.deltaTime;
            float t = Mathf.Clamp01(_elapsed / _duration);
            if (t >= 1f)
            {
                Destroy(gameObject);
                return;
            }
            Color c = Color.Lerp(_baseColor, new Color(_baseColor.r, _baseColor.g, _baseColor.b, 0f), t);
            ProceduralVisuals.SetColor(_line.material, c);
            _line.startWidth *= (1f - Time.deltaTime * 8f);
        }
    }

    public class ImpactBurstVfx : MonoBehaviour
    {
        private float _duration = 0.22f;
        private float _elapsed;
        private Vector3 _maxScale;
        private Renderer _renderer;
        private Color _color;

        public static void Spawn(Vector3 pos, Vector3 normal, Color color, float size = 0.32f, float duration = 0.16f)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            go.name = "ImpactSpark";
            var col = go.GetComponent<Collider>();
            if (col != null) Destroy(col);

            go.transform.position = pos + normal * 0.03f;
            go.transform.localScale = Vector3.one * (size * 0.25f);

            var vfx = go.AddComponent<ImpactBurstVfx>();
            vfx._duration = duration;
            vfx._maxScale = Vector3.one * size;
            vfx._color = color;
            vfx._renderer = go.GetComponent<Renderer>();
            vfx._renderer.sharedMaterial = new Material(ProceduralVisuals.GetUnlitShader());
            ProceduralVisuals.SetColor(vfx._renderer.sharedMaterial, color);
        }

        private void Update()
        {
            _elapsed += Time.deltaTime;
            float t = Mathf.Clamp01(_elapsed / _duration);
            if (t >= 1f)
            {
                Destroy(gameObject);
                return;
            }
            transform.localScale = Vector3.Lerp(Vector3.one * 0.05f, _maxScale, Mathf.Sin(t * Mathf.PI));
        }
    }

    public static class ExplosionHelper
    {
        public static void TriggerExplosion(
            Vector3 center,
            float radius,
            float maxDamage,
            float knockback,
            GameObject attacker,
            Color blastColor,
            bool damagePlayerSelf = false)
        {
            ProceduralAudio.Play3D("explosion", center, 0.85f, 0.08f);
            ImpactBurstVfx.Spawn(center, Vector3.up, blastColor, radius * 1.65f, 0.28f);

            // Brief flash light
            var lightGo = new GameObject("BlastLight");
            lightGo.transform.position = center + Vector3.up * 0.4f;
            var light = lightGo.AddComponent<Light>();
            light.type = LightType.Point;
            light.color = blastColor;
            light.range = radius * 2.5f;
            light.intensity = 5.5f;
            Object.Destroy(lightGo, 0.14f);

            Collider[] cols = Physics.OverlapSphere(center, radius, ~0, QueryTriggerInteraction.Ignore);
            HashSet<HealthComponent> hitHealths = new HashSet<HealthComponent>();

            for (int i = 0; i < cols.Length; i++)
            {
                var c = cols[i];
                var hb = c.GetComponent<HitboxZone>();
                HealthComponent hc = hb != null ? hb.OwnerHealth : c.GetComponentInParent<HealthComponent>();

                if (hc != null && !hitHealths.Contains(hc))
                {
                    if (hc.IsPlayer && !damagePlayerSelf && attacker != null && hc.gameObject == attacker)
                    {
                        // Rocket jump impulse without lethal self-damage!
                        var motor = hc.GetComponent<ModArena.Player.ThirdPersonMotor>();
                        if (motor != null)
                        {
                            Vector3 dir = (hc.transform.position + Vector3.up * 1.0f - center);
                            float dist = dir.magnitude;
                            float falloff = Mathf.Clamp01(1f - dist / (radius * 1.15f));
                            motor.AddImpulse(dir.normalized * (knockback * 0.85f * falloff) + Vector3.up * (7.5f * falloff), 0.18f);
                        }
                        hitHealths.Add(hc);
                        continue;
                    }

                    hitHealths.Add(hc);
                    Vector3 closest = c.ClosestPoint(center);
                    float distToTarget = Vector3.Distance(center, closest);
                    float falloffDmg = Mathf.Clamp01(1f - (distToTarget / radius) * 0.7f);

                    hc.TakeDamage(new DamageInfo
                    {
                        BaseDamage = maxDamage * falloffDmg,
                        HitPoint = closest + Vector3.up * 0.4f,
                        HitNormal = (closest - center).normalized,
                        Direction = (closest - center).normalized,
                        Attacker = attacker,
                        Zone = HitZoneType.Body,
                        IsExplosion = true,
                        KnockbackForce = knockback * falloffDmg
                    });
                }

                var rb = c.attachedRigidbody;
                if (rb != null && !rb.isKinematic)
                {
                    rb.AddExplosionForce(knockback * 45f, center, radius, 1.1f, ForceMode.Impulse);
                }
            }
        }
    }

    public class PlasmaProjectile : MonoBehaviour
    {
        public Vector3 Velocity;
        public float Gravity = 4.2f;
        public float DirectDamage = 115f;
        public float SplashRadius = 6.0f;
        public float Knockback = 18f;
        public int RemainingBounces = 0;
        public GameObject Owner;
        public Color Color = new Color(1f, 0.28f, 0.32f);
        public bool DamagePlayer = false;

        private float _lifeTime = 6.0f;
        private Vector3 _prevPos;

        public static void Spawn(
            Vector3 startPos,
            Vector3 velocity,
            float gravity,
            float damage,
            float splashRadius,
            float knockback,
            int bounces,
            GameObject owner,
            Color color,
            bool damagePlayer = false)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            go.name = "PlasmaProjectile";
            var col = go.GetComponent<Collider>();
            if (col != null) Destroy(col);
            go.transform.position = startPos;
            go.transform.localScale = Vector3.one * (splashRadius > 2f ? 0.28f : 0.16f);

            var r = go.GetComponent<Renderer>();
            r.sharedMaterial = ProceduralVisuals.GetEmissiveMaterial($"Proj_{color}", color, color, 2.8f);

            var trail = go.AddComponent<TrailRenderer>();
            trail.time = 0.18f;
            trail.startWidth = splashRadius > 2f ? 0.20f : 0.10f;
            trail.endWidth = 0.01f;
            trail.material = ProceduralVisuals.GetUnlitMaterial($"Trail_{color}", color);

            var proj = go.AddComponent<PlasmaProjectile>();
            proj.Velocity = velocity;
            proj.Gravity = gravity;
            proj.DirectDamage = damage;
            proj.SplashRadius = splashRadius;
            proj.Knockback = knockback;
            proj.RemainingBounces = bounces;
            proj.Owner = owner;
            proj.Color = color;
            proj.DamagePlayer = damagePlayer;
            proj._prevPos = startPos;
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            _lifeTime -= dt;
            if (_lifeTime <= 0f)
            {
                Detonate(transform.position, Vector3.up, null);
                return;
            }

            Velocity += Vector3.down * (Gravity * dt);
            Vector3 nextPos = transform.position + Velocity * dt;
            Vector3 step = nextPos - _prevPos;
            float dist = step.magnitude;

            if (dist > 0.001f)
            {
                RaycastHit[] hits = Physics.SphereCastAll(_prevPos, 0.12f, step.normalized, dist, ~0, QueryTriggerInteraction.Ignore);
                RaycastHit bestHit = default;
                float bestDist = float.MaxValue;
                bool found = false;

                for (int i = 0; i < hits.Length; i++)
                {
                    if (Owner != null && hits[i].transform.IsChildOf(Owner.transform)) continue;
                    if (hits[i].distance < bestDist)
                    {
                        bestDist = hits[i].distance;
                        bestHit = hits[i];
                        found = true;
                    }
                }

                if (found)
                {
                    var hb = bestHit.collider.GetComponent<HitboxZone>();
                    var hc = hb != null ? hb.OwnerHealth : bestHit.collider.GetComponentInParent<HealthComponent>();

                    if (RemainingBounces > 0 && hc == null)
                    {
                        RemainingBounces--;
                        Velocity = Vector3.Reflect(Velocity, bestHit.normal) * 0.88f;
                        transform.position = bestHit.point + bestHit.normal * 0.15f;
                        _prevPos = transform.position;
                        ImpactBurstVfx.Spawn(bestHit.point, bestHit.normal, Color, 0.35f, 0.12f);
                        return;
                    }

                    Detonate(bestHit.point, bestHit.normal, hc);
                    return;
                }
            }

            _prevPos = transform.position;
            transform.position = nextPos;
        }

        private void Detonate(Vector3 point, Vector3 normal, HealthComponent directHit)
        {
            if (SplashRadius > 0.25f)
            {
                ExplosionHelper.TriggerExplosion(point, SplashRadius, DirectDamage, Knockback, Owner, Color, DamagePlayer);
            }
            else if (directHit != null)
            {
                if (!directHit.IsPlayer || DamagePlayer)
                {
                    directHit.TakeDamage(new DamageInfo
                    {
                        BaseDamage = DirectDamage,
                        HitPoint = point,
                        HitNormal = normal,
                        Direction = Velocity.normalized,
                        Attacker = Owner,
                        Zone = HitZoneType.Body,
                        KnockbackForce = Knockback
                    });
                }
                ImpactBurstVfx.Spawn(point, normal, Color, 0.35f, 0.14f);
            }
            else
            {
                ImpactBurstVfx.Spawn(point, normal, Color, 0.28f, 0.12f);
            }

            Destroy(gameObject);
        }
    }
}
