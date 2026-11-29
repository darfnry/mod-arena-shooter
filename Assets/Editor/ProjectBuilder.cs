using System;
using System.IO;
using UnityEditor;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEngine;
using ModArena.Core;
using PlayEveryWare.EpicOnlineServices;
using PlayEveryWare.EpicOnlineServices.Editor.Config;

namespace ModArena.EditorTools
{
    public static partial class ProjectBuilder
    {
        private const string ScenePath = "Assets/Scenes/SandboxArena.unity";

        private static readonly Guid OldPlaceholderProductId = new Guid("a1b2c3d4-e5f6-4a7b-8c9d-0e1f2a3b4c5d");
        private const string OldPlaceholderSandboxId = "p-modarenashooter000000000000001";
        private static readonly Guid OldPlaceholderDeploymentId = new Guid("b2c3d4e5-f6a7-4b8c-9d0e-1f2a3b4c5d6e");
        private const string OldPlaceholderClientId = "xyza7891PLACEHOLDERCLIENTID00000";
        private const string OldPlaceholderClientSecret = "PLACEHOLDER-CLIENT-SECRET-REPLACE-IN-DEV-PORTAL";

        // Real EOS credentials live in EosCredentials.local.cs (git-ignored), which implements
        // LoadLocalCredentials(). Without that file the placeholders below are used.
        private static Guid DefaultProductId = OldPlaceholderProductId;
        private static string DefaultSandboxId = OldPlaceholderSandboxId;
        private static Guid DefaultDeploymentId = OldPlaceholderDeploymentId;
        private static string DefaultClientId = OldPlaceholderClientId;
        private static string DefaultClientSecret = OldPlaceholderClientSecret;
        private static string DefaultEncryptionKey = "1111111111111111111111111111111111111111111111111111111111111111";

        static ProjectBuilder() { LoadLocalCredentials(); }
        static partial void LoadLocalCredentials();

        private static readonly string[] ProtectedBuildFiles =
        {
            "ModArenaShooter.exe",
            "UnityPlayer.dll",
            "EACLauncher.exe",
            "ModArenaShooter_Data/Managed/Assembly-CSharp.dll",
            "ModArenaShooter_Data/Plugins/x86_64/EOSSDK-Win64-Shipping.dll",
            "MonoBleedingEdge/EmbedRuntime/mono-2.0-bdwgc.dll"
        };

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

        [MenuItem("ModArena/Configure EOS & Easy Anti-Cheat")]
        public static void EnsureEOSConfiguration()
        {
            string projectRoot = Directory.GetCurrentDirectory();
            string streamingEosDir = Path.Combine(Application.streamingAssetsPath, "EOS");
            string etcConfigDir = Path.Combine(projectRoot, "etc/config");
            Directory.CreateDirectory(streamingEosDir);
            Directory.CreateDirectory(etcConfigDir);

            var productConfig = PlayEveryWare.EpicOnlineServices.Config.Get<ProductConfig>();
            if (string.IsNullOrWhiteSpace(productConfig.ProductName))
            {
                productConfig.ProductName = "ModArenaShooter";
            }
            if (string.IsNullOrWhiteSpace(productConfig.ProductVersion))
            {
                productConfig.ProductVersion = string.IsNullOrWhiteSpace(Application.version) ? "0.1.0" : Application.version;
            }
            if (productConfig.ProductId == Guid.Empty || productConfig.ProductId == OldPlaceholderProductId)
            {
                productConfig.ProductId = DefaultProductId;
            }

            if (!productConfig.Environments.TryGetFirstDefinedNamedDeployment(out var firstDeployment) ||
                firstDeployment.Value.DeploymentId == OldPlaceholderDeploymentId ||
                string.Equals(firstDeployment.Value.SandboxId.ToString(), OldPlaceholderSandboxId, StringComparison.OrdinalIgnoreCase))
            {
                productConfig.Environments = new ProductionEnvironments();
                var defaultDeployment = new Deployment
                {
                    SandboxId = SandboxId.FromString(DefaultSandboxId),
                    DeploymentId = DefaultDeploymentId
                };
                productConfig.Environments.AddDeployment(defaultDeployment);
                productConfig.Environments.TryGetFirstDefinedNamedDeployment(out firstDeployment);
            }

            if (!productConfig.TryGetFirstCompleteNamedClientCredentials(out var firstCredentials) ||
                string.Equals(firstCredentials.Value.ClientId, OldPlaceholderClientId, StringComparison.Ordinal) ||
                string.Equals(firstCredentials.Value.ClientSecret, OldPlaceholderClientSecret, StringComparison.Ordinal))
            {
                productConfig.Clients = new PlayEveryWare.Common.SetOfNamed<EOSClientCredentials>("Client");
                var defaultCredentials = new EOSClientCredentials(
                    DefaultClientId,
                    DefaultClientSecret,
                    DefaultEncryptionKey);
                productConfig.Clients.Add(defaultCredentials);
                productConfig.TryGetFirstCompleteNamedClientCredentials(out firstCredentials);
            }
            else if (!firstCredentials.Value.IsEncryptionKeyValid())
            {
                firstCredentials.Value.EncryptionKey = DefaultEncryptionKey;
            }
            productConfig.Write();

            var windowsConfig = PlayEveryWare.EpicOnlineServices.Config.Get<WindowsConfig>();
            if ((!windowsConfig.deployment.IsComplete ||
                 windowsConfig.deployment.DeploymentId == OldPlaceholderDeploymentId ||
                 string.Equals(windowsConfig.deployment.SandboxId.ToString(), OldPlaceholderSandboxId, StringComparison.OrdinalIgnoreCase)) &&
                firstDeployment != null)
            {
                windowsConfig.deployment = firstDeployment.Value;
            }
            if ((windowsConfig.clientCredentials == null ||
                 !windowsConfig.clientCredentials.IsComplete ||
                 !windowsConfig.clientCredentials.IsEncryptionKeyValid() ||
                 string.Equals(windowsConfig.clientCredentials.ClientId, OldPlaceholderClientId, StringComparison.Ordinal) ||
                 string.Equals(windowsConfig.clientCredentials.ClientSecret, OldPlaceholderClientSecret, StringComparison.Ordinal)) &&
                firstCredentials != null)
            {
                windowsConfig.clientCredentials = firstCredentials.Value;
            }
            windowsConfig.threadAffinity ??= new();
            windowsConfig.Write();

            var toolsConfig = PlayEveryWare.EpicOnlineServices.Config.Get<ToolsConfig>();
            toolsConfig.useEAC = true;
            if (string.IsNullOrWhiteSpace(toolsConfig.bootstrapperNameOverride))
            {
                toolsConfig.bootstrapperNameOverride = "EOSBootstrapper.exe";
            }

            string defaultToolPath = Path.GetFullPath("Packages/com.playeveryware.eos/bin~/EAC/Windows/anticheat_integritytool.exe");
            if ((string.IsNullOrWhiteSpace(toolsConfig.pathToEACIntegrityTool) || !File.Exists(toolsConfig.pathToEACIntegrityTool)) &&
                File.Exists(defaultToolPath))
            {
                toolsConfig.pathToEACIntegrityTool = defaultToolPath;
            }

            string defaultCfgPath = Path.GetFullPath("Packages/com.playeveryware.eos/Editor/Platforms/Standalone/anticheat_integritytool.cfg");
            if ((string.IsNullOrWhiteSpace(toolsConfig.pathToEACIntegrityConfig) || !File.Exists(toolsConfig.pathToEACIntegrityConfig)) &&
                File.Exists(defaultCfgPath))
            {
                toolsConfig.pathToEACIntegrityConfig = defaultCfgPath;
            }

            string defaultSplashPath = Path.GetFullPath("Packages/com.playeveryware.eos/PlatformSpecificAssets~/EOS/Windows/EasyAntiCheat/SplashScreen.png");
            if ((string.IsNullOrWhiteSpace(toolsConfig.pathToEACSplashImage) || !File.Exists(toolsConfig.pathToEACSplashImage)) &&
                File.Exists(defaultSplashPath))
            {
                toolsConfig.pathToEACSplashImage = defaultSplashPath;
            }

            string privateKeyPath = Path.Combine(projectRoot, "etc/config/eac_certs/base_private.key");
            string certificatePath = Path.Combine(projectRoot, "etc/config/eac_certs/base_certificate.cer");
            if (File.Exists(privateKeyPath) && File.Exists(certificatePath))
            {
                toolsConfig.pathToEACPrivateKey = Path.GetFullPath(privateKeyPath);
                toolsConfig.pathToEACCertificate = Path.GetFullPath(certificatePath);
            }

            toolsConfig.Write();
            AssetDatabase.Refresh();
            Debug.Log($"[ModArena] EOS & EAC configured (ProductId={productConfig.ProductId:N}, DeploymentId={windowsConfig.deployment.DeploymentId:N}, UseEAC={toolsConfig.useEAC}).");
        }

        [MenuItem("ModArena/Build Windows Standalone")]
        public static void BuildAll()
        {
            GenerateScene();
            EnsureEOSConfiguration();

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
                return;
            }

            if (!GenerateBuildIntegrityCatalog(buildDir))
            {
                Debug.LogError("[ModArena] Failed generating Easy Anti-Cheat build integrity catalog.");
                EditorApplication.Exit(1);
                return;
            }

            if (!VerifyEACBuildArtifacts(buildDir))
            {
                Debug.LogError("[ModArena] Build completed, but required EAC artifacts failed verification.");
                EditorApplication.Exit(1);
                return;
            }

            Debug.Log($"[ModArena] Standalone build succeeded with Easy Anti-Cheat! Output: {exePath} ({report.summary.totalSize / (1024 * 1024)} MB)");
            EditorApplication.Exit(0);
        }

        private static bool GenerateBuildIntegrityCatalog(string buildDir)
        {
            var productConfig = PlayEveryWare.EpicOnlineServices.Config.Get<ProductConfig>();
            var catalog = new IntegrityCatalog
            {
                productId = productConfig.ProductId.ToString("N").ToLowerInvariant(),
                generatedUtc = DateTime.UtcNow.ToString("o")
            };

            foreach (string relPath in ProtectedBuildFiles)
            {
                string fullPath = Path.Combine(buildDir, relPath.Replace('/', Path.DirectorySeparatorChar));
                if (!File.Exists(fullPath))
                {
                    Debug.LogError($"[ModArena] Cannot hash missing protected file: {fullPath}");
                    return false;
                }

                catalog.entries.Add(new IntegrityFileEntry
                {
                    relativePath = relPath,
                    sha256 = EasyAntiCheatService.ComputeSha256Hex(fullPath),
                    sizeBytes = new FileInfo(fullPath).Length
                });
            }

            string certsDir = Path.Combine(buildDir, "EasyAntiCheat", "Certificates");
            Directory.CreateDirectory(certsDir);
            string catalogPath = Path.Combine(certsDir, "runtime_catalog.json");
            File.WriteAllText(catalogPath, JsonUtility.ToJson(catalog, true));
            Debug.Log($"[ModArena] Wrote integrity catalog ({catalog.entries.Count} files) to {catalogPath}");
            return true;
        }

        private static bool VerifyEACBuildArtifacts(string buildDir)
        {
            string[] requiredRelativePaths =
            {
                "ModArenaShooter.exe",
                "EACLauncher.exe",
                "EOSBootstrapper.exe",
                "EasyAntiCheat/EasyAntiCheat_EOS_Setup.exe",
                "EasyAntiCheat/Settings.json",
                "EasyAntiCheat/SplashScreen.png",
                "EasyAntiCheat/Certificates/runtime_catalog.json",
                "ModArenaShooter_Data/StreamingAssets/EOS/eos_product_config.json",
                "ModArenaShooter_Data/StreamingAssets/EOS/eos_windows_config.json",
                "ModArenaShooter_Data/Plugins/x86_64/EOSSDK-Win64-Shipping.dll"
            };

            bool ok = true;
            foreach (string relPath in requiredRelativePaths)
            {
                string fullPath = Path.Combine(buildDir, relPath);
                if (!File.Exists(fullPath))
                {
                    Debug.LogError($"[ModArena] Missing EAC/EOS build artifact: {fullPath}");
                    ok = false;
                }
            }

            string settingsPath = Path.Combine(buildDir, "EasyAntiCheat/Settings.json");
            if (File.Exists(settingsPath))
            {
                string settingsJson = File.ReadAllText(settingsPath);
                string[] unreplacedTokens = { "<ProductName>", "<ExeName>", "<ProductID>", "<SandboxID>", "<DeploymentID>" };
                foreach (string token in unreplacedTokens)
                {
                    if (settingsJson.Contains(token))
                    {
                        Debug.LogError($"[ModArena] EasyAntiCheat/Settings.json contains unreplaced token: {token}");
                        ok = false;
                    }
                }
            }

            return ok;
        }
    }
}
