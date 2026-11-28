using System.Collections.Generic;
using UnityEngine;
using ModArena.Core;
using ModArena.Player;

namespace ModArena.Arena
{
    /// <summary>
    /// Builds the complete 160m x 160m Modular Sandbox Testing Facility with 4 distinct functional sectors:
    /// 1) Central Hub & Supply Station
    /// 2) North Ballistics & DPS Firing Range (static + strafing rail dummies at 15m/30m/50m/70m)
    /// 3) East Parkour & Verticality Course (towers, catwalks, jump pads, grapple anchors)
    /// 4) South/West Tactical Combat Arena (bunkers, ramps, explosive barrels, enemy wave portals)
    /// </summary>
    public static class ArenaBuilder
    {
        public static Transform BuildArenaGeometry(WaveSpawnerManager spawner)
        {
            var existing = GameObject.Find("SandboxArenaWorld");
            if (existing != null) Object.DestroyImmediate(existing);

            var root = new GameObject("SandboxArenaWorld").transform;

            Material floorMain = ProceduralVisuals.GetGridMaterial("ArenaFloor", new Color(0.24f, 0.27f, 0.32f), new Vector2(80f, 80f), 0.35f, 0.1f);
            Material floorNorth = ProceduralVisuals.GetGridMaterial("RangeFloor", new Color(0.18f, 0.30f, 0.38f), new Vector2(28f, 34f), 0.40f, 0.1f);
            Material floorEast = ProceduralVisuals.GetGridMaterial("ParkourFloor", new Color(0.18f, 0.34f, 0.28f), new Vector2(30f, 34f), 0.40f, 0.1f);
            Material floorSouth = ProceduralVisuals.GetGridMaterial("CombatFloor", new Color(0.32f, 0.23f, 0.24f), new Vector2(45f, 35f), 0.35f, 0.1f);

            Material wallConcrete = ProceduralVisuals.GetGridMaterial("WallConcrete", new Color(0.36f, 0.40f, 0.46f), new Vector2(12f, 4f), 0.30f, 0.1f);
            Material coverSlate = ProceduralVisuals.GetLitMaterial("CoverSlate", new Color(0.28f, 0.33f, 0.40f), 0.45f, 0.2f);
            Material trimCyan = ProceduralVisuals.GetEmissiveMaterial("TrimCyan", new Color(0.15f, 0.85f, 1.0f), new Color(0.15f, 0.85f, 1.0f), 2.0f);
            Material trimAmber = ProceduralVisuals.GetEmissiveMaterial("TrimAmber", new Color(1.0f, 0.62f, 0.12f), new Color(1.0f, 0.62f, 0.12f), 2.0f);
            Material trimGreen = ProceduralVisuals.GetEmissiveMaterial("TrimGreen", new Color(0.18f, 1.0f, 0.58f), new Color(0.18f, 1.0f, 0.58f), 2.2f);
            Material trimRed = ProceduralVisuals.GetEmissiveMaterial("TrimRed", new Color(1.0f, 0.22f, 0.30f), new Color(1.0f, 0.22f, 0.30f), 2.2f);

            // Base 160x160 Floor + Perimeter Walls
            MakeBlock(root, "MainFloor", new Vector3(0f, -0.5f, 0f), new Vector3(160f, 1f, 160f), floorMain);
            MakeBlock(root, "NorthWall", new Vector3(0f, 6f, 80f), new Vector3(162f, 12f, 2f), wallConcrete);
            MakeBlock(root, "SouthWall", new Vector3(0f, 6f, -80f), new Vector3(162f, 12f, 2f), wallConcrete);
            MakeBlock(root, "EastWall", new Vector3(80f, 6f, 0f), new Vector3(2f, 12f, 162f), wallConcrete);
            MakeBlock(root, "WestWall", new Vector3(-80f, 6f, 0f), new Vector3(2f, 12f, 162f), wallConcrete);

            // ================= 1. CENTRAL HUB & SUPPLY PLAZA =================
            var hub = new GameObject("Zone_CentralHub").transform;
            hub.SetParent(root, false);
            MakeBlock(hub, "SpawnPedestal", new Vector3(0f, 0.06f, 0f), new Vector3(10f, 0.12f, 10f), coverSlate);
            MakeBlock(hub, "SpawnRing", new Vector3(0f, 0.13f, 0f), new Vector3(4.2f, 0.04f, 4.2f), trimCyan);

            // Full Heal & Ammo Resupply Pad
            var supplyPad = MakeBlock(hub, "SupplyStationPad", new Vector3(-7.5f, 0.10f, 4.5f), new Vector3(3.4f, 0.20f, 3.4f), trimGreen);
            var supplyTrig = new GameObject("SupplyTrigger");
            supplyTrig.transform.SetParent(supplyPad.transform, false);
            var sBox = supplyTrig.AddComponent<BoxCollider>();
            sBox.isTrigger = true;
            sBox.center = new Vector3(0f, 4f, 0f);
            sBox.size = new Vector3(1.1f, 8f, 1.1f);
            supplyTrig.AddComponent<SupplyStationPad>();

            // ================= 2. NORTH ZONE: BALLISTICS & DPS FIRING RANGE =================
            var north = new GameObject("Zone_NorthFiringRange").transform;
            north.SetParent(root, false);
            MakeBlock(north, "RangeDeck", new Vector3(0f, 0.02f, 44f), new Vector3(38f, 0.04f, 64f), floorNorth);
            MakeBlock(north, "RangeLeftBarrier", new Vector3(-19.5f, 1.2f, 44f), new Vector3(1f, 2.4f, 64f), coverSlate);
            MakeBlock(north, "RangeRightBarrier", new Vector3(19.5f, 1.2f, 44f), new Vector3(1f, 2.4f, 64f), coverSlate);
            MakeBlock(north, "ShootingBench", new Vector3(0f, 0.55f, 12.5f), new Vector3(18f, 1.1f, 1.2f), coverSlate);

            // Distance markers at 15m, 30m, 50m, 70m from bench (z=12.5)
            float[] rangeZ = { 27.5f, 42.5f, 62.5f, 75.5f };
            for (int i = 0; i < rangeZ.Length; i++)
            {
                MakeBlock(north, $"DistanceLine_{i}", new Vector3(0f, 0.05f, rangeZ[i]), new Vector3(36f, 0.03f, 0.25f), trimCyan);
            }

            // Static Training Dummies (Unarmored & Shielded)
            CreateTrainingDummy(north, spawner, "Dummy 15m (100 HP)", new Vector3(-8f, 0.05f, 27.5f), 100f, 0f, new Color(0.2f, 0.85f, 1f));
            CreateTrainingDummy(north, spawner, "Dummy 15m Armored", new Vector3(-2.5f, 0.05f, 27.5f), 150f, 100f, new Color(0.3f, 0.55f, 1f));
            CreateTrainingDummy(north, spawner, "Boss Dummy (1000 HP)", new Vector3(3.5f, 0.05f, 27.5f), 1000f, 250f, new Color(1.0f, 0.65f, 0.15f), 1.25f);
            CreateTrainingDummy(north, spawner, "Dummy 30m", new Vector3(-11f, 0.05f, 42.5f), 120f, 0f, new Color(0.2f, 0.85f, 1f));
            CreateTrainingDummy(north, spawner, "Dummy 50m Sniper", new Vector3(-6f, 0.05f, 62.5f), 120f, 50f, new Color(0.85f, 0.35f, 1f));
            CreateTrainingDummy(north, spawner, "Dummy 65m Far", new Vector3(10f, 0.05f, 74f), 120f, 0f, new Color(0.85f, 0.35f, 1f));

            // Strafing Rail Dummies (Slow, Medium, Fast)
            var railSlow = CreateTrainingDummy(north, spawner, "Strafe Slow", new Vector3(4f, 0.05f, 40f), 120f, 0f, new Color(0.25f, 1f, 0.6f));
            var r1 = railSlow.gameObject.AddComponent<MovingRailTarget>();
            r1.TravelOffset = new Vector3(8.5f, 0f, 0f);
            r1.Speed = 1.35f;

            var railFast = CreateTrainingDummy(north, spawner, "Strafe Fast", new Vector3(0f, 0.05f, 52f), 120f, 0f, new Color(1f, 0.45f, 0.25f));
            var r2 = railFast.gameObject.AddComponent<MovingRailTarget>();
            r2.TravelOffset = new Vector3(12f, 0f, 0f);
            r2.Speed = 2.65f;
            r2.PhaseOffset = 1.4f;

            CreateExplosiveBarrel(north, new Vector3(12f, 0.05f, 32f));
            CreateExplosiveBarrel(north, new Vector3(-13f, 0.05f, 48f));

            // ================= 3. EAST ZONE: PARKOUR, VERTICALITY & LAUNCH PADS =================
            var east = new GameObject("Zone_EastParkour").transform;
            east.SetParent(root, false);
            MakeBlock(east, "ParkourDeck", new Vector3(46f, 0.02f, 0f), new Vector3(52f, 0.04f, 68f), floorEast);

            // Stepped parkour platforms climbing up to the 18m Skywatch Tower
            MakeBlock(east, "Step_1", new Vector3(26f, 1.1f, -14f), new Vector3(6f, 2.2f, 6f), coverSlate);
            MakeBlock(east, "Step_2", new Vector3(35f, 2.6f, -14f), new Vector3(6f, 5.2f, 6f), coverSlate);
            MakeBlock(east, "Step_3", new Vector3(45f, 4.4f, -10f), new Vector3(7f, 8.8f, 7f), coverSlate);
            MakeBlock(east, "Step_4", new Vector3(55f, 6.8f, -2f), new Vector3(8f, 13.6f, 8f), coverSlate);
            MakeBlock(east, "Tower_Summit", new Vector3(55f, 9.5f, 14f), new Vector3(12f, 19f, 12f), wallConcrete);
            MakeBlock(east, "SummitTrim", new Vector3(55f, 19.05f, 14f), new Vector3(12.2f, 0.15f, 12.2f), trimGreen);

            // High Sniper Catwalk connecting East Tower over toward Central/Range view
            MakeBlock(east, "SkyCatwalk", new Vector3(36f, 12.5f, 14f), new Vector3(26f, 0.6f, 4.2f), coverSlate);
            CreateTrainingDummy(east, spawner, "Highground Dummy", new Vector3(55f, 19.15f, 14f), 150f, 50f, new Color(0.25f, 1f, 0.6f));

            // Jump Pads (Vertical + Cross-Arena Catapult!)
            CreateJumpPad(east, "VerticalJumpPad", new Vector3(26f, 0.15f, 8f), new Vector3(0f, 22.5f, 0f), trimGreen);
            CreateJumpPad(east, "CatapultToCombat", new Vector3(49f, 19.15f, 9f), new Vector3(-26f, 14f, -18f), trimCyan);
            CreateJumpPad(east, "ParkourBooster", new Vector3(36f, 0.15f, 24f), new Vector3(12f, 21f, -6f), trimGreen);

            // Grapple / Floating Aerial Rings & Pillars
            MakeBlock(east, "GrapplePillar_A", new Vector3(32f, 11f, -26f), new Vector3(3.2f, 22f, 3.2f), wallConcrete);
            MakeBlock(east, "GrappleAnchor_A", new Vector3(32f, 21.5f, -26f), new Vector3(3.6f, 0.6f, 3.6f), trimAmber);
            MakeBlock(east, "GrapplePillar_B", new Vector3(62f, 13f, -24f), new Vector3(3.5f, 26f, 3.5f), wallConcrete);
            MakeBlock(east, "GrappleAnchor_B", new Vector3(62f, 25.5f, -24f), new Vector3(3.9f, 0.6f, 3.9f), trimAmber);

            // ================= 4. SOUTH & WEST ZONE: TACTICAL COMBAT ARENA =================
            var combat = new GameObject("Zone_CombatArena").transform;
            combat.SetParent(root, false);
            MakeBlock(combat, "CombatDeck", new Vector3(-22f, 0.02f, -42f), new Vector3(88f, 0.04f, 64f), floorSouth);

            // Central Combat Bunker & Ramps
            MakeBlock(combat, "CenterBunker", new Vector3(-20f, 2.0f, -40f), new Vector3(16f, 4.0f, 12f), wallConcrete);
            MakeBlock(combat, "BunkerTrim", new Vector3(-20f, 4.05f, -40f), new Vector3(16.2f, 0.12f, 12.2f), trimRed);
            MakeRamp(combat, "BunkerRampNorth", new Vector3(-20f, 2.0f, -30.5f), new Vector3(5f, 0.5f, 9f), -25f, coverSlate);
            MakeRamp(combat, "BunkerRampSouth", new Vector3(-20f, 2.0f, -49.5f), new Vector3(5f, 0.5f, 9f), 25f, coverSlate);

            // Tactical Cover Walls, Flanking Pillars & West Overwatch Deck
            MakeBlock(combat, "WestDeck", new Vector3(-56f, 2.5f, -36f), new Vector3(14f, 5.0f, 36f), wallConcrete);
            MakeRamp(combat, "WestDeckRamp", new Vector3(-45.5f, 2.5f, -22f), new Vector3(8f, 0.5f, 10f), 0f, coverSlate, 26f);

            Vector3[] coverPositions =
            {
                new Vector3(-6f, 1.1f, -24f),
                new Vector3(-34f, 1.1f, -24f),
                new Vector3(-4f, 1.4f, -52f),
                new Vector3(-36f, 1.4f, -54f),
                new Vector3(-42f, 2.2f, -10f),
                new Vector3(-28f, 1.2f, -6f),
                new Vector3(-52f, 1.5f, 12f),
                new Vector3(-34f, 1.5f, 22f)
            };
            for (int i = 0; i < coverPositions.Length; i++)
            {
                MakeBlock(combat, $"TacticalCover_{i}", coverPositions[i], new Vector3(6.5f, coverPositions[i].y * 2f, 1.6f), coverSlate);
            }

            CreateJumpPad(combat, "CombatEscapePad", new Vector3(-20f, 4.15f, -40f), new Vector3(0f, 19f, 12f), trimAmber);

            // Hazard Explosive Barrels across Combat Arena
            CreateExplosiveBarrel(combat, new Vector3(-10f, 0.05f, -32f));
            CreateExplosiveBarrel(combat, new Vector3(-31f, 0.05f, -35f));
            CreateExplosiveBarrel(combat, new Vector3(-16f, 0.05f, -56f));
            CreateExplosiveBarrel(combat, new Vector3(-44f, 0.05f, -46f));

            // Enemy Wave Spawn Portals
            Vector3[] portals =
            {
                new Vector3(-8f, 0.1f, -66f),
                new Vector3(-28f, 0.1f, -68f),
                new Vector3(-52f, 0.1f, -62f),
                new Vector3(-64f, 0.1f, -36f),
                new Vector3(-56f, 0.1f, -8f),
                new Vector3(8f, 0.1f, -54f)
            };
            if (spawner != null) spawner.SpawnPoints.Clear();
            for (int i = 0; i < portals.Length; i++)
            {
                MakeBlock(combat, $"SpawnPortalPad_{i}", portals[i], new Vector3(3.6f, 0.12f, 3.6f), trimRed);
                if (spawner != null) spawner.SpawnPoints.Add(portals[i] + Vector3.up * 0.5f);
            }

            return root;
        }

        private static GameObject MakeBlock(Transform parent, string name, Vector3 pos, Vector3 scale, Material mat)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.SetParent(parent, false);
            go.transform.localPosition = pos;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = mat;
            return go;
        }

        private static GameObject MakeRamp(Transform parent, string name, Vector3 pos, Vector3 scale, float pitchX, Material mat, float rollZ = 0f)
        {
            var go = MakeBlock(parent, name, pos, scale, mat);
            go.transform.localRotation = Quaternion.Euler(pitchX, 0f, rollZ);
            return go;
        }

        private static void CreateJumpPad(Transform parent, string name, Vector3 pos, Vector3 launchVel, Material glowMat)
        {
            var pad = MakeBlock(parent, name, pos, new Vector3(3.0f, 0.25f, 3.0f), glowMat);
            var trig = new GameObject("PadTrigger");
            trig.transform.SetParent(pad.transform, false);
            var box = trig.AddComponent<BoxCollider>();
            box.isTrigger = true;
            box.center = new Vector3(0f, 3.5f, 0f);
            box.size = new Vector3(1.05f, 7f, 1.05f);
            var jp = trig.AddComponent<JumpPadTrigger>();
            jp.LaunchVelocity = launchVel;
        }

        private static HealthComponent CreateTrainingDummy(
            Transform parent,
            WaveSpawnerManager spawner,
            string label,
            Vector3 pos,
            float hp,
            float shield,
            Color accent,
            float scale = 1.0f)
        {
            var go = new GameObject($"TrainingDummy_{label}");
            go.transform.SetParent(parent, false);
            go.transform.localPosition = pos;
            go.transform.localRotation = Quaternion.Euler(0f, 180f, 0f);

            var hc = go.AddComponent<HealthComponent>();
            hc.EntityName = label;
            hc.IsTrainingDummy = true;
            hc.AutoReviveDummy = true;
            hc.DummyReviveDelay = 2.0f;
            hc.MaxHealth = hp;
            hc.MaxShield = shield;
            hc.RestoreFull();

            EnemyBotAI.BuildHumanoidTargetMesh(go.transform, hc, accent, scale, out _);
            hc.CacheRenderers();

            if (spawner != null)
                spawner.TrainingDummies.Add(hc);

            return hc;
        }

        private static void CreateExplosiveBarrel(Transform parent, Vector3 pos)
        {
            var root = new GameObject("ExplosiveBarrel");
            root.transform.SetParent(parent, false);
            root.transform.localPosition = pos;

            var colGo = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            colGo.name = "BarrelCollider";
            colGo.transform.SetParent(root.transform, false);
            colGo.transform.localPosition = new Vector3(0f, 0.65f, 0f);
            colGo.transform.localScale = new Vector3(0.85f, 0.65f, 0.85f);

            Material redMat = ProceduralVisuals.GetLitMaterial("HazardRed", new Color(0.88f, 0.16f, 0.14f), 0.55f, 0.25f);
            Material bandMat = ProceduralVisuals.GetEmissiveMaterial("HazardGlow", new Color(1f, 0.55f, 0.1f), new Color(1f, 0.5f, 0.1f), 2.0f);
            colGo.GetComponent<Renderer>().sharedMaterial = redMat;

            var visGroup = new GameObject("VisualBands");
            visGroup.transform.SetParent(colGo.transform, false);
            ProceduralVisuals.CreatePrimitiveVisual(PrimitiveType.Cylinder, "GlowStripe", visGroup.transform, Vector3.zero, new Vector3(1.03f, 0.18f, 1.03f), bandMat);

            var barrel = root.AddComponent<ExplosiveBarrel>();
            barrel.Initialize(colGo, colGo.GetComponent<Collider>());
        }
    }
}
