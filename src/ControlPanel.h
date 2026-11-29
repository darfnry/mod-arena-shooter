#pragma once

// The Quartz menu: a frameless per-pixel-alpha window that lives on its own UI thread.
// It reads/writes settings and reads telemetry through SharedState, so a slow frame here
// can never stall the overlay, and vice versa.

#include "Shared.h"
#include "Theme.h"

#include <windows.h>
#include <gdiplus.h>
#include <atomic>
#include <memory>
#include <thread>
#include <unordered_map>
#include <vector>

class ControlPanel {
public:
    explicit ControlPanel(quartz::SharedState& shared);
    ~ControlPanel();

    ControlPanel(const ControlPanel&) = delete;
    ControlPanel& operator=(const ControlPanel&) = delete;

    bool start(); // spawns the UI thread and waits for the window
    void stop();  // asks the UI thread to exit and joins it

private:
    enum class Page : int { Visuals = 0, Combat, Targets, Radar, Style, Settings, System, Count };

    enum class Hit : int {
        None = 0,
        WinHide,
        WinClose,
        Nav,
        Power,
        Toggle,
        Radio,
        Slider,
        Theme,
        Keybind,
        KeyClear,
        BoneCycle,
        BtnReset,
        BtnHide,
        BtnQuit,
        Mode
    };

    struct HitRegion {
        Gdiplus::RectF r;
        Hit id;
        int param;
    };

    using G = Gdiplus::Graphics;
    using RectF = Gdiplus::RectF;

    // Thread & window
    void threadMain();
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT msg, WPARAM wParam, LPARAM lParam);
    void frame();
    DWORD nextWaitMs() const;

    // Visibility & focus
    void show();
    void hide(bool returnFocus);
    void onToggleRequest();
    void forceForeground(HWND target);
    void placeOnGame();
    void bringCursorToPanel();

    // State
    void pullShared();
    template <typename F> void mutate(F&& fn, bool save = true);
    float sliderValue01(int slider) const;
    void setSliderFromX(int slider, float x);

    // Input
    void onMouseMove(float x, float y);
    void onLeftDown(float x, float y);
    void onLeftUp();
    void beginListening(int kb);
    void finishListening(int vk);
    void cancelListening();
    const HitRegion* hitTest(float x, float y) const;
    bool logicalFromScreen(POINT pt, float& x, float& y) const;

    // Frame
    void tick(float dt);
    bool isAnimating() const;
    void paint();
    void renderStatic(int pw, int ph);
    void ensureBuffer(int w, int h);
    void releaseBuffer();
    void createFonts();
    void destroyFonts();
    void updateDpi();
    void resizeWindow();
    void makeIcons();

    // Painters
    void addHit(const RectF& r, Hit id, int param = 0);
    float& hov(Hit id, int param);
    float hoverTarget(Hit id, int param) const;
    Gdiplus::Color C(const quartz::RGBf& c, float alpha = 255.0f) const;
    void paintSidebar(G& g);
    void paintHeader(G& g, const wchar_t* title, const wchar_t* subtitle);
    void paintWindowButtons(G& g);
    void card(G& g, const RectF& r, const wchar_t* title, const wchar_t* note = nullptr);
    void checkbox(G& g, const RectF& r, float t, float hover);
    void miniSwitch(G& g, const RectF& r, float t, float hover);
    float checkRow(G& g, float x, float y, float w, const wchar_t* label, int toggle, const wchar_t* key = nullptr);
    float radioRow(G& g, float x, float y, float w, const wchar_t* label, int value);
    float sliderRow(G& g, float x, float y, float w, const wchar_t* label, int slider, const wchar_t* value);
    float keybindRow(G& g, float x, float y, float w, const wchar_t* label, const wchar_t* desc, int kb);
    void button(G& g, const RectF& r, Hit id, const wchar_t* label, int style);
    void icon(G& g, int icon, const RectF& r, const quartz::RGBf& c, float alpha = 255.0f);
    void paintPreview(G& g, const RectF& r);

    void pageVisuals(G& g);
    void pageCombat(G& g);
    void pageTargets(G& g);
    void pageRadar(G& g);
    void pageStyle(G& g);
    void pageSettings(G& g);
    void pageSystem(G& g);

    quartz::SharedState& shared_;
    std::thread thread_;
    HANDLE readyEvent_ = nullptr;
    std::atomic<bool> startOk_{false};
    bool running_ = true;

    HWND hwnd_ = nullptr;
    HICON iconBig_ = nullptr;
    HICON iconSmall_ = nullptr;
    int iconTheme_ = -1;
    float dpi_ = 1.0f;

    // Local copies of shared state
    quartz::Settings cfg_{};
    unsigned cfgVersion_ = 0;
    quartz::Telemetry tel_{};

    // Visibility
    bool wanted_ = true;
    bool mapped_ = false;
    bool userPlaced_ = false;
    float alpha_ = 0.0f;

    // Interaction
    std::vector<HitRegion> hits_;
    Hit hoverId_ = Hit::None;
    int hoverParam_ = 0;
    bool trackingLeave_ = false;
    int dragSlider_ = -1;
    int listening_ = -1;
    int releaseGuardVk_ = 0;
    RectF sliderTrack_[quartz::SlCount]{};
    ULONGLONG lastInputTick_ = 0;

    // Animation
    Page page_ = Page::Visuals;
    float pageAnim_ = 1.0f;
    float navY_ = -1.0f;
    float powerAnim_ = 1.0f;
    float toggleAnim_[quartz::TgCount]{};
    float radioAnim_[3]{};
    float sliderAnim_[quartz::SlCount]{};
    float themeAnim_[quartz::kThemeCount]{};
    std::unordered_map<int, float> hoverAnims_;
    float contentAlpha_ = 1.0f;
    quartz::Palette pal_{};
    quartz::Palette palTarget_{};
    int palTheme_ = -1;
    int palLight_ = -1;
    float modeAnim_ = 1.0f; // 1 = white, 0 = black
    float time_ = 0.0f;
    LARGE_INTEGER qpcFreq_{};
    LARGE_INTEGER qpcStart_{};
    LARGE_INTEGER qpcLast_{};
    double lastPaintMs_ = -1000.0;
    bool dirty_ = true;
    bool unsettled_ = false;

    // Surfaces
    HDC dc_ = nullptr;
    HBITMAP bmp_ = nullptr;
    HBITMAP oldBmp_ = nullptr;
    void* bits_ = nullptr;
    int bufW_ = 0;
    int bufH_ = 0;
    std::unique_ptr<Gdiplus::Bitmap> static_;
    bool staticStale_ = true;

    // Fonts (owned by the UI thread)
    std::unique_ptr<Gdiplus::Font> fTitle_;
    std::unique_ptr<Gdiplus::Font> fWord_;
    std::unique_ptr<Gdiplus::Font> fCaps_;
    std::unique_ptr<Gdiplus::Font> fSub_;
    std::unique_ptr<Gdiplus::Font> fNav_;
    std::unique_ptr<Gdiplus::Font> fLabel_;
    std::unique_ptr<Gdiplus::Font> fBody_;
    std::unique_ptr<Gdiplus::Font> fSmall_;
    std::unique_ptr<Gdiplus::Font> fMono_;
    std::unique_ptr<Gdiplus::Font> fValue_;
    std::unique_ptr<Gdiplus::Font> fStat_;
    std::unique_ptr<Gdiplus::Font> fEspName_;
    std::unique_ptr<Gdiplus::Font> fEspInfo_;
};
