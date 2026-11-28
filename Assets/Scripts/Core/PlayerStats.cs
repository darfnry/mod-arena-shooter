using System;
using UnityEngine;

namespace ModArena.Core
{
    [Serializable]
    public class PlayerStats
    {
        // Movement
        public float WalkSpeed = 7.0f;
        public float SprintSpeed = 11.5f;
        public float CrouchSpeed = 4.0f;
        public float JumpForce = 8.8f;
        public float Gravity = -24.0f;
        public float AirControl = 0.65f;
        public int MaxJumps = 1;

        // Multipliers (modified dynamically by active Mods / Skills)
        public float MoveSpeedMultiplier = 1.0f;
        public float JumpForceMultiplier = 1.0f;
        public float GravityMultiplier = 1.0f;
        public float DamageMultiplier = 1.0f;
        public float FireRateMultiplier = 1.0f;
        public float ReloadSpeedMultiplier = 1.0f;
        public float SpreadMultiplier = 1.0f;
        public float RecoilMultiplier = 1.0f;
        public float ProjectileSpeedMultiplier = 1.0f;

        // Special Mod Flags & Bonuses
        public int BonusProjectiles = 0;
        public int RicochetBounces = 0;
        public float ExplosiveRadius = 0f;
        public float ExplosiveDamageRatio = 0.5f;
        public float LifeStealRatio = 0f;
        public bool InfiniteAmmo = false;
        public bool NoReload = false;
        public bool TacticalVisor = false;
        public float TargetTimeScale = 1.0f;

        public void ResetModifiers()
        {
            MaxJumps = 1;
            AirControl = 0.65f;
            MoveSpeedMultiplier = 1.0f;
            JumpForceMultiplier = 1.0f;
            GravityMultiplier = 1.0f;
            DamageMultiplier = 1.0f;
            FireRateMultiplier = 1.0f;
            ReloadSpeedMultiplier = 1.0f;
            SpreadMultiplier = 1.0f;
            RecoilMultiplier = 1.0f;
            ProjectileSpeedMultiplier = 1.0f;

            BonusProjectiles = 0;
            RicochetBounces = 0;
            ExplosiveRadius = 0f;
            ExplosiveDamageRatio = 0.5f;
            LifeStealRatio = 0f;
            InfiniteAmmo = false;
            NoReload = false;
            TacticalVisor = false;
            TargetTimeScale = 1.0f;
        }
    }
}
