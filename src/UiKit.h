#pragma once

// Small GDI+ drawing kit shared by the Quartz menu and the 3D overlay:
// rounded shapes, cheap glows, the quartz crystal mark, and text helpers.

#include "Theme.h"

#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <initializer_list>
#include <memory>
#include <string>

namespace quartz::ui {

using Gdiplus::Color;
using Gdiplus::Graphics;
using Gdiplus::GraphicsPath;
using Gdiplus::PointF;
using Gdiplus::RectF;

constexpr float kPi = 3.14159265358979f;

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float easeOutCubic(float t) { t = clamp01(t); const float u = 1.0f - t; return 1.0f - u * u * u; }
inline float smooth(float t) { t = clamp01(t); return t * t * (3.0f - 2.0f * t); }
inline float frac(float v) { return v - std::floor(v); }

// Exponential approach: frame-rate independent smoothing toward a target.
inline float approach(float cur, float target, float rate, float dt) {
    const float k = 1.0f - std::exp(-rate * dt);
    return cur + (target - cur) * k;
}

inline bool hit(const RectF& r, float x, float y) {
    return x >= r.X && x < r.X + r.Width && y >= r.Y && y < r.Y + r.Height;
}

inline RectF inflate(const RectF& r, float d) {
    return RectF(r.X - d, r.Y - d, r.Width + 2.0f * d, r.Height + 2.0f * d);
}

inline void roundRect(GraphicsPath& p, const RectF& r, float rad) {
    rad = (std::min)(rad, (std::min)(r.Width, r.Height) * 0.5f);
    if (rad <= 0.5f) {
        p.AddRectangle(r);
        return;
    }
    const float d = rad * 2.0f;
    p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

inline void fillRound(Graphics& g, const RectF& r, float rad, const Gdiplus::Brush& b) {
    GraphicsPath p;
    roundRect(p, r, rad);
    g.FillPath(&b, &p);
}

inline void fillRound(Graphics& g, const RectF& r, float rad, const Color& c) {
    Gdiplus::SolidBrush b(c);
    fillRound(g, r, rad, b);
}

inline void strokeRound(Graphics& g, const RectF& r, float rad, const Color& c, float w = 1.0f) {
    GraphicsPath p;
    roundRect(p, r, rad);
    Gdiplus::Pen pen(c, w);
    g.DrawPath(&pen, &p);
}

// Cheap soft glow: a few stacked translucent discs (much faster than a path-gradient brush).
inline void softGlow(Graphics& g, float cx, float cy, float r, const RGBf& c, float alpha) {
    if (alpha <= 1.0f || r <= 0.5f) return;
    constexpr int kSteps = 4;
    for (int i = 0; i < kSteps; ++i) {
        const float rr = r * (1.0f - static_cast<float>(i) / static_cast<float>(kSteps + 1));
        Gdiplus::SolidBrush b(col(c, alpha / static_cast<float>(kSteps + 1)));
        g.FillEllipse(&b, cx - rr, cy - rr, rr * 2.0f, rr * 2.0f);
    }
}

// Two-layer halo around any path.
inline void glowPath(Graphics& g, const GraphicsPath& p, const RGBf& c, float alpha, float radius) {
    if (alpha <= 1.0f || radius <= 0.1f) return;
    for (int i = 2; i >= 1; --i) {
        Gdiplus::Pen pen(col(c, alpha * 0.5f), radius * static_cast<float>(i));
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawPath(&pen, &p);
    }
}

// One hexagonal quartz point. Local space: x in [-0.5, 0.5], y in [0, 1] (apex at y = 0).
inline void drawCrystalPoint(Graphics& g, float cx, float baseY, float w, float h, float angleDeg,
                             const RGBf& accent, float alpha, float lightness) {
    Gdiplus::GraphicsState st = g.Save();
    g.TranslateTransform(cx, baseY);
    g.RotateTransform(angleDeg);
    auto P = [&](float x, float y) { return PointF(x * w, (y - 1.0f) * h); };
    const PointF apex = P(0.0f, 0.0f);
    const PointF sl = P(-0.5f, 0.28f), sr = P(0.5f, 0.28f), sm = P(0.06f, 0.34f);
    const PointF bl = P(-0.5f, 1.0f), br = P(0.5f, 1.0f), bm = P(0.06f, 1.0f);

    const RGBf lit = mix(accent, kWhite, 0.30f + lightness * 0.3f);
    const RGBf mid = mix(accent, kWhite, lightness * 0.15f);
    const RGBf shade = mix(accent, kBlack, 0.30f);
    auto fill = [&](PointF a, PointF b, PointF c, PointF d, const RGBf& cc) {
        PointF q[4] = {a, b, c, d};
        Gdiplus::SolidBrush br2(col(cc, alpha));
        g.FillPolygon(&br2, q, 4);
    };
    fill(sl, sm, bm, bl, mid);      // left face
    fill(sm, sr, br, bm, shade);    // right face
    {
        PointF t1[3] = {apex, sl, sm};
        Gdiplus::SolidBrush b1(col(lit, alpha));
        g.FillPolygon(&b1, t1, 3);
        PointF t2[3] = {apex, sm, sr};
        Gdiplus::SolidBrush b2(col(mix(accent, kWhite, 0.08f), alpha));
        g.FillPolygon(&b2, t2, 3);
    }
    g.Restore(st);
}

// The Quartz mark: a three-point crystal cluster.
inline void drawCrystalMark(Graphics& g, const RectF& box, const RGBf& accent, float alpha) {
    const float s = (std::min)(box.Width, box.Height);
    const float cx = box.X + box.Width * 0.5f;
    const float by = box.Y + box.Height * 0.96f;
    drawCrystalPoint(g, cx - s * 0.20f, by, s * 0.20f, s * 0.58f, -26.0f, accent, alpha, 0.0f);
    drawCrystalPoint(g, cx + s * 0.21f, by, s * 0.19f, s * 0.50f, 24.0f, accent, alpha, 0.0f);
    drawCrystalPoint(g, cx, by, s * 0.27f, s * 0.92f, 0.0f, accent, alpha, 1.0f);
}

enum Align { kNear = 0, kCenter = 1, kFar = 2 };

inline void text(Graphics& g, const wchar_t* s, const Gdiplus::Font* f, const Color& c, const RectF& r,
                 int h = kNear, int v = kCenter, bool trim = false) {
    Gdiplus::StringFormat sf(Gdiplus::StringFormatFlagsNoWrap | (trim ? 0 : Gdiplus::StringFormatFlagsNoClip));
    sf.SetAlignment(static_cast<Gdiplus::StringAlignment>(h));
    sf.SetLineAlignment(static_cast<Gdiplus::StringAlignment>(v));
    if (trim) sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    Gdiplus::SolidBrush b(c);
    g.DrawString(s, -1, f, r, &sf, &b);
}

inline float textWidth(Graphics& g, const wchar_t* s, const Gdiplus::Font* f) {
    Gdiplus::StringFormat sf(Gdiplus::StringFormatFlagsNoWrap);
    RectF out;
    g.MeasureString(s, -1, f, RectF(0.0f, 0.0f, 4000.0f, 400.0f), &sf, &out);
    return out.Width;
}

// Letter-spaced caps for section labels (hair spaces between glyphs).
inline std::wstring spaced(const wchar_t* s) {
    std::wstring out;
    for (const wchar_t* p = s; *p; ++p) {
        out.push_back(*p);
        if (p[1]) {
            out.push_back(L' ');
            if (*p == L' ') out.push_back(L' ');
        }
    }
    return out;
}

inline std::unique_ptr<Gdiplus::Font> makeFont(std::initializer_list<const wchar_t*> families, float px, int style) {
    for (const wchar_t* fam : families) {
        Gdiplus::FontFamily ff(fam);
        if (ff.GetLastStatus() != Gdiplus::Ok) continue;
        int useStyle = style;
        if (!ff.IsStyleAvailable(useStyle)) {
            useStyle = Gdiplus::FontStyleRegular;
            if (!ff.IsStyleAvailable(useStyle)) continue;
        }
        auto f = std::make_unique<Gdiplus::Font>(&ff, px, useStyle, Gdiplus::UnitPixel);
        if (f->GetLastStatus() == Gdiplus::Ok) return f;
    }
    return std::make_unique<Gdiplus::Font>(L"Arial", px, style, Gdiplus::UnitPixel);
}

} // namespace quartz::ui
