using System.IO;
using UnityEditor;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEngine;
using ModArena.Core;

namespace ModArena.EditorTools
{
    public static class ProjectBuilder
    {
        private const string ScenePath = "Assets/Scenes/SandboxArena.unity";

        [MenuItem("ModArena/Generate Sandbox Arena Scene")]
        public static void GenerateScene()
        {
            Directory.CreateDirectory("Assets/Scenes");
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            // Directional Sun
            var sunGo = new GameObject("Directional Light");
            var sun = sunGo.AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1.0f, 0.97f, 0.92f);
            sun.intensity = 1.35f;
            sun.shadows = LightShadows.Soft;
            sunGo.transform.rotation = Quaternion.Euler(48f, -35f, 0f);

            // Main Camera placeholder (configured & tracked by ThirdPersonCamera on boot)
            var camGo = new GameObject("Main Camera");
            camGo.tag = "MainCamera";
            var cam = camGo.AddComponent<Camera>();
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = new Color(0.09f, 0.13f, 0.20f);
            cam.transform.position = new Vector3(0f, 3.2f, -4.5f);
            camGo.AddComponent<AudioListener>();

            // Bootstrapper object
            var bootGo = new GameObject("ModArenaBootstrap");
            bootGo.AddComponent<GameBootstrap>();

            // Also include URP Lit & Unlit shader references in Resources so Shader.Find never gets stripped in player builds!
            EnsureShaderKeeperAsset();

            EditorSceneManager.SaveScene(scene, ScenePath);
            EditorBuildSettings.scenes = new[]
            {
                new EditorBuildSettingsScene(ScenePath, true)
            };

            AssetDatabase.SaveAssets();
            Debug.Log("[ModArena] Successfully generated and saved " + ScenePath);
        }

        private static void EnsureShaderKeeperAsset()
        {
            Directory.CreateDirectory("Assets/Resources/ShaderKeep");
            CreateKeepMat("Assets/Resources/ShaderKeep/KeepURPLitBase.mat", "Universal Render Pipeline/Lit", false);
            CreateKeepMat("Assets/Resources/ShaderKeep/KeepURPLitEmissive.mat", "Universal Render Pipeline/Lit", true);
            CreateKeepMat("Assets/Resources/ShaderKeep/KeepURPUnlit.mat", "Universal Render Pipeline/Unlit", false);
        }

        private static void CreateKeepMat(string path, string shaderName, bool emission)
        {
            Shader s = Shader.Find(shaderName);
            if (s == null) return;
            var mat = new Material(s);
            if (emission)
            {
                mat.EnableKeyword("_EMISSION");
                if (mat.HasProperty("_EmissionColor"))
                    mat.SetColor("_EmissionColor", Color.cyan);
            }
            AssetDatabase.CreateAsset(mat, path);
        }

        [MenuItem("ModArena/Build Windows Standalone")]
        public static void BuildAll()
        {
            GenerateScene();

            string buildDir = Path.Combine(Directory.GetCurrentDirectory(), "Build");
            Directory.CreateDirectory(buildDir);
            string exePath = Path.Combine(buildDir, "ModArenaShooter.exe");

            var opts = new BuildPlayerOptions
            {
                scenes = new[] { ScenePath },
                locationPathName = exePath,
                target = BuildTarget.StandaloneWindows64,
                options = BuildOptions.None
            };

            BuildReport report = BuildPipeline.BuildPlayer(opts);
            if (report.summary.result != BuildResult.Succeeded)
            {
                Debug.LogError($"[ModArena] Build failed: {report.summary.result} ({report.summary.totalErrors} errors)");
                EditorApplication.Exit(1);
            }
            else
            {
                Debug.Log($"[ModArena] Standalone build succeeded! Output: {exePath} ({report.summary.totalSize / (1024 * 1024)} MB)");
                EditorApplication.Exit(0);
            }
        }
    }
}
