using System.Collections.Generic;
using UnityEngine;

namespace ModArena.Core
{
    /// <summary>
    /// Synthesizes crisp procedural sound effects at runtime so weapons, hitmarkers,
    /// explosions, footsteps, dashes, and skills have punchy audio with zero external files.
    /// </summary>
    public class ProceduralAudio : MonoBehaviour
    {
        public static ProceduralAudio Instance { get; private set; }

        private AudioSource _uiSource;
        private readonly Dictionary<string, AudioClip> _clips = new Dictionary<string, AudioClip>();

        private void Awake()
        {
            if (Instance != null && Instance != this)
            {
                Destroy(gameObject);
                return;
            }
            Instance = this;
            _uiSource = gameObject.AddComponent<AudioSource>();
            _uiSource.spatialBlend = 0f;
            _uiSource.playOnAwake = false;

            BuildSoundBank();
        }

        private void BuildSoundBank()
        {
            _clips["rifle"] = CreateGunClip("rifle", 0.14f, 420f, 95f, 0.75f, 18f);
            _clips["shotgun"] = CreateGunClip("shotgun", 0.28f, 190f, 45f, 0.95f, 9f);
            _clips["smg"] = CreateGunClip("smg", 0.09f, 580f, 140f, 0.60f, 26f);
            _clips["sniper"] = CreateGunClip("sniper", 0.34f, 760f, 65f, 0.85f, 8f);
            _clips["launcher"] = CreateGunClip("launcher", 0.32f, 240f, 55f, 0.65f, 7f);
            _clips["explosion"] = CreateExplosionClip(0.55f);
            _clips["hit"] = CreateToneClip("hit", 0.055f, 1350f, 950f, 0.45f);
            _clips["headshot"] = CreateDoubleDingClip("headshot", 0.14f, 1650f, 2250f);
            _clips["reload"] = CreateDoubleDingClip("reload", 0.16f, 520f, 780f);
            _clips["dash"] = CreateSweepClip("dash", 0.20f, 280f, 880f, 0.55f);
            _clips["jumppad"] = CreateSweepClip("jumppad", 0.28f, 220f, 1120f, 0.5f);
            _clips["grapple"] = CreateSweepClip("grapple", 0.18f, 620f, 1480f, 0.4f);
            _clips["wave"] = CreateDoubleDingClip("wave", 0.35f, 440f, 660f);
        }

        public static void Play2D(string key, float volume = 0.6f, float pitch = 1.0f)
        {
            if (Instance == null || !Instance._clips.TryGetValue(key, out var clip)) return;
            Instance._uiSource.pitch = pitch;
            Instance._uiSource.PlayOneShot(clip, volume);
        }

        public static void Play3D(string key, Vector3 pos, float volume = 0.75f, float pitchJitter = 0.06f)
        {
            if (Instance == null || !Instance._clips.TryGetValue(key, out var clip)) return;
            var go = new GameObject("OneShotAudio");
            go.transform.position = pos;
            var src = go.AddComponent<AudioSource>();
            src.clip = clip;
            src.spatialBlend = 0.7f;
            src.minDistance = 4f;
            src.maxDistance = 85f;
            src.volume = volume;
            src.pitch = 1.0f + Random.Range(-pitchJitter, pitchJitter);
            src.Play();
            Destroy(go, clip.length + 0.1f);
        }

        private static AudioClip CreateGunClip(string name, float duration, float startFreq, float endFreq, float noiseMix, float decay)
        {
            int rate = 44100;
            int samples = Mathf.CeilToInt(rate * duration);
            float[] data = new float[samples];
            System.Random rng = new System.Random(name.GetHashCode());

            float phase = 0f;
            for (int i = 0; i < samples; i++)
            {
                float t = (float)i / samples;
                float env = Mathf.Exp(-t * decay);
                float freq = Mathf.Lerp(startFreq, endFreq, Mathf.Pow(t, 0.45f));
                phase += (2f * Mathf.PI * freq) / rate;
                float tone = Mathf.Sin(phase) + 0.35f * Mathf.Sin(phase * 2f);
                float noise = (float)(rng.NextDouble() * 2.0 - 1.0);
                data[i] = Mathf.Clamp((tone * (1f - noiseMix) + noise * noiseMix) * env, -1f, 1f);
            }

            var clip = AudioClip.Create(name, samples, 1, rate, false);
            clip.SetData(data, 0);
            return clip;
        }

        private static AudioClip CreateExplosionClip(float duration)
        {
            int rate = 44100;
            int samples = Mathf.CeilToInt(rate * duration);
            float[] data = new float[samples];
            System.Random rng = new System.Random(99123);
            float lowPass = 0f;
            float phase = 0f;

            for (int i = 0; i < samples; i++)
            {
                float t = (float)i / samples;
                float env = Mathf.Exp(-t * 5.2f);
                float rawNoise = (float)(rng.NextDouble() * 2.0 - 1.0);
                lowPass = Mathf.Lerp(lowPass, rawNoise, 0.12f);
                phase += (2f * Mathf.PI * Mathf.Lerp(110f, 32f, t)) / rate;
                float sub = Mathf.Sin(phase) * 0.7f;
                data[i] = Mathf.Clamp((lowPass * 1.4f + sub) * env, -1f, 1f);
            }

            var clip = AudioClip.Create("explosion", samples, 1, rate, false);
            clip.SetData(data, 0);
            return clip;
        }

        private static AudioClip CreateToneClip(string name, float duration, float f0, float f1, float amp)
        {
            int rate = 44100;
            int samples = Mathf.CeilToInt(rate * duration);
            float[] data = new float[samples];
            float phase = 0f;

            for (int i = 0; i < samples; i++)
            {
                float t = (float)i / samples;
                float env = 1f - t;
                float f = Mathf.Lerp(f0, f1, t);
                phase += (2f * Mathf.PI * f) / rate;
                data[i] = Mathf.Sin(phase) * env * amp;
            }

            var clip = AudioClip.Create(name, samples, 1, rate, false);
            clip.SetData(data, 0);
            return clip;
        }

        private static AudioClip CreateDoubleDingClip(string name, float duration, float fFirst, float fSecond)
        {
            int rate = 44100;
            int samples = Mathf.CeilToInt(rate * duration);
            float[] data = new float[samples];
            float phase = 0f;

            for (int i = 0; i < samples; i++)
            {
                float t = (float)i / samples;
                float f = t < 0.45f ? fFirst : fSecond;
                float localT = t < 0.45f ? (t / 0.45f) : ((t - 0.45f) / 0.55f);
                float env = Mathf.Exp(-localT * 4.5f);
                phase += (2f * Mathf.PI * f) / rate;
                data[i] = Mathf.Sin(phase) * env * 0.55f;
            }

            var clip = AudioClip.Create(name, samples, 1, rate, false);
            clip.SetData(data, 0);
            return clip;
        }

        private static AudioClip CreateSweepClip(string name, float duration, float fStart, float fEnd, float noiseAmt)
        {
            int rate = 44100;
            int samples = Mathf.CeilToInt(rate * duration);
            float[] data = new float[samples];
            System.Random rng = new System.Random(name.GetHashCode() ^ 777);
            float phase = 0f;

            for (int i = 0; i < samples; i++)
            {
                float t = (float)i / samples;
                float env = Mathf.Sin(t * Mathf.PI);
                float f = Mathf.Lerp(fStart, fEnd, t);
                phase += (2f * Mathf.PI * f) / rate;
                float noise = (float)(rng.NextDouble() * 2.0 - 1.0);
                data[i] = (Mathf.Sin(phase) * (1f - noiseAmt) + noise * noiseAmt) * env * 0.5f;
            }

            var clip = AudioClip.Create(name, samples, 1, rate, false);
            clip.SetData(data, 0);
            return clip;
        }
    }
}
