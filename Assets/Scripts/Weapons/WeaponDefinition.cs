using System;
using UnityEngine;

namespace ModArena.Weapons
{
    public enum WeaponArchetype
    {
        AssaultRifle,
        Shotgun,
        SubmachineGun,
        RailSniper,
        RocketLauncher
    }

    [Serializable]
    public class WeaponDefinition
    {
        public string Id;
        public string DisplayName;
        public WeaponArchetype Archetype;
        public bool Automatic = true;
        public float Damage = 22f;
        public float HeadshotMultiplier = 2.0f;
        public float FireRateRpm = 650f;
        public int PelletsPerShot = 1;
        public int MagazineSize = 30;
        public float ReloadDuration = 1.45f;
        public float HipSpreadDegrees = 1.6f;
        public float AdsSpreadDegrees = 0.28f;
        public float MaxBloomDegrees = 3.5f;
        public float BloomPerShot = 0.38f;
        public float VerticalRecoil = 1.35f;
        public float HorizontalRecoil = 0.45f;
        public float AdsZoomFactor = 0.78f;
        public float Range = 160f;
        public float Knockback = 5f;
        public bool UsesProjectile = false;
        public float ProjectileSpeed = 48f;
        public float ProjectileGravity = 5.5f;
        public float SplashRadius = 0f;
        public bool PiercingHitscan = false;
        public string SoundKey = "rifle";
        public Color AccentColor = new Color(0.2f, 0.85f, 1f);

        public static WeaponDefinition[] CreateDefaultArsenal()
        {
            return new[]
            {
                new WeaponDefinition
                {
                    Id = "vanguard_ar",
                    DisplayName = "Vanguard AR-7",
                    Archetype = WeaponArchetype.AssaultRifle,
                    Automatic = true,
                    Damage = 24f,
                    HeadshotMultiplier = 2.0f,
                    FireRateRpm = 660f,
                    PelletsPerShot = 1,
                    MagazineSize = 32,
                    ReloadDuration = 1.35f,
                    HipSpreadDegrees = 1.35f,
                    AdsSpreadDegrees = 0.18f,
                    MaxBloomDegrees = 3.2f,
                    BloomPerShot = 0.34f,
                    VerticalRecoil = 1.25f,
                    HorizontalRecoil = 0.42f,
                    AdsZoomFactor = 0.78f,
                    Range = 175f,
                    Knockback = 4.5f,
                    SoundKey = "rifle",
                    AccentColor = new Color(0.20f, 0.85f, 1.0f)
                },
                new WeaponDefinition
                {
                    Id = "breacher_sg",
                    DisplayName = "Breacher M90 SG",
                    Archetype = WeaponArchetype.Shotgun,
                    Automatic = false,
                    Damage = 13f,
                    HeadshotMultiplier = 1.65f,
                    FireRateRpm = 105f,
                    PelletsPerShot = 10,
                    MagazineSize = 8,
                    ReloadDuration = 1.75f,
                    HipSpreadDegrees = 5.4f,
                    AdsSpreadDegrees = 3.3f,
                    MaxBloomDegrees = 2.5f,
                    BloomPerShot = 1.1f,
                    VerticalRecoil = 3.8f,
                    HorizontalRecoil = 1.1f,
                    AdsZoomFactor = 0.86f,
                    Range = 65f,
                    Knockback = 9.5f,
                    SoundKey = "shotgun",
                    AccentColor = new Color(1.0f, 0.52f, 0.14f)
                },
                new WeaponDefinition
                {
                    Id = "vector_smg",
                    DisplayName = "Kestrel SMG-9",
                    Archetype = WeaponArchetype.SubmachineGun,
                    Automatic = true,
                    Damage = 15f,
                    HeadshotMultiplier = 1.85f,
                    FireRateRpm = 1020f,
                    PelletsPerShot = 1,
                    MagazineSize = 42,
                    ReloadDuration = 1.10f,
                    HipSpreadDegrees = 2.1f,
                    AdsSpreadDegrees = 0.45f,
                    MaxBloomDegrees = 4.2f,
                    BloomPerShot = 0.26f,
                    VerticalRecoil = 0.88f,
                    HorizontalRecoil = 0.55f,
                    AdsZoomFactor = 0.84f,
                    Range = 110f,
                    Knockback = 2.5f,
                    SoundKey = "smg",
                    AccentColor = new Color(0.25f, 1.0f, 0.55f)
                },
                new WeaponDefinition
                {
                    Id = "longbow_rail",
                    DisplayName = "Longbow Rail-DMR",
                    Archetype = WeaponArchetype.RailSniper,
                    Automatic = false,
                    Damage = 88f,
                    HeadshotMultiplier = 2.5f,
                    FireRateRpm = 115f,
                    PelletsPerShot = 1,
                    MagazineSize = 8,
                    ReloadDuration = 1.65f,
                    HipSpreadDegrees = 2.6f,
                    AdsSpreadDegrees = 0.02f,
                    MaxBloomDegrees = 2.0f,
                    BloomPerShot = 1.2f,
                    VerticalRecoil = 4.2f,
                    HorizontalRecoil = 0.35f,
                    AdsZoomFactor = 0.48f,
                    Range = 260f,
                    Knockback = 12f,
                    PiercingHitscan = true,
                    SoundKey = "sniper",
                    AccentColor = new Color(0.82f, 0.32f, 1.0f)
                },
                new WeaponDefinition
                {
                    Id = "helios_launcher",
                    DisplayName = "Helios PlasmaGL",
                    Archetype = WeaponArchetype.RocketLauncher,
                    Automatic = false,
                    Damage = 115f,
                    HeadshotMultiplier = 1.25f,
                    FireRateRpm = 88f,
                    PelletsPerShot = 1,
                    MagazineSize = 6,
                    ReloadDuration = 1.85f,
                    HipSpreadDegrees = 0.8f,
                    AdsSpreadDegrees = 0.15f,
                    MaxBloomDegrees = 1.5f,
                    BloomPerShot = 0.8f,
                    VerticalRecoil = 3.5f,
                    HorizontalRecoil = 0.6f,
                    AdsZoomFactor = 0.76f,
                    Range = 180f,
                    Knockback = 18f,
                    UsesProjectile = true,
                    ProjectileSpeed = 52f,
                    ProjectileGravity = 4.2f,
                    SplashRadius = 6.2f,
                    SoundKey = "launcher",
                    AccentColor = new Color(1.0f, 0.24f, 0.32f)
                }
            };
        }
    }
}
