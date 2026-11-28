using UnityEngine;
using ModArena.Core;
using ModArena.Player;
using ModArena.Weapons;

namespace ModArena.Arena
{
    public class JumpPadTrigger : MonoBehaviour
    {
        public Vector3 LaunchVelocity = new Vector3(0f, 20f, 0f);
        private float _lastTriggerTime;

        private void OnTriggerStay(Collider other)
        {
            if (Time.time - _lastTriggerTime < 0.25f) return;
            var motor = other.GetComponent<ThirdPersonMotor>();
            if (motor != null)
            {
                _lastTriggerTime = Time.time;
                motor.AddImpulse(LaunchVelocity, 0.22f);
                ProceduralAudio.Play3D("jumppad", transform.position, 0.7f, 0.05f);
                ImpactBurstVfx.Spawn(transform.position + Vector3.up * 0.25f, Vector3.up, new Color(0.15f, 1f, 0.75f), 1.3f, 0.22f);
            }
        }
    }

    public class SupplyStationPad : MonoBehaviour
    {
        private float _cooldown;

        private void OnTriggerStay(Collider other)
        {
            if (Time.time < _cooldown) return;
            var motor = other.GetComponent<ThirdPersonMotor>();
            if (motor == null) return;

            bool needed = false;
            if (motor.Health != null && (motor.Health.CurrentHealth < motor.Health.MaxHealth || motor.Health.CurrentShield < motor.Health.MaxShield))
            {
                motor.Health.RestoreFull();
                needed = true;
            }

            var wc = motor.GetComponent<WeaponController>();
            if (wc != null)
            {
                wc.RefillAllAmmo();
                needed = true;
            }

            if (needed)
            {
                _cooldown = Time.time + 2.0f;
                ProceduralAudio.Play2D("reload", 0.55f, 1.25f);
            }
        }
    }

    public class MovingRailTarget : MonoBehaviour
    {
        public Vector3 TravelOffset = new Vector3(8f, 0f, 0f);
        public float Speed = 1.6f;
        public float PhaseOffset = 0f;

        private Vector3 _origin;

        private void Start()
        {
            _origin = transform.position;
        }

        private void Update()
        {
            float s = Mathf.Sin(Time.time * Speed + PhaseOffset);
            transform.position = _origin + TravelOffset * s;
        }
    }

    public class ExplosiveBarrel : MonoBehaviour
    {
        public float BlastRadius = 7.2f;
        public float BlastDamage = 135f;
        public float RespawnDelay = 8.0f;

        private HealthComponent _health;
        private Vector3 _spawnPos;
        private Quaternion _spawnRot;
        private GameObject _visualGroup;
        private Collider _col;
        private float _respawnTimer;
        private bool _exploded;

        public void Initialize(GameObject visualGroup, Collider col)
        {
            _visualGroup = visualGroup;
            _col = col;
            _spawnPos = transform.position;
            _spawnRot = transform.rotation;

            _health = gameObject.AddComponent<HealthComponent>();
            _health.EntityName = "Hazard Barrel";
            _health.MaxHealth = 45f;
            _health.CurrentHealth = 45f;
            _health.OnDied += HandleDetonate;

            var hb = col.gameObject.AddComponent<HitboxZone>();
            hb.OwnerHealth = _health;
            hb.Zone = HitZoneType.Prop;
        }

        private void HandleDetonate(HealthComponent h)
        {
            if (_exploded) return;
            _exploded = true;
            _respawnTimer = RespawnDelay;
            if (_visualGroup != null) _visualGroup.SetActive(false);
            if (_col != null) _col.enabled = false;

            ExplosionHelper.TriggerExplosion(
                transform.position + Vector3.up * 0.6f,
                BlastRadius,
                BlastDamage,
                20f,
                null,
                new Color(1f, 0.45f, 0.1f),
                false);
        }

        private void Update()
        {
            if (!_exploded) return;
            _respawnTimer -= Time.deltaTime;
            if (_respawnTimer <= 0f)
            {
                _exploded = false;
                transform.SetPositionAndRotation(_spawnPos, _spawnRot);
                if (_visualGroup != null) _visualGroup.SetActive(true);
                if (_col != null) _col.enabled = true;
                _health.RestoreFull();
            }
        }
    }
}
