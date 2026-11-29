using UnityEngine;
using ModArena.Player;
using ModArena.Weapons;
using ModArena.Arena;
using ModArena.UI;

namespace ModArena.Core
{
    /// <summary>
    /// Bootstraps the 3D Third-Person Shooter Sandbox at runtime:
    /// arena sectors, operator rig, 5-weapon arsenal, procedural audio, wave spawner, settings, and HUD.
    /// </summary>
    public class GameBootstrap : MonoBehaviour
    {
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.AfterSceneLoad)]
        private static void EnsureBootstrapped()
        {
            if (FindAnyObjectByType<GameBootstrap>() == null)
            {
                var sys = new GameObject("ArenaShooterBootstrap");
                sys.AddComponent<GameBootstrap>();
            }
        }

        private void Awake()
        {
            Resources.LoadAll<Material>("ShaderKeep");

            if (GetComponent<ProceduralAudio>() == null)
                gameObject.AddComponent<ProceduralAudio>();

            if (GetComponent<EasyAntiCheatService>() == null)
                gameObject.AddComponent<EasyAntiCheatService>();

            if (FindAnyObjectByType<Light>() == null)
            {
                var sunGo = new GameObject("DirectionalSun");
                var sun = sunGo.AddComponent<Light>();
                sun.type = LightType.Directional;
                sun.color = new Color(1.0f, 0.97f, 0.92f);
                sun.intensity = 1.35f;
                sun.shadows = LightShadows.Soft;
                sunGo.transform.rotation = Quaternion.Euler(48f, -35f, 0f);
            }

            RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = new Color(0.42f, 0.50f, 0.62f);
            RenderSettings.ambientEquatorColor = new Color(0.30f, 0.34f, 0.40f);
            RenderSettings.ambientGroundColor = new Color(0.16f, 0.18f, 0.22f);

            var spawner = GetComponent<WaveSpawnerManager>();
            if (spawner == null) spawner = gameObject.AddComponent<WaveSpawnerManager>();

            ArenaBuilder.BuildArenaGeometry(spawner);

            var motor = FindAnyObjectByType<ThirdPersonMotor>();
            if (motor == null)
            {
                var playerGo = new GameObject("PlayerOperator");
                playerGo.transform.position = new Vector3(0f, 1.1f, 0f);
                playerGo.AddComponent<CharacterController>();
                motor = playerGo.AddComponent<ThirdPersonMotor>();
            }
            motor.SetSpawnPoint(new Vector3(0f, 1.1f, 0f));

            Camera mainCam = Camera.main;
            if (mainCam == null)
            {
                var camGo = new GameObject("Main Camera");
                camGo.tag = "MainCamera";
                mainCam = camGo.AddComponent<Camera>();
                camGo.AddComponent<AudioListener>();
            }
            mainCam.nearClipPlane = 0.15f;
            mainCam.farClipPlane = 450f;
            mainCam.clearFlags = CameraClearFlags.SolidColor;
            mainCam.backgroundColor = new Color(0.09f, 0.13f, 0.20f);

            var tpCam = mainCam.GetComponent<ThirdPersonCamera>();
            if (tpCam == null) tpCam = mainCam.gameObject.AddComponent<ThirdPersonCamera>();
            tpCam.FollowTarget = motor.transform;
            tpCam.SetInitialYaw(0f);
            motor.CameraRig = tpCam;

            GameSettings.LoadAndApply(tpCam);

            var weapons = motor.GetComponent<WeaponController>();
            if (weapons == null) weapons = motor.gameObject.AddComponent<WeaponController>();
            weapons.Motor = motor;
            weapons.CameraRig = tpCam;

            spawner.Player = motor;

            var hud = GetComponent<GameHUD>();
            if (hud == null) hud = gameObject.AddComponent<GameHUD>();
            hud.Motor = motor;
            hud.CameraRig = tpCam;
            hud.Weapons = weapons;
            hud.Spawner = spawner;
        }
    }
}
