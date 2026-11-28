using System.Collections.Generic;
using UnityEngine;
using ModArena.Core;
using ModArena.Player;
using ModArena.Weapons;

namespace ModArena.Arena
{
    public enum BotArchetype
    {
        Striker,
        Rusher,
        Juggernaut,
        Marksman
    }

    [RequireComponent(typeof(CharacterController))]
    public class EnemyBotAI : MonoBehaviour
    {
        public BotArchetype Archetype = BotArchetype.Striker;
        public ThirdPersonMotor TargetPlayer;
        public HealthComponent Health;

        private CharacterController _cc;
        private float _moveSpeed = 5.2f;
        private float _preferredDistance = 16f;
        private float _fireInterval = 1.15f;
        private float _projectileSpeed = 34f;
        private float _damage = 11f;
        private float _fireTimer;
        private float _strafeSeed;
        private float _verticalVel;
        private Color _accentColor;
        private Transform _muzzle;
        private LineRenderer _sniperTelegraph;

        public static readonly List<EnemyBotAI> ActiveBots = new List<EnemyBotAI>();

        public static EnemyBotAI SpawnBot(BotArchetype type, Vector3 position, ThirdPersonMotor player)
        {
            var go = new GameObject($"Bot_{type}");
            go.transform.position = position;

            var cc = go.AddComponent<CharacterController>();
            float scale = type == BotArchetype.Juggernaut ? 1.32f : (type == BotArchetype.Rusher ? 0.92f : 1.0f);
            cc.height = 1.85f * scale;
            cc.radius = 0.40f * scale;
            cc.center = new Vector3(0f, cc.height * 0.5f, 0f);
            cc.stepOffset = 0.45f;

            var hc = go.AddComponent<HealthComponent>();
            var bot = go.AddComponent<EnemyBotAI>();
            bot._cc = cc;
            bot.Health = hc;
            bot.Archetype = type;
            bot.TargetPlayer = player;
            bot.ConfigureStatsAndVisuals(scale);

            hc.OnDied += bot.HandleBotDeath;
            return bot;
        }

        private void OnEnable()
        {
            if (!ActiveBots.Contains(this)) ActiveBots.Add(this);
        }

        private void OnDisable()
        {
            ActiveBots.Remove(this);
        }

        private void ConfigureStatsAndVisuals(float scale)
        {
            _strafeSeed = Random.Range(0f, 100f);

            switch (Archetype)
            {
                case BotArchetype.Striker:
                    Health.EntityName = "Striker Bot";
                    Health.MaxHealth = 110f;
                    Health.MaxShield = 0f;
                    _moveSpeed = 5.5f;
                    _preferredDistance = 17f;
                    _fireInterval = 1.15f;
                    _projectileSpeed = 36f;
                    _damage = 10f;
                    _accentColor = new Color(1.0f, 0.36f, 0.20f);
                    break;

                case BotArchetype.Rusher:
                    Health.EntityName = "Rusher Drone";
                    Health.MaxHealth = 75f;
                    Health.MaxShield = 0f;
                    _moveSpeed = 8.8f;
                    _preferredDistance = 2.4f;
                    _fireInterval = 0.75f;
                    _projectileSpeed = 28f;
                    _damage = 14f;
                    _accentColor = new Color(1.0f, 0.15f, 0.45f);
                    break;

                case BotArchetype.Juggernaut:
                    Health.EntityName = "Juggernaut Mech";
                    Health.MaxHealth = 260f;
                    Health.MaxShield = 120f;
                    _moveSpeed = 3.4f;
                    _preferredDistance = 14f;
                    _fireInterval = 1.65f;
                    _projectileSpeed = 28f;
                    _damage = 22f;
                    _accentColor = new Color(1.0f, 0.68f, 0.12f);
                    break;

                case BotArchetype.Marksman:
                    Health.EntityName = "Marksman Unit";
                    Health.MaxHealth = 85f;
                    Health.MaxShield = 35f;
                    _moveSpeed = 4.2f;
                    _preferredDistance = 32f;
                    _fireInterval = 2.35f;
                    _projectileSpeed = 62f;
                    _damage = 26f;
                    _accentColor = new Color(0.85f, 0.25f, 1.0f);
                    break;
            }

            Health.RestoreFull();
            _fireTimer = Random.Range(0.4f, _fireInterval);

            BuildHumanoidTargetMesh(transform, Health, _accentColor, scale, out _muzzle);
            Health.CacheRenderers();

            if (Archetype == BotArchetype.Marksman)
            {
                _sniperTelegraph = gameObject.AddComponent<LineRenderer>();
                _sniperTelegraph.positionCount = 2;
                _sniperTelegraph.startWidth = 0.025f;
                _sniperTelegraph.endWidth = 0.025f;
                _sniperTelegraph.material = ProceduralVisuals.GetUnlitMaterial("MarksmanLaser", new Color(1f, 0.15f, 0.35f, 0.6f));
                _sniperTelegraph.enabled = false;
            }
        }

        public static void BuildHumanoidTargetMesh(Transform parent, HealthComponent hc, Color accentColor, float scale, out Transform muzzleOut)
        {
            var root = new GameObject("VisualModel").transform;
            root.SetParent(parent, false);
            root.localScale = Vector3.one * scale;

            Material chassisMat = ProceduralVisuals.GetLitMaterial($"BotChassis_{accentColor}", new Color(0.20f, 0.22f, 0.26f), 0.5f, 0.35f);
            Material plateMat = ProceduralVisuals.GetLitMaterial($"BotPlate_{accentColor}", accentColor * 0.75f, 0.55f, 0.25f);
            Material eyeMat = ProceduralVisuals.GetEmissiveMaterial($"BotEye_{accentColor}", accentColor, accentColor, 2.6f);

            // Body hitbox collider (separate child collider for accurate raycast hitzones!)
            var bodyHitbox = GameObject.CreatePrimitive(PrimitiveType.Cube);
            bodyHitbox.name = "BodyHitbox";
            bodyHitbox.transform.SetParent(root, false);
            bodyHitbox.transform.localPosition = new Vector3(0f, 0.92f, 0f);
            bodyHitbox.transform.localScale = new Vector3(0.56f, 1.18f, 0.36f);
            bodyHitbox.GetComponent<Renderer>().enabled = false;
            var bodyZone = bodyHitbox.AddComponent<HitboxZone>();
            bodyZone.OwnerHealth = hc;
            bodyZone.Zone = HitZoneType.Body;
            bodyZone.DamageMultiplier = 1.0f;

            // Visual torso & legs
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Torso", root, new Vector3(0f, 1.15f, 0f), new Vector3(0.52f, 0.62f, 0.32f), plateMat);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "ChestCore", root, new Vector3(0f, 1.20f, 0.165f), new Vector3(0.18f, 0.18f, 0.03f), eyeMat);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "LeftLeg", root, new Vector3(-0.15f, 0.42f, 0f), new Vector3(0.17f, 0.82f, 0.20f), chassisMat);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "RightLeg", root, new Vector3(0.15f, 0.42f, 0f), new Vector3(0.17f, 0.82f, 0.20f), chassisMat);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "LeftArm", root, new Vector3(-0.35f, 1.12f, 0.08f), new Vector3(0.15f, 0.52f, 0.16f), chassisMat);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "RightArm", root, new Vector3(0.35f, 1.12f, 0.16f), new Vector3(0.15f, 0.48f, 0.22f), chassisMat);

            // Head with dedicated CRIT hitbox!
            var head = GameObject.CreatePrimitive(PrimitiveType.Cube);
            head.name = "HeadHitbox";
            head.transform.SetParent(root, false);
            head.transform.localPosition = new Vector3(0f, 1.66f, 0f);
            head.transform.localScale = new Vector3(0.33f, 0.33f, 0.33f);
            head.GetComponent<Renderer>().sharedMaterial = chassisMat;
            var headZone = head.AddComponent<HitboxZone>();
            headZone.OwnerHealth = hc;
            headZone.Zone = HitZoneType.Head;
            headZone.DamageMultiplier = 1.0f; // Weapon headshot multiplier applies on Zone == Head!

            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "EyeVisor", head.transform, new Vector3(0f, 0.05f, 0.48f), new Vector3(0.82f, 0.28f, 0.12f), eyeMat);
            hc.HeadTransform = head.transform;

            var muzzle = new GameObject("BotMuzzle").transform;
            muzzle.SetParent(root, false);
            muzzle.localPosition = new Vector3(0.35f, 1.15f, 0.45f);
            muzzleOut = muzzle;
        }

        private void HandleBotDeath(HealthComponent h)
        {
            ImpactBurstVfx.Spawn(transform.position + Vector3.up * 1.0f, Vector3.up, _accentColor, 1.25f, 0.24f);
            Destroy(gameObject);
        }

        private void Update()
        {
            if (Health.IsDead || TargetPlayer == null) return;
            float dt = Time.deltaTime;

            Vector3 toPlayer = TargetPlayer.transform.position - transform.position;
            Vector3 flatToPlayer = new Vector3(toPlayer.x, 0f, toPlayer.z);
            float dist = flatToPlayer.magnitude;
            Vector3 dirToPlayer = dist > 0.01f ? flatToPlayer / dist : transform.forward;

            // Face player smoothly
            transform.rotation = Quaternion.Slerp(transform.rotation, Quaternion.LookRotation(dirToPlayer, Vector3.up), dt * 8f);

            // Approach / back-off / strafe logic
            float forwardFactor = 0f;
            if (dist > _preferredDistance + 2.0f) forwardFactor = 1f;
            else if (dist < _preferredDistance - 2.5f && Archetype != BotArchetype.Rusher) forwardFactor = -0.65f;

            float strafe = Archetype == BotArchetype.Rusher
                ? Mathf.Sin(Time.time * 3.5f + _strafeSeed) * 0.35f
                : Mathf.Sin(Time.time * 1.8f + _strafeSeed) * 0.75f;

            Vector3 move = (dirToPlayer * forwardFactor + transform.right * strafe);
            if (move.sqrMagnitude > 1f) move.Normalize();

            if (_cc.isGrounded && _verticalVel < 0f) _verticalVel = -2f;
            _verticalVel += -24f * dt;

            if (_cc.enabled)
            {
                _cc.Move((move * _moveSpeed + Vector3.up * _verticalVel) * dt);
            }

            // Line-of-sight & weapon fire
            Vector3 eyePos = _muzzle != null ? _muzzle.position : (transform.position + Vector3.up * 1.3f);
            Vector3 playerChest = TargetPlayer.transform.position + Vector3.up * 1.15f;
            Vector3 aimDir = (playerChest - eyePos).normalized;

            bool hasLos = dist < 68f && !Physics.Raycast(eyePos, aimDir, dist - 0.8f, ~0, QueryTriggerInteraction.Ignore);

            if (_sniperTelegraph != null)
            {
                _sniperTelegraph.enabled = hasLos && _fireTimer < 0.85f;
                if (_sniperTelegraph.enabled)
                {
                    _sniperTelegraph.SetPosition(0, eyePos);
                    _sniperTelegraph.SetPosition(1, playerChest);
                }
            }

            _fireTimer -= dt;
            if (_fireTimer <= 0f && hasLos)
            {
                _fireTimer = _fireInterval;
                if (Archetype == BotArchetype.Rusher && dist < 3.4f)
                {
                    // Close-range shock strike
                    if (TargetPlayer.Health != null)
                    {
                        TargetPlayer.Health.TakeDamage(new DamageInfo
                        {
                            BaseDamage = _damage,
                            HitPoint = playerChest,
                            Direction = aimDir,
                            Attacker = gameObject
                        });
                    }
                    ImpactBurstVfx.Spawn(playerChest, -aimDir, _accentColor, 0.55f, 0.16f);
                }
                else
                {
                    float splash = Archetype == BotArchetype.Juggernaut ? 2.6f : 0f;
                    PlasmaProjectile.Spawn(
                        eyePos + aimDir * 0.35f,
                        aimDir * _projectileSpeed,
                        0.4f,
                        _damage,
                        splash,
                        4f,
                        0,
                        gameObject,
                        _accentColor,
                        true);
                    ProceduralAudio.Play3D("smg", eyePos, 0.35f, 0.15f);
                }
            }
        }
    }

    public class WaveSpawnerManager : MonoBehaviour
    {
        public ThirdPersonMotor Player;
        public List<Vector3> SpawnPoints = new List<Vector3>();
        public List<HealthComponent> TrainingDummies = new List<HealthComponent>();

        public bool WavesActive { get; private set; }
        public int CurrentWave { get; private set; }
        public int BotsRemaining => EnemyBotAI.ActiveBots.Count;

        private float _nextWaveDelay;

        private void Update()
        {
            if (Input.GetKeyDown(KeyCode.F5))
            {
                ToggleWaves();
            }
            if (Input.GetKeyDown(KeyCode.F6))
            {
                SpawnSingleTestBot();
            }
            if (Input.GetKeyDown(KeyCode.F7))
            {
                ClearAllBots();
            }
            if (Input.GetKeyDown(KeyCode.F8))
            {
                ResetAllDummies();
            }

            if (WavesActive && EnemyBotAI.ActiveBots.Count == 0)
            {
                _nextWaveDelay -= Time.deltaTime;
                if (_nextWaveDelay <= 0f)
                {
                    StartNextWave();
                }
            }
        }

        public void ToggleWaves()
        {
            WavesActive = !WavesActive;
            if (WavesActive)
            {
                CurrentWave = 0;
                StartNextWave();
            }
            else
            {
                ClearAllBots();
            }
        }

        public void StartNextWave()
        {
            CurrentWave++;
            _nextWaveDelay = 3.0f;
            ProceduralAudio.Play2D("wave", 0.65f, 1.0f);

            int count = Mathf.Min(16, 3 + CurrentWave * 2);
            for (int i = 0; i < count; i++)
            {
                Vector3 pt = SpawnPoints.Count > 0
                    ? SpawnPoints[Random.Range(0, SpawnPoints.Count)] + new Vector3(Random.Range(-2f, 2f), 0.2f, Random.Range(-2f, 2f))
                    : new Vector3(Random.Range(-35f, 10f), 1f, Random.Range(-55f, -24f));

                BotArchetype type = BotArchetype.Striker;
                int roll = (i + CurrentWave) % 6;
                if (roll == 2 || roll == 5) type = BotArchetype.Rusher;
                else if (roll == 3 && CurrentWave >= 2) type = BotArchetype.Marksman;
                else if (roll == 4 && CurrentWave >= 2) type = BotArchetype.Juggernaut;

                EnemyBotAI.SpawnBot(type, pt, Player);
            }
        }

        public void SpawnSingleTestBot(BotArchetype? forcedType = null)
        {
            if (Player == null) return;
            Vector3 forwardFlat = new Vector3(Player.transform.forward.x, 0f, Player.transform.forward.z).normalized;
            if (forwardFlat.sqrMagnitude < 0.01f) forwardFlat = Vector3.back;
            Vector3 spawnPos = Player.transform.position + forwardFlat * 14f + Vector3.up * 0.5f;

            BotArchetype chosen = forcedType ?? (BotArchetype)Random.Range(0, 4);
            EnemyBotAI.SpawnBot(chosen, spawnPos, Player);
            ProceduralAudio.Play2D("reload", 0.45f, 0.9f);
        }

        public void ClearAllBots()
        {
            for (int i = EnemyBotAI.ActiveBots.Count - 1; i >= 0; i--)
            {
                if (EnemyBotAI.ActiveBots[i] != null)
                    Destroy(EnemyBotAI.ActiveBots[i].gameObject);
            }
            EnemyBotAI.ActiveBots.Clear();
        }

        public void ResetAllDummies()
        {
            for (int i = 0; i < TrainingDummies.Count; i++)
            {
                if (TrainingDummies[i] != null)
                    TrainingDummies[i].Revive();
            }
            CombatTelemetry.ResetStats();
        }
    }
}
