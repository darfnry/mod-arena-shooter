using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using UnityEngine;
using Debug = UnityEngine.Debug;
#if !EOS_DISABLE
using Epic.OnlineServices;
using Epic.OnlineServices.AntiCheatClient;
using Epic.OnlineServices.AntiCheatCommon;
using PlayEveryWare.EpicOnlineServices;
#endif

namespace ModArena.Core
{
    [Serializable]
    public class IntegrityFileEntry
    {
        public string relativePath;
        public string sha256;
        public long sizeBytes;
    }

    [Serializable]
    public class IntegrityCatalog
    {
        public string productId;
        public string generatedUtc;
        public List<IntegrityFileEntry> entries = new List<IntegrityFileEntry>();
    }

    /// <summary>
    /// Manages Epic Online Services Easy Anti-Cheat (EAC) client initialization,
    /// file integrity catalog verification, runtime anti-tamper scanning, and violation alerts.
    /// </summary>
    public class EasyAntiCheatService : MonoBehaviour
    {
        public static EasyAntiCheatService Instance { get; private set; }

        private static readonly string[] HashVerifiedRelativePaths =
        {
            "ModArenaShooter.exe",
            "ModArenaShooter_Data/Managed/Assembly-CSharp.dll",
            "ModArenaShooter_Data/Plugins/x86_64/EOSSDK-Win64-Shipping.dll"
        };

        private static readonly string[] ForbiddenModuleSubstrings =
        {
            "quartz_rs",
            "hudhook",
            "cheatengine",
            "x64dbg"
        };

        private static readonly string[] ForbiddenProcessNames =
        {
            "Quartz",
            "quartz-inject"
        };

        public bool IsEacPackaged { get; private set; }
        public bool IsLaunchedUnderEac { get; private set; }
        public bool IsEosInitialized { get; private set; }
        public bool IsIntegrityCatalogVerified { get; private set; }
        public bool IsProtectedSessionActive { get; private set; }
        public bool HasIntegrityViolation { get; private set; }
        public string LastViolationMessage { get; private set; } = string.Empty;
        public string ProductIdShort { get; private set; } = "unset";
        public string DeploymentIdShort { get; private set; } = "unset";
        public uint ModuleBuildId { get; private set; }

        public string StatusLabel
        {
            get
            {
                if (HasIntegrityViolation)
                    return "INTEGRITY VIOLATION DETECTED";
                if (IsProtectedSessionActive)
                    return "EAC ACTIVE (EOS SDK + Integrity Protected)";
                if (IsEosInitialized && IsLaunchedUnderEac)
                    return "EAC READY (Module Active)";
                if (IsEosInitialized)
                    return "EAC SDK INITIALIZED";
                if (IsEacPackaged)
                    return "EAC CONFIGURED";
                return "EAC INACTIVE (Editor / Unpackaged)";
            }
        }

        private string _buildRoot = string.Empty;
        private string[] _allowedModulePrefixes = Array.Empty<string>();
        private bool _nativeSessionStarted;

#if UNITY_STANDALONE_WIN || UNITY_EDITOR_WIN
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr GetModuleHandle(string lpModuleName);

        [DllImport("kernel32.dll")]
        private static extern bool IsDebuggerPresent();

        [DllImport("kernel32.dll")]
        private static extern IntPtr GetCurrentProcess();

        [DllImport("psapi.dll", SetLastError = true)]
        private static extern bool EnumProcessModules(IntPtr hProcess, [Out] IntPtr[] lphModule, uint cb, out uint lpcbNeeded);

        [DllImport("psapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern uint GetModuleFileNameExW(IntPtr hProcess, IntPtr hModule, [Out] char[] lpFilename, uint nSize);
#endif

#if !EOS_DISABLE
        private AntiCheatClientInterface _antiCheatClient;
        private ulong _integrityNotifyId = Common.INVALID_NOTIFICATIONID;
        private ulong _messageToPeerNotifyId = Common.INVALID_NOTIFICATIONID;
        private ulong _peerAuthNotifyId = Common.INVALID_NOTIFICATIONID;
        private ulong _peerActionNotifyId = Common.INVALID_NOTIFICATIONID;

        public event Action<OnClientIntegrityViolatedCallbackInfo> IntegrityViolated;
        public event Action<OnMessageToClientCallbackInfo> MessageToPeerReady;
        public event Action<OnClientAuthStatusChangedCallbackInfo> PeerAuthStatusChanged;
        public event Action<OnClientActionRequiredCallbackInfo> PeerActionRequired;
#endif

        public event Action<string> ViolationDetected;

        private void Awake()
        {
            if (Instance != null && Instance != this)
            {
                Destroy(this);
                return;
            }
            Instance = this;
            InitializeService();
        }

        private void InitializeService()
        {
            DetectPackagedFilesAndLaunchContext();
            BuildAllowedModulePrefixes();

#if !EOS_DISABLE
            try
            {
                var productConfig = Config.Get<ProductConfig>();
                var platformConfig = Config.Get<WindowsConfig>();

                string productHex = productConfig != null && productConfig.ProductId != Guid.Empty
                    ? productConfig.ProductId.ToString("N").ToLowerInvariant()
                    : string.Empty;
                string deployHex = platformConfig != null && platformConfig.deployment.DeploymentId != Guid.Empty
                    ? platformConfig.deployment.DeploymentId.ToString("N").ToLowerInvariant()
                    : string.Empty;

                ProductIdShort = string.IsNullOrEmpty(productHex) ? "unset" : productHex.Substring(0, Math.Min(8, productHex.Length));
                DeploymentIdShort = string.IsNullOrEmpty(deployHex) ? "unset" : deployHex.Substring(0, Math.Min(8, deployHex.Length));

                bool hasConfigIds = !string.IsNullOrEmpty(productHex) && !string.IsNullOrEmpty(deployHex);
                if (hasConfigIds)
                {
                    InitializeEosAndAntiCheat();
                }
                else
                {
                    Debug.LogWarning("[ModArena EAC] Missing EOS ProductId or DeploymentId in StreamingAssets/EOS.");
                }
            }
            catch (Exception ex)
            {
                Debug.LogWarning($"[ModArena EAC] Failed inspecting EOS configuration: {ex.Message}");
            }
#endif

            VerifyFileIntegrityCatalog();

            if (!HasIntegrityViolation && IsEosInitialized && IsIntegrityCatalogVerified)
            {
                IsProtectedSessionActive = true;
            }

            if (IsEacPackaged)
            {
                InvokeRepeating(nameof(RunRuntimeSecurityScan), 1.0f, 1.5f);
            }
        }

        private void DetectPackagedFilesAndLaunchContext()
        {
            _buildRoot = Directory.GetParent(Application.dataPath)?.FullName ?? string.Empty;
            if (!string.IsNullOrEmpty(_buildRoot))
            {
                string settingsJson = Path.Combine(_buildRoot, "EasyAntiCheat", "Settings.json");
                string launcherExe = Path.Combine(_buildRoot, "EACLauncher.exe");
                IsEacPackaged = File.Exists(settingsJson) && File.Exists(launcherExe);
            }

            bool hasEacArg = HasCommandLineFlag("-eac_launcher") ||
                             HasCommandLineFlag("-eac-nop-loaded") ||
                             HasCommandLineFlag("-epicapp") ||
                             HasCommandLineFlag("-epicenv");

            bool hasEacModule = false;
#if UNITY_STANDALONE_WIN || UNITY_EDITOR_WIN
            hasEacModule = GetModuleHandle("EasyAntiCheat_EOS.dll") != IntPtr.Zero ||
                           GetModuleHandle("EasyAntiCheat_x64.dll") != IntPtr.Zero;
#endif
            IsLaunchedUnderEac = hasEacArg || hasEacModule;
        }

        private void BuildAllowedModulePrefixes()
        {
            var prefixes = new List<string>();
            AddPrefixIfValid(prefixes, _buildRoot);
            AddPrefixIfValid(prefixes, Environment.GetFolderPath(Environment.SpecialFolder.Windows));
            AddPrefixIfValid(prefixes, Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles));
            AddPrefixIfValid(prefixes, Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86));
            AddPrefixIfValid(prefixes, Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData));
            _allowedModulePrefixes = prefixes.ToArray();
        }

        private static void AddPrefixIfValid(List<string> list, string rawPath)
        {
            if (string.IsNullOrWhiteSpace(rawPath))
                return;
            try
            {
                string normalized = Path.GetFullPath(rawPath).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
                                    + Path.DirectorySeparatorChar;
                list.Add(normalized);
            }
            catch
            {
                // Ignore malformed environment paths.
            }
        }

        private static bool HasCommandLineFlag(string prefix)
        {
            string[] args = Environment.GetCommandLineArgs();
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i].StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    return true;
            }
            return false;
        }

        private void VerifyFileIntegrityCatalog()
        {
            if (!IsEacPackaged || string.IsNullOrEmpty(_buildRoot))
            {
                IsIntegrityCatalogVerified = !Application.isEditor ? false : true;
                return;
            }

            string catalogPath = Path.Combine(_buildRoot, "EasyAntiCheat", "Certificates", "runtime_catalog.json");
            if (!File.Exists(catalogPath))
            {
                TriggerIntegrityViolation("MissingIntegrityCatalog", "EasyAntiCheat/Certificates/runtime_catalog.json not found.");
                return;
            }

            try
            {
                string json = File.ReadAllText(catalogPath);
                var catalog = JsonUtility.FromJson<IntegrityCatalog>(json);
                if (catalog == null || catalog.entries == null || catalog.entries.Count == 0)
                {
                    TriggerIntegrityViolation("CorruptIntegrityCatalog", "Integrity catalog is empty or unreadable.");
                    return;
                }

                for (int i = 0; i < catalog.entries.Count; i++)
                {
                    var entry = catalog.entries[i];
                    string fullPath = Path.Combine(_buildRoot, entry.relativePath.Replace('/', Path.DirectorySeparatorChar));
                    if (!File.Exists(fullPath))
                    {
                        TriggerIntegrityViolation("FileIntegrityViolation", $"Missing protected file: {entry.relativePath}");
                        return;
                    }

                    var info = new FileInfo(fullPath);
                    if (info.Length != entry.sizeBytes)
                    {
                        TriggerIntegrityViolation("FileIntegrityViolation", $"Size mismatch on protected file: {entry.relativePath}");
                        return;
                    }

                    if (RequiresFullHashCheck(entry.relativePath))
                    {
                        string actualHash = ComputeSha256Hex(fullPath);
                        if (!string.Equals(actualHash, entry.sha256, StringComparison.OrdinalIgnoreCase))
                        {
                            TriggerIntegrityViolation("FileIntegrityViolation", $"Modified game file: {entry.relativePath}");
                            return;
                        }
                    }
                }

                IsIntegrityCatalogVerified = true;
                Debug.Log($"[ModArena EAC] Integrity catalog verified ({catalog.entries.Count} protected files).");
            }
            catch (Exception ex)
            {
                TriggerIntegrityViolation("IntegrityCheckError", ex.Message);
            }
        }

        private static bool RequiresFullHashCheck(string relativePath)
        {
            for (int i = 0; i < HashVerifiedRelativePaths.Length; i++)
            {
                if (string.Equals(relativePath, HashVerifiedRelativePaths[i], StringComparison.OrdinalIgnoreCase))
                    return true;
            }
            return false;
        }

        public static string ComputeSha256Hex(string filePath)
        {
            using var sha = SHA256.Create();
            using var stream = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            byte[] hash = sha.ComputeHash(stream);
            return BitConverter.ToString(hash).Replace("-", string.Empty).ToLowerInvariant();
        }

        private void RunRuntimeSecurityScan()
        {
#if !UNITY_EDITOR
            if (Debugger.IsAttached)
            {
                TriggerIntegrityViolation("DebuggerDetected", "Managed debugger attached to protected process.");
                return;
            }

#if UNITY_STANDALONE_WIN
            if (IsDebuggerPresent())
            {
                TriggerIntegrityViolation("DebuggerDetected", "Native debugger attached to protected process.");
                return;
            }
#endif

            for (int i = 0; i < ForbiddenProcessNames.Length; i++)
            {
                string procName = ForbiddenProcessNames[i];
                Process[] matches = null;
                try
                {
                    matches = Process.GetProcessesByName(procName);
                    if (matches != null && matches.Length > 0)
                    {
                        TriggerIntegrityViolation("ForbiddenToolDetected", $"External overlay/injector process detected: {procName}.exe");
                        return;
                    }
                }
                catch
                {
                    // Ignore inaccessible process enumeration errors.
                }
                finally
                {
                    if (matches != null)
                    {
                        for (int m = 0; m < matches.Length; m++)
                            matches[m]?.Dispose();
                    }
                }
            }

#if UNITY_STANDALONE_WIN
            try
            {
                IntPtr hProcess = GetCurrentProcess();
                IntPtr[] handles = new IntPtr[512];
                if (EnumProcessModules(hProcess, handles, (uint)(handles.Length * IntPtr.Size), out uint needed))
                {
                    int count = (int)Math.Min(handles.Length, needed / (uint)IntPtr.Size);
                    char[] nameBuf = new char[1024];
                    for (int i = 0; i < count; i++)
                    {
                        uint len = GetModuleFileNameExW(hProcess, handles[i], nameBuf, (uint)nameBuf.Length);
                        if (len == 0)
                            continue;

                        string modPath = new string(nameBuf, 0, (int)len);
                        string modName = Path.GetFileName(modPath);

                        for (int f = 0; f < ForbiddenModuleSubstrings.Length; f++)
                        {
                            if (modName.IndexOf(ForbiddenModuleSubstrings[f], StringComparison.OrdinalIgnoreCase) >= 0)
                            {
                                TriggerIntegrityViolation("ForbiddenModuleLoaded", $"Untrusted module injected: {modName}");
                                return;
                            }
                        }

                        if (!IsAllowedModulePath(modPath))
                        {
                            TriggerIntegrityViolation("ForbiddenModuleLoaded", $"Untrusted module path: {modPath}");
                            return;
                        }
                    }
                }
            }
            catch
            {
                // Ignore transient native module snapshot failures.
            }
#endif
#endif
        }

        private bool IsAllowedModulePath(string modulePath)
        {
            string normalized;
            try
            {
                normalized = Path.GetFullPath(modulePath);
            }
            catch
            {
                return false;
            }

            for (int i = 0; i < _allowedModulePrefixes.Length; i++)
            {
                if (normalized.StartsWith(_allowedModulePrefixes[i], StringComparison.OrdinalIgnoreCase))
                    return true;
            }
            return false;
        }

        private void TriggerIntegrityViolation(string violationType, string message)
        {
            string formatted = $"{violationType}: {message}";
            bool isNew = !HasIntegrityViolation || !string.Equals(LastViolationMessage, formatted, StringComparison.Ordinal);

            HasIntegrityViolation = true;
            IsProtectedSessionActive = false;
            LastViolationMessage = formatted;

            if (isNew)
            {
                Debug.LogError($"[ModArena EAC] Client integrity violation detected! {formatted}");
                ViolationDetected?.Invoke(formatted);
            }
        }

#if !EOS_DISABLE
        private void InitializeEosAndAntiCheat()
        {
            try
            {
                if (FindAnyObjectByType<EOSManager>() == null)
                {
                    var eosGo = new GameObject("EOSManager");
                    eosGo.AddComponent<EOSManager>();
                }

                var platform = EOSManager.Instance.GetEOSPlatformInterface();
                if (platform == null)
                {
                    Debug.LogWarning("[ModArena EAC] EOS PlatformInterface is null after EOSManager creation.");
                    return;
                }

                IsEosInitialized = true;
                _antiCheatClient = platform.GetAntiCheatClientInterface();
                if (_antiCheatClient == null)
                {
                    Debug.LogWarning("[ModArena EAC] AntiCheatClientInterface unavailable.");
                    return;
                }

                var integrityOpts = new AddNotifyClientIntegrityViolatedOptions();
                _integrityNotifyId = _antiCheatClient.AddNotifyClientIntegrityViolated(ref integrityOpts, null, OnClientIntegrityViolated);

                var msgPeerOpts = new AddNotifyMessageToPeerOptions();
                _messageToPeerNotifyId = _antiCheatClient.AddNotifyMessageToPeer(ref msgPeerOpts, null, OnMessageToPeer);

                var authOpts = new AddNotifyPeerAuthStatusChangedOptions();
                _peerAuthNotifyId = _antiCheatClient.AddNotifyPeerAuthStatusChanged(ref authOpts, null, OnPeerAuthStatusChanged);

                var actionOpts = new AddNotifyPeerActionRequiredOptions();
                _peerActionNotifyId = _antiCheatClient.AddNotifyPeerActionRequired(ref actionOpts, null, OnPeerActionRequired);

                var buildIdOpts = new GetModuleBuildIdOptions();
                if (_antiCheatClient.GetModuleBuildId(ref buildIdOpts, out uint buildId) == Result.Success)
                {
                    ModuleBuildId = buildId;
                    IsLaunchedUnderEac = true;
                }

                Debug.Log($"[ModArena EAC] EOS Platform & AntiCheatClient initialized (ModuleBuildId={ModuleBuildId}, UnderEAC={IsLaunchedUnderEac}).");
            }
            catch (Exception ex)
            {
                Debug.LogWarning($"[ModArena EAC] Could not initialize EOS Anti-Cheat client: {ex.Message}");
            }
        }

        public bool BeginProtectedSession(AntiCheatClientMode mode = AntiCheatClientMode.PeerToPeer)
        {
            if (_antiCheatClient == null || _nativeSessionStarted)
                return _nativeSessionStarted;

            var localUserId = EOSManager.Instance.GetProductUserId();
            if (localUserId == null)
            {
                Debug.LogWarning("[ModArena EAC] BeginProtectedSession skipped: no EOS Connect ProductUserId logged in.");
                return false;
            }

            var options = new BeginSessionOptions
            {
                LocalUserId = localUserId,
                Mode = mode
            };

            Result result = _antiCheatClient.BeginSession(ref options);
            if (result == Result.Success)
            {
                _nativeSessionStarted = true;
                IsProtectedSessionActive = !HasIntegrityViolation;
                Debug.Log("[ModArena EAC] Native EAC protected session started.");
                return true;
            }

            Debug.LogError($"[ModArena EAC] BeginSession failed: {result}");
            return false;
        }

        public void EndProtectedSession()
        {
            if (_antiCheatClient == null || !_nativeSessionStarted)
                return;

            var options = new EndSessionOptions();
            Result result = _antiCheatClient.EndSession(ref options);
            _nativeSessionStarted = false;

            if (result != Result.Success)
            {
                Debug.LogWarning($"[ModArena EAC] EndSession returned: {result}");
            }
        }

        private void OnClientIntegrityViolated(ref OnClientIntegrityViolatedCallbackInfo data)
        {
            TriggerIntegrityViolation(data.ViolationType.ToString(), data.ViolationMessage);
            IntegrityViolated?.Invoke(data);
        }

        private void OnMessageToPeer(ref OnMessageToClientCallbackInfo data)
        {
            MessageToPeerReady?.Invoke(data);
        }

        private void OnPeerAuthStatusChanged(ref OnClientAuthStatusChangedCallbackInfo data)
        {
            PeerAuthStatusChanged?.Invoke(data);
        }

        private void OnPeerActionRequired(ref OnClientActionRequiredCallbackInfo data)
        {
            PeerActionRequired?.Invoke(data);
        }

        private void OnDestroy()
        {
            if (Instance == this)
                Instance = null;

            CancelInvoke(nameof(RunRuntimeSecurityScan));
            EndProtectedSession();

            if (_antiCheatClient != null)
            {
                if (_integrityNotifyId != Common.INVALID_NOTIFICATIONID)
                    _antiCheatClient.RemoveNotifyClientIntegrityViolated(_integrityNotifyId);
                if (_messageToPeerNotifyId != Common.INVALID_NOTIFICATIONID)
                    _antiCheatClient.RemoveNotifyMessageToPeer(_messageToPeerNotifyId);
                if (_peerAuthNotifyId != Common.INVALID_NOTIFICATIONID)
                    _antiCheatClient.RemoveNotifyPeerAuthStatusChanged(_peerAuthNotifyId);
                if (_peerActionNotifyId != Common.INVALID_NOTIFICATIONID)
                    _antiCheatClient.RemoveNotifyPeerActionRequired(_peerActionNotifyId);
            }
        }
#else
        public bool BeginProtectedSession() => false;
        public void EndProtectedSession() { }
        private void OnDestroy()
        {
            if (Instance == this)
                Instance = null;
            CancelInvoke(nameof(RunRuntimeSecurityScan));
        }
#endif
    }
}
