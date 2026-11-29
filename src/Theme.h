#pragma once

// Quartz theme system.
// A theme is an appearance (light = white surfaces + obsidian ink, the default; or dark =
// near-black surfaces) plus one "accent". The Mono accent follows the appearance: black ink
// on white, white on black. Surfaces only get a whisper of the accent, and switches blend.

#include <windows.h>
#include <gdiplus.h>

namespace quartz {

struct RGBf {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

inline constexpr RGBf rgb(int r, int g, int b) {
    return {static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)};
}

inline RGBf mix(const RGBf& a, const RGBf& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

inline BYTE clampByte(float v) {
    return static_cast<BYTE>(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v + 0.5f));
}

inline Gdiplus::Color col(const RGBf& c, float alpha = 255.0f) {
    return Gdiplus::Color(clampByte(alpha), clampByte(c.r), clampByte(c.g), clampByte(c.b));
}

inline const RGBf kWhite = rgb(255, 255, 255);
inline const RGBf kBlack = rgb(0, 0, 0);

struct ThemeDef {
    const wchar_t* name;
    RGBf accent;   // the crystal tone: selection, fills, active states
    RGBf hostile;  // live enemy bots
    RGBf dummy;    // training dummies
    bool mono;     // accent follows the appearance (ink on light, white on dark)
};

inline const ThemeDef kThemes[] = {
    {L"Mono",         rgb(17, 18, 23),    rgb(255, 64, 80),  rgb(64, 170, 255),  true},
    {L"Rose Quartz",  rgb(232, 70, 108),  rgb(255, 72, 88),  rgb(96, 196, 255),  false},
    {L"Garnet",       rgb(222, 44, 56),   rgb(255, 70, 70),  rgb(90, 170, 255),  false},
    {L"Amethyst",     rgb(140, 96, 248),  rgb(255, 76, 104), rgb(90, 200, 255),  false},
    {L"Clear Quartz", rgb(84, 186, 240),  rgb(255, 80, 96),  rgb(120, 236, 190), false},
    {L"Citrine",      rgb(234, 174, 44),  rgb(255, 78, 84),  rgb(96, 190, 255),  false},
    {L"Aventurine",   rgb(52, 196, 126),  rgb(255, 82, 96),  rgb(255, 204, 90),  false},
};
constexpr int kThemeCount = static_cast<int>(sizeof(kThemes) / sizeof(kThemes[0]));

// Accent as actually drawn for an appearance (Mono flips between ink and white).
inline RGBf themeAccent(const ThemeDef& t, bool light) {
    if (!t.mono) return t.accent;
    return light ? t.accent : rgb(240, 240, 244);
}

inline float luminance(const RGBf& c) {
    return (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) / 255.0f;
}

struct Palette {
    RGBf accent, accentHi, onAccent, hostile, dummy, prop;
    RGBf bg, sidebar, sidebarLow, card, cardHi, field, border, borderHi, text, muted, dim, good, warn, danger;
    RGBf dangerText, knobOff;
};

inline bool isLight(const Palette& p) { return p.bg.r > 128.0f; }

inline Palette buildPalette(const ThemeDef& t, bool light = true) {
    Palette p{};
    const RGBf a = themeAccent(t, light);
    p.accent   = a;
    p.onAccent = luminance(a) > 0.62f ? rgb(17, 18, 23) : kWhite;
    p.hostile  = t.hostile;
    p.dummy    = t.dummy;
    p.prop     = rgb(255, 176, 60);
    if (light) {
        p.accentHi   = mix(a, kBlack, 0.22f);
        p.bg         = mix(rgb(247, 248, 250), a, 0.010f);
        p.sidebar    = mix(rgb(241, 242, 246), a, 0.012f);
        p.sidebarLow = mix(rgb(241, 242, 246), a, 0.045f);
        p.card       = rgb(255, 255, 255);
        p.cardHi     = mix(rgb(238, 240, 245), a, 0.020f);
        p.field      = rgb(245, 246, 249);
        p.border     = rgb(225, 228, 236);
        p.borderHi   = rgb(202, 207, 219);
        p.text       = rgb(17, 18, 23);
        p.muted      = rgb(92, 97, 110);
        p.dim        = rgb(138, 144, 158);
        p.good       = rgb(22, 163, 74);
        p.warn       = rgb(217, 119, 6);
        p.danger     = rgb(225, 45, 68);
        p.dangerText = rgb(190, 30, 50);
        p.knobOff    = kWhite;
    } else {
        p.accentHi   = mix(a, kWhite, 0.28f);
        p.bg         = mix(rgb(10, 10, 12),  a, 0.012f);
        p.sidebar    = mix(rgb(15, 14, 17),  a, 0.020f);
        p.sidebarLow = mix(rgb(15, 14, 17),  a, 0.085f);
        p.card       = mix(rgb(18, 18, 21),  a, 0.012f);
        p.cardHi     = mix(rgb(25, 25, 29),  a, 0.025f);
        p.field      = rgb(13, 13, 16);
        p.border     = rgb(36, 36, 42);
        p.borderHi   = rgb(54, 54, 62);
        p.text       = rgb(236, 236, 240);
        p.muted      = rgb(148, 148, 158);
        p.dim        = rgb(92, 92, 102);
        p.good       = rgb(70, 214, 130);
        p.warn       = rgb(240, 186, 70);
        p.danger     = rgb(236, 72, 84);
        p.dangerText = rgb(255, 205, 210);
        p.knobOff    = rgb(200, 200, 208);
    }
    return p;
}

// Field-wise blend used for animated theme switching.
inline Palette lerpPalette(const Palette& a, const Palette& b, float t) {
    Palette o{};
    const RGBf* pa = &a.accent;
    const RGBf* pb = &b.accent;
    RGBf* po = &o.accent;
    constexpr int kCount = static_cast<int>(sizeof(Palette) / sizeof(RGBf));
    for (int i = 0; i < kCount; ++i) po[i] = mix(pa[i], pb[i], t);
    return o;
}

inline bool paletteClose(const Palette& a, const Palette& b) {
    auto d2 = [](const RGBf& x, const RGBf& y) {
        return (x.r - y.r) * (x.r - y.r) + (x.g - y.g) * (x.g - y.g) + (x.b - y.b) * (x.b - y.b);
    };
    return d2(a.accent, b.accent) + d2(a.bg, b.bg) + d2(a.text, b.text) < 0.25f;
}

// ESP marks are drawn over the game, so their outlines stay dark whatever the menu looks like.
inline const RGBf kEspShadow = rgb(5, 5, 7);
inline const RGBf kEspInk = rgb(236, 236, 240);

} // namespace quartz
