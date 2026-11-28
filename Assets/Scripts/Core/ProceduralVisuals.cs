using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace ModArena.Core
{
    /// <summary>
    /// Creates URP-compatible Lit and Unlit materials + procedural grid textures at runtime or editor-time
    /// so every surface, zone, character, weapon, and VFX looks clean and readable.
    /// </summary>
    public static class ProceduralVisuals
    {
        private static readonly Dictionary<string, Material> MaterialCache = new Dictionary<string, Material>();
        private static Texture2D _gridTex;

        public static Shader GetLitShader()
        {
            Shader s = Shader.Find("Universal Render Pipeline/Lit");
            if (s == null) s = Shader.Find("Standard");
            return s;
        }

        public static Shader GetUnlitShader()
        {
            Shader s = Shader.Find("Universal Render Pipeline/Unlit");
            if (s == null) s = Shader.Find("Unlit/Color");
            return s;
        }

        public static Texture2D GetGridTexture()
        {
            if (_gridTex != null) return _gridTex;

            const int size = 256;
            _gridTex = new Texture2D(size, size, TextureFormat.RGBA32, true);
            _gridTex.wrapMode = TextureWrapMode.Repeat;
            _gridTex.filterMode = FilterMode.Trilinear;
            _gridTex.anisoLevel = 8;

            Color bg = new Color(0.82f, 0.84f, 0.88f, 1f);
            Color subLine = new Color(0.70f, 0.73f, 0.78f, 1f);
            Color mainLine = new Color(0.48f, 0.54f, 0.62f, 1f);

            for (int y = 0; y < size; y++)
            {
                for (int x = 0; x < size; x++)
                {
                    bool border = x < 3 || y < 3 || x >= size - 1 || y >= size - 1;
                    bool quarter = (x % 64 == 0) || (y % 64 == 0);
                    Color c = border ? mainLine : (quarter ? subLine : bg);
                    _gridTex.SetPixel(x, y, c);
                }
            }
            _gridTex.Apply(true, false);
            return _gridTex;
        }

        public static Material GetGridMaterial(string key, Color tint, Vector2 tiling, float smoothness = 0.35f, float metallic = 0.08f)
        {
            string fullKey = $"grid_{key}_{tint}_{tiling}";
            if (MaterialCache.TryGetValue(fullKey, out var cached) && cached != null)
                return cached;

            var mat = new Material(GetLitShader());
            mat.name = key;
            var tex = GetGridTexture();
            if (mat.HasProperty("_BaseMap"))
            {
                mat.SetTexture("_BaseMap", tex);
                mat.SetTextureScale("_BaseMap", tiling);
            }
            else
            {
                mat.mainTexture = tex;
                mat.mainTextureScale = tiling;
            }
            SetColor(mat, tint);
            if (mat.HasProperty("_Smoothness")) mat.SetFloat("_Smoothness", smoothness);
            if (mat.HasProperty("_Metallic")) mat.SetFloat("_Metallic", metallic);

            MaterialCache[fullKey] = mat;
            return mat;
        }

        public static Material GetLitMaterial(string key, Color color, float smoothness = 0.45f, float metallic = 0.15f)
        {
            string fullKey = $"lit_{key}_{color}_{smoothness}_{metallic}";
            if (MaterialCache.TryGetValue(fullKey, out var cached) && cached != null)
                return cached;

            var mat = new Material(GetLitShader());
            mat.name = key;
            SetColor(mat, color);
            if (mat.HasProperty("_Smoothness")) mat.SetFloat("_Smoothness", smoothness);
            if (mat.HasProperty("_Metallic")) mat.SetFloat("_Metallic", metallic);

            MaterialCache[fullKey] = mat;
            return mat;
        }

        public static Material GetEmissiveMaterial(string key, Color baseColor, Color emissionColor, float intensity = 2.2f)
        {
            string fullKey = $"em_{key}_{baseColor}_{emissionColor}_{intensity}";
            if (MaterialCache.TryGetValue(fullKey, out var cached) && cached != null)
                return cached;

            var mat = new Material(GetLitShader());
            mat.name = key;
            SetColor(mat, baseColor);
            mat.EnableKeyword("_EMISSION");
            if (mat.HasProperty("_EmissionColor"))
                mat.SetColor("_EmissionColor", emissionColor * intensity);

            MaterialCache[fullKey] = mat;
            return mat;
        }

        public static Material GetUnlitMaterial(string key, Color color)
        {
            string fullKey = $"unlit_{key}_{color}";
            if (MaterialCache.TryGetValue(fullKey, out var cached) && cached != null)
                return cached;

            var mat = new Material(GetUnlitShader());
            mat.name = key;
            SetColor(mat, color);

            MaterialCache[fullKey] = mat;
            return mat;
        }

        public static void SetColor(Material mat, Color color)
        {
            if (mat.HasProperty("_BaseColor")) mat.SetColor("_BaseColor", color);
            if (mat.HasProperty("_Color")) mat.SetColor("_Color", color);
        }

        public static GameObject CreatePrimitiveVisual(PrimitiveType type, string name, Transform parent, Vector3 localPos, Vector3 localScale, Material mat, bool keepCollider = false)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.SetParent(parent, false);
            go.transform.localPosition = localPos;
            go.transform.localScale = localScale;
            var r = go.GetComponent<Renderer>();
            if (r != null && mat != null) r.sharedMaterial = mat;
            if (!keepCollider)
            {
                var col = go.GetComponent<Collider>();
                if (col != null) Object.Destroy(col);
            }
            return go;
        }
    }
}
