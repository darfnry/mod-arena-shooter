#pragma once

// Radar renderer shared by the in-game overlay and the menu's live preview.

#include "Shared.h"
#include "UiKit.h"

#include <cmath>
#include <cwchar>
#include <vector>

namespace quartz {

struct RadarStyle {
    float range = 80.0f;   // meters to the rim
    float alpha = 0.85f;   // 0..1 overall opacity
    bool bots = true;
    bool dummies = true;
    bool props = false;
    float fovDeg = 90.0f;  // horizontal field of view for the view cone
    float time = 0.0f;     // seconds, drives the sweep
};

inline void drawRadar(Gdiplus::Graphics& g, float cx, float cy, float r, const Palette& p,
                      const std::vector<RadarBlip>& blips, const RadarStyle& st, const Gdiplus::Font* font) {
    using namespace quartz::ui;
    const float A = clamp01(st.alpha);

    Gdiplus::SolidBrush disc(col(p.bg, 222.0f * A));
    g.FillEllipse(&disc, cx - r, cy - r, r * 2.0f, r * 2.0f);

    // View cone
    const float hf = (std::max)(30.0f, (std::min)(150.0f, st.fovDeg));
    Gdiplus::SolidBrush cone(col(p.accent, 30.0f * A));
    g.FillPie(&cone, cx - r, cy - r, r * 2.0f, r * 2.0f, -90.0f - hf * 0.5f, hf);

    // Sweep with a fading trail
    const float ang = std::fmod(st.time * 80.0f, 360.0f);
    for (int i = 0; i < 6; ++i) {
        Gdiplus::SolidBrush tb(col(p.accent, (6.0f - static_cast<float>(i)) * 5.0f * A));
        g.FillPie(&tb, cx - r, cy - r, r * 2.0f, r * 2.0f, ang - static_cast<float>(i + 1) * 6.0f, 6.0f);
    }
    {
        const float rad = ang * kPi / 180.0f;
        Gdiplus::Pen sp(col(p.accent, 150.0f * A), 1.2f);
        g.DrawLine(&sp, cx, cy, cx + std::cos(rad) * r, cy + std::sin(rad) * r);
    }

    // Rings & crosshair
    Gdiplus::Pen inner(col(p.borderHi, 110.0f * A), 1.0f);
    for (int k = 1; k <= 2; ++k) {
        const float rr = r * static_cast<float>(k) / 3.0f;
        g.DrawEllipse(&inner, cx - rr, cy - rr, rr * 2.0f, rr * 2.0f);
    }
    g.DrawLine(&inner, cx - r, cy, cx + r, cy);
    g.DrawLine(&inner, cx, cy - r, cx, cy + r);
    Gdiplus::Pen rim(col(p.borderHi, 255.0f * A), 1.2f);
    g.DrawEllipse(&rim, cx - r, cy - r, r * 2.0f, r * 2.0f);

    // Blips
    const float range = (std::max)(1.0f, st.range);
    for (const RadarBlip& b : blips) {
        if (b.type == 0 && !st.bots) continue;
        if (b.type == 1 && !st.dummies) continue;
        if (b.type == 2 && !st.props) continue;
        float rx = b.right / range;
        float fy = b.forward / range;
        const float d = std::sqrt(rx * rx + fy * fy);
        float edgeFade = 1.0f;
        if (d > 1.0f) {
            rx /= d;
            fy /= d;
            edgeFade = 0.45f;
        }
        const float px = cx + rx * (r - 4.0f);
        const float py = cy - fy * (r - 4.0f);
        float blipAng = std::atan2(py - cy, px - cx) * 180.0f / kPi;
        if (blipAng < 0.0f) blipAng += 360.0f;
        float delta = std::fmod(ang - blipAng + 360.0f, 360.0f);
        const float ping = delta < 70.0f ? 1.0f - delta / 70.0f : 0.0f;

        const RGBf c = b.type == 0 ? p.hostile : (b.type == 1 ? p.dummy : p.prop);
        const float dr = 2.8f + ping * 1.4f;
        if (ping > 0.01f) {
            Gdiplus::Pen halo(col(c, 140.0f * ping * A * edgeFade), 1.0f);
            const float hr = dr + 2.0f + (1.0f - ping) * 5.0f;
            g.DrawEllipse(&halo, px - hr, py - hr, hr * 2.0f, hr * 2.0f);
        }
        Gdiplus::SolidBrush ob(col(p.bg, 230.0f * A));
        g.FillEllipse(&ob, px - dr - 1.2f, py - dr - 1.2f, (dr + 1.2f) * 2.0f, (dr + 1.2f) * 2.0f);
        Gdiplus::SolidBrush db(col(c, (170.0f + 85.0f * ping) * A * edgeFade));
        g.FillEllipse(&db, px - dr, py - dr, dr * 2.0f, dr * 2.0f);
    }

    // Player marker
    {
        Gdiplus::PointF tri[3] = {{cx, cy - 6.0f}, {cx + 4.5f, cy + 4.5f}, {cx - 4.5f, cy + 4.5f}};
        Gdiplus::SolidBrush pb(col(p.text, 240.0f * A));
        g.FillPolygon(&pb, tri, 3);
    }

    if (font) {
        wchar_t rt[24];
        std::swprintf(rt, 24, L"%.0f m", st.range);
        text(g, rt, font, col(p.muted, 220.0f * A), RectF(cx - 40.0f, cy + r - 18.0f, 80.0f, 14.0f), kCenter, kCenter);
    }
}

} // namespace quartz
