#pragma once

#include "MathUtils.h"
#include "MonoHelper.h"
#include "Shared.h"
#include "Theme.h"

#include <windows.h>
#include <gdiplus.h>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class ControlPanel;

// Owns the transparent click-through ESP window (drawn on the calling/main thread) and the
// Quartz menu, which runs on its own UI thread so it never stalls memory reads or drawing.
class OverlayWindow {
public:
    OverlayWindow();
    ~OverlayWindow();

    OverlayWindow(const OverlayWindow&) = delete;
    OverlayWindow& operator=(const OverlayWindow&) = delete;

    bool create();
    void destroy();

    // Syncs overlay bounds and visibility with the live Unity client rect and foreground focus.
    void syncToGameWindow(DWORD targetPid);

    // Pumps this thread's messages and polls the (rebindable) global hotkeys. Returns false on quit.
    bool pollEvents();

    // Renders the per-pixel-alpha ESP overlay and publishes telemetry for the menu.
    void render(
        bool connected,
        DWORD pid,
        float fps,
        const CameraData& cam,
        const std::vector<EntityData>& entities);

    bool isVisible() const { return cfg_.overlayEnabled; }
    bool isActivelyRendering() const { return overlayCurrentlyShown_ && cfg_.overlayEnabled; }
    EntityFilterMode filterMode() const { return cfg_.filter; }

private:
    struct EntityAnim {
        ULONGLONG firstSeen = 0;
        ULONGLONG lastSeen = 0;
        float shownHp = 0.0f;
        float ghostHp = 0.0f;
        float phase = 0.0f;
    };

    struct ProjectedPart {
        Gdiplus::PointF corners[8];
        int valid = 0;
        float minX = 0, maxX = 0, minY = 0, maxY = 0;
    };

    static LRESULT CALLBACK OverlayWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static HWND findUnityWindowForPid(DWORD targetPid);

    bool on(quartz::ToggleId id) const { return cfg_.toggles[id]; }
    float slider(quartz::SliderId id) const { return cfg_.sliders[id]; }
    void pullSettings();
    void mutateSettings(void (*fn)(quartz::Settings&));
    void createEspFonts(float scale);
    void destroyFonts();

    void ensureBackBuffer(int width, int height);
    void releaseBackBuffer();
    void handleHotkeys();
    bool passesFilter(const EntityData& ent) const;
    // Settings-driven aim assist: while an aim key is held and the game is focused, nudges the
    // mouse toward the chosen hitbox of the nearest target inside the (degrees) FOV.
    void runAimAssist(const CameraData& cam, const std::vector<EntityData>& entities);
    void setOverlayVisible(bool show);
    void drawHudBadge(Gdiplus::Graphics& g, float fps, int bots, int dummies, int props);
    void drawEntity(Gdiplus::Graphics& g, const EntityData& ent, ULONGLONG now);
    bool projectPart(const BodyPartBox& part, ProjectedPart& out) const;
    float cachedTextWidth(Gdiplus::Graphics& g, const std::wstring& s, const Gdiplus::Font* f, int fontKey);

    quartz::SharedState shared_;
    std::unique_ptr<ControlPanel> panel_;
    quartz::Settings cfg_{};           // this thread's copy of the settings
    unsigned cfgVersion_ = 0;

    // ---- Overlay window ----
    HWND overlayHwnd_ = nullptr;
    HWND cachedGameHwnd_ = nullptr;
    int width_ = 1920;
    int height_ = 1080;
    int posX_ = 0;
    int posY_ = 0;
    bool overlayCurrentlyShown_ = false;
    bool gameOrUiForeground_ = false;
    bool gameFocused_ = false;
    int focusState_ = 0;

    HDC memDc_ = nullptr;
    HBITMAP dibBmp_ = nullptr;
    HBITMAP oldBmp_ = nullptr;
    void* dibBits_ = nullptr;
    int bufWidth_ = 0;
    int bufHeight_ = 0;

    // ---- Theme & clock ----
    quartz::Palette pal_{};
    quartz::Palette palTarget_{};
    int palTheme_ = -1;
    int palLight_ = -1;
    ULONGLONG startTick_ = 0;
    ULONGLONG lastFrameTick_ = 0;
    float time_ = 0.0f;
    float frameDt_ = 0.016f;
    LARGE_INTEGER qpcFreq_{};
    LARGE_INTEGER lastOverlayPaint_{};

    // ---- Telemetry ----
    CameraData lastCam_{};
    float fpsHistory_[quartz::kFpsHistory]{};
    int fpsHead_ = 0;
    int fpsCount_ = 0;
    ULONGLONG lastFpsSample_ = 0;
    std::unordered_map<uintptr_t, EntityAnim> entityAnims_;
    std::unordered_map<std::wstring, float> textWidthCache_;
    std::vector<quartz::RadarBlip> blips_;

    // ---- GDI+ ----
    ULONG_PTR gdipToken_ = 0;
    float espFontScale_ = 0.0f;
    std::unique_ptr<Gdiplus::Font> fEspName_;
    std::unique_ptr<Gdiplus::Font> fEspInfo_;
    std::unique_ptr<Gdiplus::Font> fHud_;
    std::unique_ptr<Gdiplus::Font> fHudBold_;
    std::unique_ptr<Gdiplus::Font> fRadar_;

    // ---- Hotkey edge tracking ----
    bool prevKey_[quartz::KbCount]{};

    // ---- Aim assist ----
    struct AimTrack { math::Vec3 pos{}; math::Vec3 vel{}; ULONGLONG tick = 0; uint64_t seq = 0; };
    std::unordered_map<uintptr_t, AimTrack> aimTrack_; // per-entity smoothed world velocity
    LARGE_INTEGER lastAimQpc_{};
    uint64_t aimTickId_ = 0;    // counts aim corrections (consecutive-frame velocity)
    uintptr_t aimLockAddr_ = 0; // locked target for stickiness / hysteresis
    double aimAccX_ = 0.0;      // sub-pixel movement carry for precise centering
    double aimAccY_ = 0.0;
    bool aimHaveCam_ = false;    // seen a previous camera signature
    float aimLastCamSig_ = 0.0f; // cheap camera hash: detects a new game frame
    float aimFfScale_ = 1.0f;    // learned screen-px-to-mouse-count feed-forward scale
};
