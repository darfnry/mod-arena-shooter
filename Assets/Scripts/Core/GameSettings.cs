using UnityEngine;
using ModArena.Player;

namespace ModArena.Core
{
    public static class GameSettings
    {
        public static float MouseSensitivity = 2.2f;
        public static float AdsSensitivityMultiplier = 0.68f;
        public static bool InvertY = false;
        public static float FieldOfView = 68f;
        public static bool RightShoulder = true;
        public static float MasterVolume = 0.85f;
        public static int TargetFps = 144; // 0 = Unlimited
        public static bool VSync = false;
        public static int QualityIndex = 2; // 0=Low, 1=Medium, 2=High

        private static bool _loaded;

        public static void LoadAndApply(ThirdPersonCamera cam)
        {
            if (!_loaded)
            {
                MouseSensitivity = PlayerPrefs.GetFloat("Settings_Sens", 2.2f);
                AdsSensitivityMultiplier = PlayerPrefs.GetFloat("Settings_AdsSens", 0.68f);
                InvertY = PlayerPrefs.GetInt("Settings_InvertY", 0) == 1;
                FieldOfView = PlayerPrefs.GetFloat("Settings_FOV", 68f);
                RightShoulder = PlayerPrefs.GetInt("Settings_RightShoulder", 1) == 1;
                MasterVolume = PlayerPrefs.GetFloat("Settings_Volume", 0.85f);
                TargetFps = PlayerPrefs.GetInt("Settings_TargetFps", 144);
                VSync = PlayerPrefs.GetInt("Settings_VSync", 0) == 1;
                QualityIndex = PlayerPrefs.GetInt("Settings_Quality", Mathf.Min(2, QualitySettings.names.Length - 1));
                _loaded = true;
            }
            Apply(cam);
        }

        public static void Apply(ThirdPersonCamera cam)
        {
            AudioListener.volume = Mathf.Clamp01(MasterVolume);
            QualitySettings.vSyncCount = VSync ? 1 : 0;
            Application.targetFrameRate = VSync ? -1 : (TargetFps <= 0 ? -1 : TargetFps);

            if (QualitySettings.names.Length > 0)
            {
                int q = Mathf.Clamp(QualityIndex, 0, QualitySettings.names.Length - 1);
                if (QualitySettings.GetQualityLevel() != q)
                    QualitySettings.SetQualityLevel(q, true);
            }

            if (cam != null)
            {
                cam.MouseSensitivity = MouseSensitivity;
                cam.AdsSensitivityMultiplier = AdsSensitivityMultiplier;
                cam.InvertY = InvertY;
                cam.DefaultFov = FieldOfView;
                cam.SetShoulderRight(RightShoulder);
            }
        }

        public static void Save(ThirdPersonCamera cam)
        {
            Apply(cam);
            PlayerPrefs.SetFloat("Settings_Sens", MouseSensitivity);
            PlayerPrefs.SetFloat("Settings_AdsSens", AdsSensitivityMultiplier);
            PlayerPrefs.SetInt("Settings_InvertY", InvertY ? 1 : 0);
            PlayerPrefs.SetFloat("Settings_FOV", FieldOfView);
            PlayerPrefs.SetInt("Settings_RightShoulder", RightShoulder ? 1 : 0);
            PlayerPrefs.SetFloat("Settings_Volume", MasterVolume);
            PlayerPrefs.SetInt("Settings_TargetFps", TargetFps);
            PlayerPrefs.SetInt("Settings_VSync", VSync ? 1 : 0);
            PlayerPrefs.SetInt("Settings_Quality", QualityIndex);
            PlayerPrefs.Save();
        }

        public static void ResetToDefaults(ThirdPersonCamera cam)
        {
            MouseSensitivity = 2.2f;
            AdsSensitivityMultiplier = 0.68f;
            InvertY = false;
            FieldOfView = 68f;
            RightShoulder = true;
            MasterVolume = 0.85f;
            TargetFps = 144;
            VSync = false;
            QualityIndex = Mathf.Min(2, Mathf.Max(0, QualitySettings.names.Length - 1));
            Save(cam);
        }
    }
}
