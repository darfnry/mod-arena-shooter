using UnityEngine;
using ModArena.Core;

namespace ModArena.Player
{
    /// <summary>
    /// Responsive 3D third-person character controller with articulated stylized operator rig,
    /// sprint, crouch, multi-jump, external velocity impulses (dash/grapple/jump pads), and procedural animation.
    /// </summary>
    [RequireComponent(typeof(CharacterController))]
    public class ThirdPersonMotor : MonoBehaviour
    {
        public PlayerStats Stats = new PlayerStats();
        public ThirdPersonCamera CameraRig;
        public HealthComponent Health;

        [Header("Rig References")]
        public Transform VisualRoot;
        public Transform UpperBodyPivot;
        public Transform WeaponMountPoint;
        public Transform LeftLegPivot;
        public Transform RightLegPivot;
        public Transform LeftArmPivot;
        public Transform RightArmPivot;

        public CharacterController Controller { get; private set; }
        public Vector3 PlanarVelocity { get; private set; }
        public float VerticalVelocity { get; private set; }
        public bool IsGrounded { get; private set; }
        public bool IsSprinting { get; private set; }
        public bool IsCrouching { get; private set; }
        public int JumpsUsed { get; private set; }

        private Vector3 _externalImpulse;
        private Vector3 _spawnPosition;
        private float _walkCycle;
        private float _overrideControlTimer;

        private void Awake()
        {
            Controller = GetComponent<CharacterController>();
            Controller.height = 1.85f;
            Controller.radius = 0.38f;
            Controller.center = new Vector3(0f, 0.925f, 0f);
            Controller.stepOffset = 0.42f;
            Controller.slopeLimit = 52f;

            Health = GetComponent<HealthComponent>();
            if (Health == null) Health = gameObject.AddComponent<HealthComponent>();
            Health.EntityName = "Operator";
            Health.IsPlayer = true;
            Health.MaxHealth = 100f;
            Health.CurrentHealth = 100f;
            Health.MaxShield = 50f;
            Health.CurrentShield = 50f;
            Health.OnDied += OnPlayerDied;

            _spawnPosition = transform.position;

            if (VisualRoot == null)
            {
                BuildOperatorRig();
            }
        }

        public void SetSpawnPoint(Vector3 pos)
        {
            _spawnPosition = pos;
            TeleportTo(pos);
        }

        public void TeleportTo(Vector3 pos)
        {
            Controller.enabled = false;
            transform.position = pos;
            PlanarVelocity = Vector3.zero;
            VerticalVelocity = 0f;
            _externalImpulse = Vector3.zero;
            Controller.enabled = true;
        }

        public void AddImpulse(Vector3 velocityImpulse, float overrideTimer = 0f)
        {
            _externalImpulse += new Vector3(velocityImpulse.x, 0f, velocityImpulse.z);
            if (Mathf.Abs(velocityImpulse.y) > 0.01f)
            {
                VerticalVelocity = velocityImpulse.y;
                IsGrounded = false;
            }
            if (overrideTimer > _overrideControlTimer)
                _overrideControlTimer = overrideTimer;
        }

        private void OnPlayerDied(HealthComponent h)
        {
            // Respawn cleanly at hub after death
            TeleportTo(_spawnPosition);
            Health.RestoreFull();
        }

        private void Update()
        {
            float dt = Time.deltaTime;
            if (dt <= 0.00001f) return;

            // Rescue if fallen off arena
            if (transform.position.y < -25f)
            {
                TeleportTo(_spawnPosition);
                return;
            }

            IsGrounded = Controller.isGrounded;
            if (IsGrounded && VerticalVelocity < 0f)
            {
                VerticalVelocity = -2.5f;
                JumpsUsed = 0;
            }

            float inputX = 0f;
            float inputZ = 0f;
            bool jumpPressed = false;

            if (!ThirdPersonCamera.CursorUnlockedForMenu)
            {
                inputX = Input.GetAxisRaw("Horizontal");
                inputZ = Input.GetAxisRaw("Vertical");
                jumpPressed = Input.GetKeyDown(KeyCode.Space);
                IsCrouching = Input.GetKey(KeyCode.LeftControl) || Input.GetKey(KeyCode.C);
                IsSprinting = Input.GetKey(KeyCode.LeftShift) && !IsCrouching && inputZ > 0.1f && (CameraRig == null || !CameraRig.IsAiming);
            }
            else
            {
                IsCrouching = false;
                IsSprinting = false;
            }

            // Adjust capsule height when crouching
            float targetHeight = IsCrouching ? 1.25f : 1.85f;
            Controller.height = Mathf.Lerp(Controller.height, targetHeight, dt * 14f);
            Controller.center = new Vector3(0f, Controller.height * 0.5f, 0f);
            if (VisualRoot != null)
            {
                float crouchScaleY = IsCrouching ? 0.72f : 1.0f;
                VisualRoot.localScale = Vector3.Lerp(VisualRoot.localScale, new Vector3(1f, crouchScaleY, 1f), dt * 14f);
            }

            // Compute camera-relative planar move direction
            float camYaw = CameraRig != null ? CameraRig.Yaw : transform.eulerAngles.y;
            Quaternion yawRot = Quaternion.Euler(0f, camYaw, 0f);
            Vector3 moveDir = (yawRot * new Vector3(inputX, 0f, inputZ));
            if (moveDir.sqrMagnitude > 1f) moveDir.Normalize();

            float baseSpeed = IsCrouching ? Stats.CrouchSpeed : (IsSprinting ? Stats.SprintSpeed : Stats.WalkSpeed);
            if (CameraRig != null && CameraRig.IsAiming && !IsCrouching)
                baseSpeed *= 0.82f;
            float finalSpeed = baseSpeed * Stats.MoveSpeedMultiplier;

            Vector3 desiredPlanar = moveDir * finalSpeed;
            float accel = IsGrounded ? 18f : (12f * Stats.AirControl);
            if (_overrideControlTimer > 0f)
            {
                _overrideControlTimer -= dt;
                accel *= 0.25f;
            }

            PlanarVelocity = Vector3.Lerp(PlanarVelocity, desiredPlanar, Mathf.Clamp01(dt * accel));

            // Jump & Multi-Jump
            if (jumpPressed && (IsGrounded || JumpsUsed < Stats.MaxJumps))
            {
                VerticalVelocity = Stats.JumpForce * Stats.JumpForceMultiplier;
                JumpsUsed++;
                if (JumpsUsed > 1)
                {
                    ProceduralAudio.Play3D("dash", transform.position, 0.4f, 0.15f);
                }
            }

            // Gravity
            VerticalVelocity += (Stats.Gravity * Stats.GravityMultiplier) * dt;

            // External impulse decay
            _externalImpulse = Vector3.Lerp(_externalImpulse, Vector3.zero, Mathf.Clamp01(dt * 7.5f));

            Vector3 finalVelocity = PlanarVelocity + _externalImpulse + Vector3.up * VerticalVelocity;
            Controller.Move(finalVelocity * dt);

            // Character rotation: face camera yaw when aiming/firing or always in TPS combat style,
            // or turn toward sprint direction when sprinting freely
            bool lockToAim = (CameraRig != null && (CameraRig.IsAiming || Input.GetMouseButton(0))) || !IsSprinting;
            if (lockToAim)
            {
                Quaternion targetRot = Quaternion.Euler(0f, camYaw, 0f);
                transform.rotation = Quaternion.Slerp(transform.rotation, targetRot, dt * 18f);
            }
            else if (moveDir.sqrMagnitude > 0.04f)
            {
                Quaternion targetRot = Quaternion.LookRotation(moveDir, Vector3.up);
                transform.rotation = Quaternion.Slerp(transform.rotation, targetRot, dt * 14f);
            }

            AnimateOperatorRig(dt);
        }

        private void AnimateOperatorRig(float dt)
        {
            if (LeftLegPivot == null || RightLegPivot == null) return;

            float planarSpeed = new Vector3(Controller.velocity.x, 0f, Controller.velocity.z).magnitude;
            if (IsGrounded && planarSpeed > 0.25f)
            {
                _walkCycle += dt * (4.2f + planarSpeed * 0.95f);
                float swing = Mathf.Sin(_walkCycle) * Mathf.Clamp(planarSpeed * 4.2f, 10f, 38f);
                LeftLegPivot.localRotation = Quaternion.Euler(swing, 0f, 0f);
                RightLegPivot.localRotation = Quaternion.Euler(-swing, 0f, 0f);
                if (LeftArmPivot != null)
                    LeftArmPivot.localRotation = Quaternion.Euler(-swing * 0.45f, 0f, 0f);
            }
            else if (!IsGrounded)
            {
                LeftLegPivot.localRotation = Quaternion.Lerp(LeftLegPivot.localRotation, Quaternion.Euler(-18f, 0f, 0f), dt * 10f);
                RightLegPivot.localRotation = Quaternion.Lerp(RightLegPivot.localRotation, Quaternion.Euler(14f, 0f, 0f), dt * 10f);
            }
            else
            {
                LeftLegPivot.localRotation = Quaternion.Lerp(LeftLegPivot.localRotation, Quaternion.identity, dt * 12f);
                RightLegPivot.localRotation = Quaternion.Lerp(RightLegPivot.localRotation, Quaternion.identity, dt * 12f);
                if (LeftArmPivot != null)
                    LeftArmPivot.localRotation = Quaternion.Lerp(LeftArmPivot.localRotation, Quaternion.identity, dt * 12f);
            }

            // Pitch upper body & weapon mount toward camera aim point
            if (CameraRig != null && UpperBodyPivot != null)
            {
                float aimPitch = Mathf.Clamp(CameraRig.Pitch * 0.55f, -35f, 35f);
                UpperBodyPivot.localRotation = Quaternion.Lerp(UpperBodyPivot.localRotation, Quaternion.Euler(aimPitch, 0f, 0f), dt * 18f);

                if (WeaponMountPoint != null)
                {
                    Vector3 dirToAim = (CameraRig.AimWorldPoint - WeaponMountPoint.position);
                    if (dirToAim.sqrMagnitude > 0.25f)
                    {
                        WeaponMountPoint.rotation = Quaternion.Lerp(WeaponMountPoint.rotation, Quaternion.LookRotation(dirToAim.normalized, Vector3.up), dt * 24f);
                    }
                }
            }
        }

        public void BuildOperatorRig()
        {
            var root = new GameObject("OperatorVisualRig").transform;
            root.SetParent(transform, false);
            VisualRoot = root;

            Material armorDark = ProceduralVisuals.GetLitMaterial("OpArmorDark", new Color(0.15f, 0.18f, 0.23f), 0.55f, 0.35f);
            Material armorBlue = ProceduralVisuals.GetLitMaterial("OpArmorAccent", new Color(0.16f, 0.48f, 0.85f), 0.65f, 0.25f);
            Material visorCyan = ProceduralVisuals.GetEmissiveMaterial("OpVisor", new Color(0.1f, 0.9f, 1f), new Color(0.1f, 0.85f, 1f), 2.4f);

            // Pelvis
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Pelvis", root, new Vector3(0f, 0.86f, 0f), new Vector3(0.42f, 0.20f, 0.26f), armorDark);

            // Legs
            LeftLegPivot = new GameObject("LeftLegPivot").transform;
            LeftLegPivot.SetParent(root, false);
            LeftLegPivot.localPosition = new Vector3(-0.14f, 0.82f, 0f);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "LeftLeg", LeftLegPivot, new Vector3(0f, -0.40f, 0f), new Vector3(0.16f, 0.78f, 0.18f), armorDark);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "LeftKnee", LeftLegPivot, new Vector3(0f, -0.36f, 0.06f), new Vector3(0.17f, 0.14f, 0.10f), armorBlue);

            RightLegPivot = new GameObject("RightLegPivot").transform;
            RightLegPivot.SetParent(root, false);
            RightLegPivot.localPosition = new Vector3(0.14f, 0.82f, 0f);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "RightLeg", RightLegPivot, new Vector3(0f, -0.40f, 0f), new Vector3(0.16f, 0.78f, 0.18f), armorDark);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "RightKnee", RightLegPivot, new Vector3(0f, -0.36f, 0.06f), new Vector3(0.17f, 0.14f, 0.10f), armorBlue);

            // Upper Body Pivot
            UpperBodyPivot = new GameObject("UpperBodyPivot").transform;
            UpperBodyPivot.SetParent(root, false);
            UpperBodyPivot.localPosition = new Vector3(0f, 0.96f, 0f);

            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Torso", UpperBodyPivot, new Vector3(0f, 0.28f, 0f), new Vector3(0.48f, 0.52f, 0.28f), armorBlue);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Backpack", UpperBodyPivot, new Vector3(0f, 0.30f, -0.18f), new Vector3(0.32f, 0.38f, 0.14f), armorDark);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "BackCore", UpperBodyPivot, new Vector3(0f, 0.32f, -0.255f), new Vector3(0.10f, 0.22f, 0.03f), visorCyan);

            // Head & Visor
            var head = ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Head", UpperBodyPivot, new Vector3(0f, 0.70f, 0f), new Vector3(0.28f, 0.28f, 0.28f), armorDark);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "Visor", UpperBodyPivot, new Vector3(0f, 0.71f, 0.135f), new Vector3(0.24f, 0.09f, 0.04f), visorCyan);
            if (Health != null) Health.HeadTransform = head.transform;

            // Shoulders & Arms
            LeftArmPivot = new GameObject("LeftArmPivot").transform;
            LeftArmPivot.SetParent(UpperBodyPivot, false);
            LeftArmPivot.localPosition = new Vector3(-0.32f, 0.46f, 0f);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "LeftShoulder", LeftArmPivot, new Vector3(0f, 0.02f, 0f), new Vector3(0.18f, 0.18f, 0.20f), armorBlue);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "LeftArm", LeftArmPivot, new Vector3(0f, -0.24f, 0.10f), new Vector3(0.13f, 0.44f, 0.14f), armorDark);

            RightArmPivot = new GameObject("RightArmPivot").transform;
            RightArmPivot.SetParent(UpperBodyPivot, false);
            RightArmPivot.localPosition = new Vector3(0.32f, 0.46f, 0f);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "RightShoulder", RightArmPivot, new Vector3(0f, 0.02f, 0f), new Vector3(0.18f, 0.18f, 0.20f), armorBlue);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cube, "RightArm", RightArmPivot, new Vector3(0f, -0.14f, 0.20f), new Vector3(0.13f, 0.38f, 0.14f), armorDark);

            WeaponMountPoint = new GameObject("WeaponMountPoint").transform;
            WeaponMountPoint.SetParent(UpperBodyPivot, false);
            WeaponMountPoint.localPosition = new Vector3(0.30f, 0.32f, 0.42f);
        }
    }
}
