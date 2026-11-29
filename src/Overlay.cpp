// Quartz overlay core: window lifecycle, hotkeys, game-window sync, telemetry publishing
// and the per-pixel-alpha ESP + radar renderer. The menu lives in ControlPanel.cpp and
// runs on its own thread.

#include "Overlay.h"
#include "ControlPanel.h"
#include "Radar.h"
#include "UiKit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

using namespace quartz;
using namespace quartz::ui;

namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

RGBf hpColor(const Palette& p, float frac) {
    if (frac > 0.6f) return mix(p.warn, p.good, clamp01((frac - 0.6f) / 0.4f));
    if (frac > 0.3f) return mix(p.danger, p.warn, clamp01((frac - 0.3f) / 0.3f));
    return p.danger;
}

} // namespace

OverlayWindow::OverlayWindow() = default;

OverlayWindow::~OverlayWindow() {
    destroy();
}

LRESULT CALLBACK OverlayWindow::OverlayWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------------------------

bool OverlayWindow::create() {
    Gdiplus::GdiplusStartupInput gin;
    if (Gdiplus::GdiplusStartup(&gdipToken_, &gin, nullptr) != Gdiplus::Ok) {
        gdipToken_ = 0;
        return false;
    }
    QueryPerformanceFrequency(&qpcFreq_);
    startTick_ = GetTickCount64();
    lastFrameTick_ = startTick_;

    {
        std::lock_guard<std::mutex> lk(shared_.mx);
        loadSettings(shared_.settings);
        cfg_ = shared_.settings;
        cfgVersion_ = shared_.settingsVersion;
    }
    palTheme_ = cfg_.theme;
    palLight_ = cfg_.light ? 1 : 0;
    palTarget_ = buildPalette(kThemes[palTheme_], cfg_.light);
    pal_ = palTarget_;
    createEspFonts(slider(SlTextSize));

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = OverlayWindowProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"QuartzOverlayClass";
    RegisterClassExW(&wc);

    width_ = GetSystemMetrics(SM_CXSCREEN);
    height_ = GetSystemMetrics(SM_CYSCREEN);
    if (width_ <= 0) width_ = 1920;
    if (height_ <= 0) height_ = 1080;

    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    overlayHwnd_ = CreateWindowExW(exStyle, wc.lpszClassName, L"Quartz Overlay", WS_POPUP,
                                   0, 0, width_, height_, nullptr, nullptr, hInst, nullptr);
    if (!overlayHwnd_) return false;
    overlayCurrentlyShown_ = false;

    panel_ = std::make_unique<ControlPanel>(shared_);
    return panel_->start();
}

void OverlayWindow::createEspFonts(float scale) {
    espFontScale_ = scale;
    textWidthCache_.clear();
    fEspName_ = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 12.5f * scale, Gdiplus::FontStyleRegular);
    fEspInfo_ = makeFont({L"Bahnschrift", L"Segoe UI"}, 11.0f * scale, Gdiplus::FontStyleRegular);
    fHud_     = makeFont({L"Bahnschrift", L"Segoe UI"}, 12.0f, Gdiplus::FontStyleRegular);
    fHudBold_ = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 12.5f, Gdiplus::FontStyleRegular);
    fRadar_   = makeFont({L"Bahnschrift", L"Segoe UI"}, 10.0f, Gdiplus::FontStyleRegular);
}

void OverlayWindow::destroyFonts() {
    fEspName_.reset();
    fEspInfo_.reset();
    fHud_.reset();
    fHudBold_.reset();
    fRadar_.reset();
}

void OverlayWindow::destroy() {
    if (panel_) {
        panel_->stop();
        panel_.reset();
    }
    if (gdipToken_) {
        std::lock_guard<std::mutex> lk(shared_.mx);
        saveSettings(shared_.settings);
    }
    releaseBackBuffer();
    if (overlayHwnd_) {
        DestroyWindow(overlayHwnd_);
        overlayHwnd_ = nullptr;
    }
    textWidthCache_.clear();
    destroyFonts();
    if (gdipToken_) {
        Gdiplus::GdiplusShutdown(gdipToken_);
        gdipToken_ = 0;
    }
}

// ---------------------------------------------------------------------------------------------
// Settings sync
// ---------------------------------------------------------------------------------------------

void OverlayWindow::pullSettings() {
    {
        std::lock_guard<std::mutex> lk(shared_.mx);
        if (shared_.settingsVersion != cfgVersion_) {
            cfg_ = shared_.settings;
            cfgVersion_ = shared_.settingsVersion;
        }
    }
    if (cfg_.theme != palTheme_ || (cfg_.light ? 1 : 0) != palLight_) {
        palTheme_ = cfg_.theme;
        palLight_ = cfg_.light ? 1 : 0;
        palTarget_ = buildPalette(kThemes[palTheme_], cfg_.light);
    }
    if (std::fabs(slider(SlTextSize) - espFontScale_) > 0.001f) {
        createEspFonts(slider(SlTextSize));
    }
}

void OverlayWindow::mutateSettings(void (*fn)(Settings&)) {
    std::lock_guard<std::mutex> lk(shared_.mx);
    fn(shared_.settings);
    ++shared_.settingsVersion;
    saveSettings(shared_.settings);
}

// ---------------------------------------------------------------------------------------------
// Game window tracking
// ---------------------------------------------------------------------------------------------

void OverlayWindow::releaseBackBuffer() {
    if (memDc_) {
        if (oldBmp_) {
            SelectObject(memDc_, oldBmp_);
            oldBmp_ = nullptr;
        }
        DeleteDC(memDc_);
        memDc_ = nullptr;
    }
    if (dibBmp_) {
        DeleteObject(dibBmp_);
        dibBmp_ = nullptr;
    }
    dibBits_ = nullptr;
    bufWidth_ = 0;
    bufHeight_ = 0;
}

void OverlayWindow::ensureBackBuffer(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (memDc_ && bufWidth_ == width && bufHeight_ == height) return;
    releaseBackBuffer();

    HDC screenDc = GetDC(nullptr);
    memDc_ = CreateCompatibleDC(screenDc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    dibBmp_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
    if (dibBmp_) {
        oldBmp_ = static_cast<HBITMAP>(SelectObject(memDc_, dibBmp_));
        bufWidth_ = width;
        bufHeight_ = height;
    }
    ReleaseDC(nullptr, screenDc);
}

HWND OverlayWindow::findUnityWindowForPid(DWORD targetPid) {
    struct SearchCtx {
        DWORD pid;
        HWND found;
    } ctx{targetPid, nullptr};

    EnumWindows([](HWND hWnd, LPARAM lParam) -> BOOL {
        auto* c = reinterpret_cast<SearchCtx*>(lParam);
        if (!IsWindowVisible(hWnd)) return TRUE;
        DWORD winPid = 0;
        GetWindowThreadProcessId(hWnd, &winPid);
        if (c->pid != 0 && winPid != c->pid) return TRUE;
        wchar_t cls[64]{};
        GetClassNameW(hWnd, cls, 64);
        if (wcscmp(cls, L"UnityWndClass") == 0) {
            c->found = hWnd;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

void OverlayWindow::setOverlayVisible(bool show) {
    if (!overlayHwnd_) return;
    if (show && !overlayCurrentlyShown_) {
        ShowWindow(overlayHwnd_, SW_SHOWNOACTIVATE);
        SetWindowPos(overlayHwnd_, HWND_TOPMOST, posX_, posY_, width_, height_, SWP_NOACTIVATE);
        overlayCurrentlyShown_ = true;
    } else if (!show && overlayCurrentlyShown_) {
        ShowWindow(overlayHwnd_, SW_HIDE);
        overlayCurrentlyShown_ = false;
    }
}

void OverlayWindow::syncToGameWindow(DWORD targetPid) {
    if (!overlayHwnd_) return;

    HWND gameHwnd = nullptr;
    if (cachedGameHwnd_ && IsWindow(cachedGameHwnd_) && IsWindowVisible(cachedGameHwnd_)) {
        DWORD cachedPid = 0;
        GetWindowThreadProcessId(cachedGameHwnd_, &cachedPid);
        if (targetPid == 0 || cachedPid == targetPid) gameHwnd = cachedGameHwnd_;
    }
    if (!gameHwnd) {
        gameHwnd = targetPid ? findUnityWindowForPid(targetPid) : FindWindowW(L"UnityWndClass", nullptr);
        cachedGameHwnd_ = gameHwnd;
    }
    shared_.gameHwnd.store(gameHwnd);

    const HWND panel = shared_.panelHwnd.load();
    const bool panelUp = panel && shared_.panelWanted.load();
    HWND fg = GetForegroundWindow();
    HWND fgRoot = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    const bool gameFocused = gameHwnd != nullptr && (fg == gameHwnd || fgRoot == gameHwnd);
    const bool uiFocused = panelUp && (fg == panel || fgRoot == panel);
    gameFocused_ = gameFocused;
    gameOrUiForeground_ = gameFocused || uiFocused;
    focusState_ = !gameHwnd ? 1 : (gameOrUiForeground_ ? 2 : 3);

    if (gameHwnd && !IsIconic(gameHwnd)) {
        RECT client{};
        POINT topLeft{0, 0};
        if (GetClientRect(gameHwnd, &client) && ClientToScreen(gameHwnd, &topLeft)) {
            const int cw = client.right - client.left;
            const int ch = client.bottom - client.top;
            if (cw >= 100 && ch >= 100) {
                posX_ = topLeft.x;
                posY_ = topLeft.y;
                width_ = cw;
                height_ = ch;
            }
        }
    }

    const bool hasGameWindow = gameHwnd != nullptr && !IsIconic(gameHwnd);
    const bool focusAllowsOverlay = !on(TgAutoHide) || gameOrUiForeground_;
    const bool shouldShow = cfg_.overlayEnabled && hasGameWindow && focusAllowsOverlay;
    setOverlayVisible(shouldShow);

    // Keep the ESP above the game but always *below* the menu.
    static ULONGLONG lastZ = 0;
    const ULONGLONG now = GetTickCount64();
    if (shouldShow && gameOrUiForeground_ && now - lastZ >= 100) {
        lastZ = now;
        const HWND after = (panelUp && IsWindowVisible(panel)) ? panel : HWND_TOPMOST;
        SetWindowPos(overlayHwnd_, after, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER);
    }
}

// ---------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------

void OverlayWindow::handleHotkeys() {
    int keys[KbCount];
    {
        std::lock_guard<std::mutex> lk(shared_.mx);
        std::memcpy(keys, shared_.settings.keys, sizeof(keys));
    }
    bool fired[KbCount]{};
    for (int i = 0; i < KbCount; ++i) {
        const bool down = keys[i] != 0 && (GetAsyncKeyState(keys[i]) & 0x8000) != 0;
        fired[i] = down && !prevKey_[i];
        prevKey_[i] = down;
    }
    if (shared_.suppressHotkeys.load()) return;

    if (fired[KbMenu] || fired[KbMenuAlt]) {
        if (HWND p = shared_.panelHwnd.load()) PostMessageW(p, WM_QUARTZ_TOGGLE, 0, 0);
    }
    if (fired[KbOverlay])   mutateSettings([](Settings& s) { s.overlayEnabled = !s.overlayEnabled; });
    if (fired[KbSnaplines]) mutateSettings([](Settings& s) { s.toggles[TgSnaplines] = !s.toggles[TgSnaplines]; });
    if (fired[KbFilter])    mutateSettings([](Settings& s) { s.filter = static_cast<EntityFilterMode>((static_cast<int>(s.filter) + 1) % 3); });
    if (fired[KbHpBars])    mutateSettings([](Settings& s) { s.toggles[TgHpBars] = !s.toggles[TgHpBars]; });
    if (fired[KbUnload])    shared_.quit.store(true);
}

bool OverlayWindow::pollEvents() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) shared_.quit.store(true);
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    handleHotkeys();
    pullSettings();
    return !shared_.quit.load();
}

bool OverlayWindow::passesFilter(const EntityData& ent) const {
    if (ent.isPlayer || ent.isDead) return false;
    const float maxD = slider(SlMaxDistance);
    if (maxD < 299.5f && ent.distance > maxD) return false;
    switch (cfg_.filter) {
        case EntityFilterMode::Hostiles: return !ent.isHazardProp;
        case EntityFilterMode::BotsOnly: return !ent.isTrainingDummy && !ent.isHazardProp;
        case EntityFilterMode::All:      return true;
    }
    return !ent.isHazardProp;
}

// ---------------------------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------------------------

float OverlayWindow::cachedTextWidth(Gdiplus::Graphics& g, const std::wstring& s, const Gdiplus::Font* f, int fontKey) {
    std::wstring key;
    key.reserve(s.size() + 2);
    key.push_back(static_cast<wchar_t>(L'0' + fontKey));
    key.push_back(L'|');
    key.append(s);
    auto it = textWidthCache_.find(key);
    if (it != textWidthCache_.end()) return it->second;
    if (textWidthCache_.size() > 2048) textWidthCache_.clear();
    const float w = textWidth(g, s.c_str(), f);
    textWidthCache_.emplace(std::move(key), w);
    return w;
}

void OverlayWindow::render(
    bool connected,
    DWORD pid,
    float fps,
    const CameraData& cam,
    const std::vector<EntityData>& entities) {
    const ULONGLONG nowTick = GetTickCount64();
    frameDt_ = std::clamp(static_cast<float>(nowTick - lastFrameTick_) / 1000.0f, 0.0f, 0.1f);
    lastFrameTick_ = nowTick;
    time_ = static_cast<float>(nowTick - startTick_) / 1000.0f;
    pal_ = lerpPalette(pal_, palTarget_, 1.0f - std::exp(-8.0f * frameDt_));
    lastCam_ = cam;

    std::vector<size_t> renderOrder;
    int bots = 0, dummies = 0, props = 0;
    blips_.clear();

    if (connected) {
        // Radar origin: the player's feet if we can find them, else the camera.
        math::Vec3 origin = cam.position;
        for (const auto& e : entities) {
            if (e.isPlayer) {
                origin = e.footPos;
                break;
            }
        }
        const float yaw = cam.yaw * kPi / 180.0f;
        const float cy = std::cos(yaw), sy = std::sin(yaw);

        renderOrder.reserve(entities.size());
        for (size_t i = 0; i < entities.size(); ++i) {
            const auto& ent = entities[i];
            if (!ent.isPlayer && !ent.isDead) {
                const float dx = ent.footPos.x - origin.x;
                const float dz = ent.footPos.z - origin.z;
                if (dx * dx + dz * dz < 300.0f * 300.0f) {
                    RadarBlip b;
                    b.right = dx * cy - dz * sy;
                    b.forward = dx * sy + dz * cy;
                    b.type = ent.isHazardProp ? 2 : (ent.isTrainingDummy ? 1 : 0);
                    blips_.push_back(b);
                }
            }
            if (!passesFilter(ent)) continue;
            if (ent.isHazardProp) ++props;
            else if (ent.isTrainingDummy) ++dummies;
            else ++bots;
            renderOrder.push_back(i);
        }
        std::sort(renderOrder.begin(), renderOrder.end(), [&](size_t a, size_t b) {
            return entities[a].distance > entities[b].distance;
        });
    }

    if (nowTick - lastFpsSample_ >= 250) {
        lastFpsSample_ = nowTick;
        fpsHistory_[fpsHead_] = fps;
        fpsHead_ = (fpsHead_ + 1) % kFpsHistory;
        fpsCount_ = (std::min)(fpsCount_ + 1, kFpsHistory);
    }

    // Publish telemetry for the menu thread.
    {
        std::lock_guard<std::mutex> lk(shared_.mx);
        Telemetry& t = shared_.telem;
        t.connected = connected;
        t.pid = pid;
        t.fps = fps;
        t.cam = cam;
        t.bots = bots;
        t.dummies = dummies;
        t.props = props;
        t.total = static_cast<int>(entities.size());
        t.viewW = width_;
        t.viewH = height_;
        t.focus = !connected ? 0 : focusState_;
        std::memcpy(t.fpsHistory, fpsHistory_, sizeof(fpsHistory_));
        t.fpsHead = fpsHead_;
        t.fpsCount = fpsCount_;
        t.blips = blips_;
    }

    // Aim assist runs off the same snapshot, whether or not the ESP is being drawn.
    runAimAssist(cam, entities);

    if (!overlayHwnd_ || !overlayCurrentlyShown_) return;

    // Cap compositing at ~165 Hz; memory reads keep running at full speed.
    LARGE_INTEGER qpcNow{};
    QueryPerformanceCounter(&qpcNow);
    if (qpcFreq_.QuadPart > 0 && lastOverlayPaint_.QuadPart != 0) {
        const double ms = static_cast<double>(qpcNow.QuadPart - lastOverlayPaint_.QuadPart) * 1000.0 /
                          static_cast<double>(qpcFreq_.QuadPart);
        if (ms < 6.0) return;
    }
    lastOverlayPaint_ = qpcNow;

    ensureBackBuffer(width_, height_);
    if (!memDc_ || !dibBits_) return;
    std::memset(dibBits_, 0, static_cast<size_t>(bufWidth_) * static_cast<size_t>(bufHeight_) * 4);

    {
        Gdiplus::Bitmap surface(bufWidth_, bufHeight_, bufWidth_ * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(dibBits_));
        Gdiplus::Graphics g(&surface);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetCompositingQuality(Gdiplus::CompositingQualityHighSpeed);

        if (cfg_.overlayEnabled && connected && cam.valid) {
            for (size_t idx : renderOrder) drawEntity(g, entities[idx], nowTick);

            if (on(TgRadar)) {
                const float r = slider(SlRadarSize) * 0.5f;
                RadarStyle st;
                st.range = slider(SlRadarRange);
                st.alpha = slider(SlRadarAlpha);
                st.bots = on(TgRadarBots);
                st.dummies = on(TgRadarDummies);
                st.props = on(TgRadarProps);
                st.fovDeg = cam.fov; // the game reports horizontal FOV
                st.time = time_;
                drawRadar(g, static_cast<float>(width_) - 20.0f - r, 20.0f + r, r, pal_, blips_, st, fRadar_.get());
            }

            // Aim-assist FOV ring, centred on the crosshair.
            if (on(TgAimShowFov) && slider(SlAimFov) > 0.01f) {
                const float fovH = (cam.fov > 1.0f && cam.fov < 179.0f) ? cam.fov : 100.0f;
                const float focal = (static_cast<float>(width_) * 0.5f) / std::tan(fovH * 0.5f * 3.14159265f / 180.0f);
                const float rpx = focal * std::tan(slider(SlAimFov) * 3.14159265f / 180.0f);
                const float ccx = static_cast<float>(width_) * 0.5f;
                const float ccy = static_cast<float>(height_) * 0.5f;
                Gdiplus::SolidBrush fillb(col(pal_.accent, 26.0f));
                g.FillEllipse(&fillb, ccx - rpx, ccy - rpx, rpx * 2.0f, rpx * 2.0f);
                Gdiplus::Pen glow(col(pal_.accent, 70.0f), 4.0f);
                g.DrawEllipse(&glow, ccx - rpx, ccy - rpx, rpx * 2.0f, rpx * 2.0f);
                Gdiplus::Pen ring(col(pal_.accentHi, 240.0f), 2.0f);
                g.DrawEllipse(&ring, ccx - rpx, ccy - rpx, rpx * 2.0f, rpx * 2.0f);
            }
        }
        if (on(TgHud)) drawHudBadge(g, fps, bots, dummies, props);
        g.Flush(Gdiplus::FlushIntentionSync);
    }

    for (auto it = entityAnims_.begin(); it != entityAnims_.end();) {
        if (nowTick - it->second.lastSeen > 1500) it = entityAnims_.erase(it);
        else ++it;
    }

    POINT ptDst{posX_, posY_};
    POINT ptSrc{0, 0};
    SIZE wndSize{width_, height_};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(overlayHwnd_, nullptr, &ptDst, &wndSize, memDc_, &ptSrc, 0, &blend, ULW_ALPHA);
}

// ---------------------------------------------------------------------------------------------
// Aim assist
// ---------------------------------------------------------------------------------------------

void OverlayWindow::runAimAssist(const CameraData& cam, const std::vector<EntityData>& entities) {
    if (!on(TgAimEnable) || !cam.valid || !gameFocused_) {
        aimLockAddr_ = 0;
        aimAccX_ = aimAccY_ = 0.0;
        return;
    }

    const int k1 = cfg_.keys[KbAimHold];
    const int k2 = cfg_.keys[KbAimHold2];
    const bool held = (k1 != 0 && (GetAsyncKeyState(k1) & 0x8000)) ||
                      (k2 != 0 && (GetAsyncKeyState(k2) & 0x8000));
    if (!held) {
        aimLockAddr_ = 0;
        aimAccX_ = aimAccY_ = 0.0;
        return;
    }

    // Correct once per GAME frame, detected by the camera changing. Firing faster than the game
    // redraws would stack several mouse moves onto one stale frame, which makes moving targets
    // overshoot and jitter. A short fallback still corrects if the view is momentarily still.
    const float camSig = cam.yaw + cam.pitch * 0.137f +
                         cam.position.x + cam.position.y * 1.7f + cam.position.z * 2.3f;
    const bool camMoved = !aimHaveCam_ || std::fabs(camSig - aimLastCamSig_) > 1e-4f;
    LARGE_INTEGER nowq{};
    QueryPerformanceCounter(&nowq);
    double dt = 0.0;
    if (qpcFreq_.QuadPart > 0 && lastAimQpc_.QuadPart != 0) {
        dt = static_cast<double>(nowq.QuadPart - lastAimQpc_.QuadPart) / static_cast<double>(qpcFreq_.QuadPart);
        if (!camMoved && dt < 0.010) return; // same frame, not yet at the fallback interval
    }
    lastAimQpc_ = nowq;
    aimHaveCam_ = true;
    aimLastCamSig_ = camSig;
    if (dt <= 0.0 || dt > 0.05) dt = 0.05;
    const float dtf = static_cast<float>(dt);

    const float fovDeg = slider(SlAimFov);
    if (fovDeg <= 0.01f) return; // zero FOV = effectively off
    const float fovH = (cam.fov > 1.0f && cam.fov < 179.0f) ? cam.fov : 100.0f;
    const float focal = (static_cast<float>(width_) * 0.5f) / std::tan(fovH * 0.5f * 3.14159265f / 180.0f);
    const float radiusPx = focal * std::tan(fovDeg * 3.14159265f / 180.0f);

    ++aimTickId_;

    const float cx = static_cast<float>(width_) * 0.5f;
    const float cy = static_cast<float>(height_) * 0.5f;
    const float predictS = slider(SlAimPredict) / 1000.0f;
    const ULONGLONG nowTick = GetTickCount64();

    // Among everyone whose chosen bone falls inside the FOV, aim at the target CLOSEST TO THE
    // PLAYER (smallest world distance). Within one target, the aim point is still the bone nearest
    // the crosshair. Light hysteresis keeps the current target unless another is clearly nearer,
    // so the aim doesn't flip-flop when several are in view.
    const float pickR2 = radiusPx * radiusPx;
    uintptr_t selAddr = 0;
    float selDist = 3.4e38f;
    math::Vec3 selPos{}, selVel{};
    bool haveSel = false;
    bool lockHit = false;
    float lockDist = 0.0f;
    math::Vec3 lockPos{}, lockVel{};

    for (const auto& e : entities) {
        if (e.isPlayer || e.isHazardProp) continue;
        if (on(TgAimIgnoreKnocked) && e.isDead) continue;
        // "Ignore civilians" / "Ignore clan member" never exclude anyone on this range (dummies
        // are valid targets, no friendlies spawn) — see the COMBAT page notes.

        // World velocity: consecutive-tick foot delta over the accurate QPC dt, lightly smoothed.
        math::Vec3 vel{};
        if (e.address != 0) {
            auto it = aimTrack_.find(e.address);
            if (it != aimTrack_.end() && it->second.seq + 1 == aimTickId_) {
                const float ivx = (e.footPos.x - it->second.pos.x) / dtf;
                const float ivy = (e.footPos.y - it->second.pos.y) / dtf;
                const float ivz = (e.footPos.z - it->second.pos.z) / dtf;
                const float a = 0.2f; // heavy smoothing: steady velocity -> steady, jitter-free lead
                vel.x = it->second.vel.x + (ivx - it->second.vel.x) * a;
                vel.y = it->second.vel.y + (ivy - it->second.vel.y) * a;
                vel.z = it->second.vel.z + (ivz - it->second.vel.z) * a;
            } else if (it != aimTrack_.end()) {
                vel = it->second.vel; // non-consecutive sighting: keep last estimate
            }
            aimTrack_[e.address] = {e.footPos, vel, nowTick, aimTickId_};
        }

        // This entity's bone nearest the crosshair (after prediction).
        float eBestD2 = 3.4e38f;
        math::Vec3 eBestPos{};
        bool eHit = false;
        auto eval = [&](const math::Vec3& base) {
            const math::Vec3 p{base.x + vel.x * predictS, base.y + vel.y * predictS, base.z + vel.z * predictS};
            math::Vec2 sc{};
            float clipW = 0.0f;
            if (!math::WorldToScreen(p, cam.viewProj, static_cast<float>(width_), static_cast<float>(height_), sc, clipW) || clipW <= 0.25f) return;
            if (on(TgAimVisibleOnly) &&
                (sc.x < 0.0f || sc.x > static_cast<float>(width_) || sc.y < 0.0f || sc.y > static_cast<float>(height_))) return;
            const float ddx = sc.x - cx;
            const float ddy = sc.y - cy;
            const float d2 = ddx * ddx + ddy * ddy;
            if (d2 < eBestD2) { eBestD2 = d2; eBestPos = p; eHit = true; }
        };

        if (cfg_.aimBone >= 0 && cfg_.aimBone <= 5) {
            eval(e.skeleton.hasBodyParts ? e.skeleton.parts[cfg_.aimBone].center
                                         : (cfg_.aimBone == 0 ? e.headPos : e.footPos));
        } else { // Nearest bone
            if (e.skeleton.hasBodyParts) {
                for (int p = 0; p < PART_COUNT; ++p) eval(e.skeleton.parts[p].center);
            } else {
                eval(e.headPos);
                eval(e.footPos);
            }
        }
        if (!eHit) continue;

        // Inside the FOV -> a candidate. Keep the one closest to the player; also note if this is
        // the currently-locked target so hysteresis can hold it.
        if (eBestD2 <= pickR2) {
            if (e.distance < selDist) {
                selDist = e.distance; selAddr = e.address; selPos = eBestPos; selVel = vel; haveSel = true;
            }
            if (e.address != 0 && e.address == aimLockAddr_) {
                lockHit = true; lockDist = e.distance; lockPos = eBestPos; lockVel = vel;
            }
        }
    }

    if (aimTrack_.size() > 96) {
        for (auto it = aimTrack_.begin(); it != aimTrack_.end();) {
            if (nowTick - it->second.tick > 800) it = aimTrack_.erase(it);
            else ++it;
        }
    }

    // Once locked onto a target, STAY on it while it is still inside the FOV — don't switch just
    // because another drifts slightly nearer. Only acquire a new target (the one closest to the
    // player) when there's no current lock in view. This stops the aim jumping between movers.
    (void)lockDist;
    (void)selDist;
    uintptr_t addr;
    math::Vec3 pos, vel;
    if (lockHit) {
        addr = aimLockAddr_; pos = lockPos; vel = lockVel;
    } else if (haveSel) {
        addr = selAddr; pos = selPos; vel = selVel;
    } else {
        aimLockAddr_ = 0;
        return;
    }

    if (addr != aimLockAddr_) { aimLockAddr_ = addr; aimAccX_ = aimAccY_ = 0.0; }

    // Project the chosen aim point and one frame ahead. ffX/ffY is the target's own on-screen
    // motion this frame (independent of our mouse); adding a scaled amount of it cancels the small
    // residual trail the pure feedback leaves on a mover. Velocity is heavily smoothed upstream, so
    // this term is steady — jittery velocity was what made feed-forward "bug out" before.
    math::Vec2 sc{}, scAhead{};
    float cw = 0.0f, cwA = 0.0f;
    if (!math::WorldToScreen(pos, cam.viewProj, static_cast<float>(width_), static_cast<float>(height_), sc, cw) || cw <= 0.25f) return;
    float ffX = 0.0f, ffY = 0.0f;
    const math::Vec3 ahead{pos.x + vel.x * dtf, pos.y + vel.y * dtf, pos.z + vel.z * dtf};
    if (math::WorldToScreen(ahead, cam.viewProj, static_cast<float>(width_), static_cast<float>(height_), scAhead, cwA) && cwA > 0.25f) {
        ffX = scAhead.x - sc.x;
        ffY = scAhead.y - sc.y;
    }

    const float errX = sc.x - cx;
    const float errY = sc.y - cy;

    // Lock-on: the same stable exponential pull that nails static targets.
    float s = slider(SlAimSmooth);
    if (s < 1.0f) s = 1.0f;
    const float rate = 3400.0f / s;
    float alpha = 1.0f - std::exp(-rate * dtf);
    if (alpha > 0.85f) alpha = 0.85f;

    // Self-calibrating lead. The correct screen-px-to-mouse-count ratio IS the game's sensitivity,
    // which we can't read, so aimFfScale_ learns it with a tiny, bounded step while we sit on a
    // moving target: leftover error pointing the way the target moves means we're a hair behind ->
    // ease the lead up; ahead of it -> ease down. Slow + clamped, so it settles to perfect tracking
    // rather than hunting. (Only the lead's steadiness matters for stability, not its size.)
    const float speed = std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
    const float fMag2 = ffX * ffX + ffY * ffY;
    const float eMag2 = errX * errX + errY * errY;
    if (speed > 0.45f && fMag2 > 4.0f && eMag2 < (radiusPx * 0.35f) * (radiusPx * 0.35f)) {
        float along = (errX * ffX + errY * ffY) / fMag2;
        along = std::clamp(along, -0.35f, 0.35f);
        aimFfScale_ = std::clamp(aimFfScale_ + along * 0.02f, 0.0f, 2.5f);
    }
    const float ffGain = (speed > 0.3f) ? aimFfScale_ : 0.0f;

    float moveX = ffX * ffGain + errX * alpha;
    float moveY = ffY * ffGain + errY * alpha;

    const float kMax = 300.0f;
    moveX = std::clamp(moveX, -kMax, kMax);
    moveY = std::clamp(moveY, -kMax, kMax);

    // Carry the sub-pixel remainder so even a gentle pull lands exactly on centre.
    aimAccX_ += moveX;
    aimAccY_ += moveY;
    const LONG idx = static_cast<LONG>(aimAccX_ >= 0.0 ? std::floor(aimAccX_) : std::ceil(aimAccX_));
    const LONG idy = static_cast<LONG>(aimAccY_ >= 0.0 ? std::floor(aimAccY_) : std::ceil(aimAccY_));
    aimAccX_ -= static_cast<double>(idx);
    aimAccY_ -= static_cast<double>(idy);
    if (idx == 0 && idy == 0) return;

    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = idx;
    in.mi.dy = idy;
    in.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &in, sizeof(INPUT));
}

// ---------------------------------------------------------------------------------------------
// HUD badge
// ---------------------------------------------------------------------------------------------

void OverlayWindow::drawHudBadge(Gdiplus::Graphics& g, float fps, int bots, int dummies, int props) {
    const float x0 = 14.0f;
    const float y0 = 12.0f;
    const float h = 28.0f;

    wchar_t fpsTxt[24], botTxt[12], dumTxt[12], propTxt[12];
    std::swprintf(fpsTxt, 24, L"%.0f fps", fps);
    std::swprintf(botTxt, 12, L"%d", bots);
    std::swprintf(dumTxt, 12, L"%d", dummies);
    std::swprintf(propTxt, 12, L"%d", props);
    const std::wstring key = keyName(cfg_.keys[KbMenu] ? cfg_.keys[KbMenu] : cfg_.keys[KbMenuAlt]);

    const float wWord = cachedTextWidth(g, L"QUARTZ", fHudBold_.get(), 1);
    const float wFps = cachedTextWidth(g, fpsTxt, fHud_.get(), 2);
    const float wBot = cachedTextWidth(g, botTxt, fHud_.get(), 2);
    const float wDum = cachedTextWidth(g, dumTxt, fHud_.get(), 2);
    const float wProp = cachedTextWidth(g, propTxt, fHud_.get(), 2);
    const float wKey = cachedTextWidth(g, key, fHud_.get(), 2);
    const bool showProps = cfg_.filter == EntityFilterMode::All;

    float w = 10.0f + 16.0f + 6.0f + wWord + 12.0f + wFps + 12.0f + (10.0f + wBot) + 8.0f + (10.0f + wDum) + 12.0f + wKey + 14.0f;
    if (showProps) w += 8.0f + 10.0f + wProp;

    const RectF box(x0, y0, w, h);
    fillRound(g, box, 6.0f, col(pal_.bg, 225.0f));
    strokeRound(g, box, 6.0f, col(pal_.border, 255.0f));
    fillRound(g, RectF(x0, y0 + 7.0f, 2.0f, h - 14.0f), 1.0f, col(pal_.accent));

    float x = x0 + 10.0f;
    drawCrystalMark(g, RectF(x, y0 + 5.0f, 16.0f, 17.0f), pal_.accent, 255.0f);
    x += 22.0f;
    text(g, L"QUARTZ", fHudBold_.get(), col(pal_.text), RectF(x, y0, wWord + 4.0f, h));
    x += wWord + 6.0f;

    Gdiplus::Pen sep(col(pal_.border), 1.0f);
    auto divider = [&]() {
        g.DrawLine(&sep, x, y0 + 8.0f, x, y0 + h - 8.0f);
        x += 6.0f;
    };
    divider();
    text(g, fpsTxt, fHud_.get(), col(pal_.muted), RectF(x, y0, wFps + 4.0f, h));
    x += wFps + 6.0f;
    divider();

    auto chip = [&](const RGBf& c, const wchar_t* t, float tw) {
        Gdiplus::SolidBrush dot(col(c));
        g.FillRectangle(&dot, x, y0 + h * 0.5f - 3.0f, 6.0f, 6.0f);
        x += 10.0f;
        text(g, t, fHud_.get(), col(pal_.text), RectF(x, y0, tw + 4.0f, h));
        x += tw + 8.0f;
    };
    chip(pal_.hostile, botTxt, wBot);
    chip(pal_.dummy, dumTxt, wDum);
    if (showProps) chip(pal_.prop, propTxt, wProp);
    x += 4.0f;
    text(g, key.c_str(), fHud_.get(), col(pal_.dim), RectF(x, y0, wKey + 4.0f, h));
}

// ---------------------------------------------------------------------------------------------
// ESP
// ---------------------------------------------------------------------------------------------

bool OverlayWindow::projectPart(const BodyPartBox& part, ProjectedPart& out) const {
    const float w = static_cast<float>(width_);
    const float h = static_cast<float>(height_);
    out.valid = 0;
    out.minX = w * 4.0f; out.maxX = -w * 4.0f;
    out.minY = h * 4.0f; out.maxY = -h * 4.0f;

    for (int ix = 0; ix < 2; ++ix) {
        const float sx = ix ? part.halfExtents.x : -part.halfExtents.x;
        for (int iy = 0; iy < 2; ++iy) {
            const float sy = iy ? part.halfExtents.y : -part.halfExtents.y;
            for (int iz = 0; iz < 2; ++iz) {
                const float sz = iz ? part.halfExtents.z : -part.halfExtents.z;
                const int idx = (ix << 2) | (iy << 1) | iz;
                const math::Vec3 worldPt = part.center + math::QuatRotate(part.rotation, {sx, sy, sz});
                math::Vec2 s{};
                float clipW = 0.0f;
                if (math::WorldToScreen(worldPt, lastCam_.viewProj, w, h, s, clipW) && clipW > 0.25f) {
                    out.corners[idx] = PointF(s.x, s.y);
                    out.minX = (std::min)(out.minX, s.x);
                    out.maxX = (std::max)(out.maxX, s.x);
                    out.minY = (std::min)(out.minY, s.y);
                    out.maxY = (std::max)(out.maxY, s.y);
                    ++out.valid;
                }
            }
        }
    }
    return out.valid == 8;
}

void OverlayWindow::drawEntity(Gdiplus::Graphics& g, const EntityData& ent, ULONGLONG now) {
    const float w = static_cast<float>(width_);
    const float h = static_cast<float>(height_);
    const auto& vp = lastCam_.viewProj;

    float minSx = w * 4.0f, maxSx = -w * 4.0f;
    float minSy = h * 4.0f, maxSy = -h * 4.0f;
    bool anyProjected = false;

    ProjectedPart parts[PART_COUNT];
    bool partOk[PART_COUNT]{};

    if (ent.skeleton.hasBodyParts) {
        for (int i = 0; i < PART_COUNT; ++i) {
            partOk[i] = projectPart(ent.skeleton.parts[i], parts[i]);
            if (parts[i].valid > 0) {
                minSx = (std::min)(minSx, parts[i].minX);
                maxSx = (std::max)(maxSx, parts[i].maxX);
                minSy = (std::min)(minSy, parts[i].minY);
                maxSy = (std::max)(maxSy, parts[i].maxY);
                anyProjected = true;
            }
        }
    } else {
        const float centerX = (ent.footPos.x + ent.headPos.x) * 0.5f;
        const float centerZ = (ent.footPos.z + ent.headPos.z) * 0.5f;
        const float minY = ent.footPos.y;
        const float maxY = (std::max)(ent.headPos.y + 0.22f, ent.footPos.y + (ent.isHazardProp ? 1.35f : 1.72f));
        const float heightWorld = maxY - minY;
        const float radius = ent.isHazardProp ? 0.46f : (heightWorld * 0.24f);
        const float xs[2] = {centerX - radius, centerX + radius};
        const float ys[2] = {minY, maxY};
        const float zs[2] = {centerZ - radius, centerZ + radius};
        int validCorners = 0;
        for (int ix = 0; ix < 2; ++ix) {
            for (int iy = 0; iy < 2; ++iy) {
                for (int iz = 0; iz < 2; ++iz) {
                    math::Vec2 sc{};
                    float clipW = 0.0f;
                    if (math::WorldToScreen({xs[ix], ys[iy], zs[iz]}, vp, w, h, sc, clipW) && clipW > 0.25f) {
                        minSx = (std::min)(minSx, sc.x);
                        maxSx = (std::max)(maxSx, sc.x);
                        minSy = (std::min)(minSy, sc.y);
                        maxSy = (std::max)(maxSy, sc.y);
                        ++validCorners;
                    }
                }
            }
        }
        anyProjected = (validCorners == 8);
    }

    if (!anyProjected) return;
    const float boxW0 = maxSx - minSx;
    const float boxH0 = maxSy - minSy;
    if (boxH0 < 6.0f || boxW0 < 4.0f || boxH0 > h * 1.5f || boxW0 > w * 1.5f) return;
    if (maxSx < 0.0f || minSx > w || maxSy < 0.0f || minSy > h) return;

    // ---- animation state ----
    EntityAnim& an = entityAnims_[ent.address];
    if (an.firstSeen == 0) {
        an.firstSeen = now;
        an.shownHp = ent.health;
        an.ghostHp = ent.health;
        an.phase = static_cast<float>((ent.address >> 4) % 997) / 997.0f * 2.0f * kPi;
    }
    an.lastSeen = now;
    const float appear = easeOutCubic(static_cast<float>(now - an.firstSeen) / 220.0f);
    an.shownHp = approach(an.shownHp, ent.health, 14.0f, frameDt_);
    if (ent.health >= an.ghostHp) an.ghostHp = ent.health;
    else an.ghostHp = approach(an.ghostHp, ent.health, 2.6f, frameDt_);

    float fade = 1.0f;
    if (on(TgDistanceFade)) {
        const float maxD = slider(SlMaxDistance);
        const float range = maxD >= 299.5f ? 180.0f : (std::max)(20.0f, maxD);
        fade = 1.0f - clamp01((ent.distance - range * 0.3f) / (range * 0.7f)) * 0.55f;
    }
    const float A = appear * fade;
    const float glow = slider(SlGlow);
    const float th = slider(SlThickness);

    const RGBf base = ent.isHazardProp ? pal_.prop : (ent.isTrainingDummy ? pal_.dummy : pal_.hostile);
    const float hpFrac = ent.maxHealth > 0.0f ? clamp01(an.shownHp / ent.maxHealth) : 1.0f;
    RGBf main = base;
    if (!ent.isHazardProp && ent.maxHealth > 0.0f && hpFrac < 0.3f) {
        const float pulse = 0.5f + 0.5f * std::sin(time_ * 9.0f + an.phase);
        main = mix(base, kWhite, pulse * 0.35f);
    }
    const RGBf limb = mix(main, kWhite, 0.25f);
    const RGBf shadow = kEspShadow;

    const float cx = (minSx + maxSx) * 0.5f;
    const float L = minSx, R = maxSx, T = minSy, B = maxSy;
    const float boxW = R - L, boxH = B - T;

    // ---- Snapline ----
    if (on(TgSnaplines)) {
        Gdiplus::Pen p(col(main, 150.0f * A), (std::max)(1.0f, th - 0.25f));
        g.DrawLine(&p, w * 0.5f, h - 2.0f, cx, B);
    }

    // ---- Hitbox cages ----
    if (on(TgPartBoxes) && ent.skeleton.hasBodyParts) {
        const bool full3D = ent.distance <= 35.0f;
        static constexpr int kEdges[12][2] = {
            {0, 1}, {1, 5}, {5, 4}, {4, 0}, {2, 3}, {3, 7}, {7, 6}, {6, 2}, {0, 2}, {1, 3}, {4, 6}, {5, 7}};
        for (int i = 0; i < PART_COUNT; ++i) {
            if (!partOk[i]) continue;
            const ProjectedPart& pp = parts[i];
            if (pp.maxX < 0.0f || pp.minX > w || pp.maxY < 0.0f || pp.minY > h) continue;
            const RGBf pc = (i == PART_HEAD) ? pal_.accentHi : (i == PART_TORSO ? main : limb);
            Gdiplus::Pen pen(col(pc, 120.0f * A), 1.0f);
            if (full3D) {
                for (const auto& e : kEdges) g.DrawLine(&pen, pp.corners[e[0]], pp.corners[e[1]]);
            } else {
                g.DrawRectangle(&pen, pp.minX, pp.minY, pp.maxX - pp.minX, pp.maxY - pp.minY);
            }
        }
    }

    // ---- Skeleton ----
    if (on(TgSkeleton) && ent.skeleton.hasBodyParts) {
        const BodySkeleton& sk = ent.skeleton;
        const math::Vec3* bones[][2] = {
            {&sk.headCenter, &sk.neckPos}, {&sk.neckPos, &sk.chestCorePos}, {&sk.chestCorePos, &sk.pelvisPos},
            {&sk.neckPos, &sk.leftShoulder}, {&sk.leftShoulder, &sk.leftElbow}, {&sk.leftElbow, &sk.leftHand},
            {&sk.neckPos, &sk.rightShoulder}, {&sk.rightShoulder, &sk.rightElbow}, {&sk.rightElbow, &sk.rightHand},
            {&sk.pelvisPos, &sk.leftHip}, {&sk.leftHip, &sk.leftKnee}, {&sk.leftKnee, &sk.leftFoot},
            {&sk.pelvisPos, &sk.rightHip}, {&sk.rightHip, &sk.rightKnee}, {&sk.rightKnee, &sk.rightFoot}};
        constexpr int kBoneCount = static_cast<int>(sizeof(bones) / sizeof(bones[0]));
        PointF seg[kBoneCount][2];
        bool ok[kBoneCount]{};
        for (int i = 0; i < kBoneCount; ++i) {
            math::Vec2 a{}, b{};
            float wa = 0.0f, wb = 0.0f;
            if (math::WorldToScreen(*bones[i][0], vp, w, h, a, wa) && wa > 0.25f &&
                math::WorldToScreen(*bones[i][1], vp, w, h, b, wb) && wb > 0.25f) {
                seg[i][0] = PointF(a.x, a.y);
                seg[i][1] = PointF(b.x, b.y);
                ok[i] = true;
            }
        }
        Gdiplus::Pen under(col(shadow, 160.0f * A), th + 2.0f);
        under.SetStartCap(Gdiplus::LineCapRound);
        under.SetEndCap(Gdiplus::LineCapRound);
        Gdiplus::Pen core(col(limb, 235.0f * A), th);
        core.SetStartCap(Gdiplus::LineCapRound);
        core.SetEndCap(Gdiplus::LineCapRound);
        for (int i = 0; i < kBoneCount; ++i) if (ok[i]) g.DrawLine(&under, seg[i][0], seg[i][1]);
        for (int i = 0; i < kBoneCount; ++i) if (ok[i]) g.DrawLine(&core, seg[i][0], seg[i][1]);

        math::Vec2 hc{};
        float hw = 0.0f;
        if (math::WorldToScreen(sk.headCenter, vp, w, h, hc, hw) && hw > 0.25f) {
            const float hr = (std::max)(2.5f, (std::min)(12.0f, boxH * 0.055f));
            g.DrawEllipse(&under, hc.x - hr, hc.y - hr, hr * 2.0f, hr * 2.0f);
            g.DrawEllipse(&core, hc.x - hr, hc.y - hr, hr * 2.0f, hr * 2.0f);
        }
    }

    // ---- Box ----
    if (on(TgBoxes)) {
        const RectF box(L, T, boxW, boxH);
        GraphicsPath p;
        if (on(TgCornerBoxes)) {
            const float cl = (std::max)(5.0f, boxW * 0.25f);
            const float ch = (std::max)(5.0f, boxH * 0.16f);
            p.StartFigure(); p.AddLine(L, T + ch, L, T); p.AddLine(L, T, L + cl, T);
            p.StartFigure(); p.AddLine(R - cl, T, R, T); p.AddLine(R, T, R, T + ch);
            p.StartFigure(); p.AddLine(L, B - ch, L, B); p.AddLine(L, B, L + cl, B);
            p.StartFigure(); p.AddLine(R - cl, B, R, B); p.AddLine(R, B, R, B - ch);
        } else {
            p.AddRectangle(box);
        }
        glowPath(g, p, main, 110.0f * glow * A, 2.0f + th);
        Gdiplus::Pen dark(col(shadow, 170.0f * A), th + 2.0f);
        g.DrawPath(&dark, &p);
        Gdiplus::Pen pen(col(main, 250.0f * A), th);
        g.DrawPath(&pen, &p);
    }

    // ---- Health / shield bars ----
    if (on(TgHpBars) && ent.maxHealth > 0.0f) {
        const float bw = 1.5f + th;
        const float bx = L - bw - 4.0f;
        Gdiplus::SolidBrush back(col(shadow, 190.0f * A));
        g.FillRectangle(&back, bx - 1.0f, T - 1.0f, bw + 2.0f, boxH + 2.0f);

        const float ghostFrac = clamp01(an.ghostHp / ent.maxHealth);
        if (ghostFrac > hpFrac + 0.002f) {
            Gdiplus::SolidBrush gb(col(kWhite, 150.0f * A));
            g.FillRectangle(&gb, bx, B - boxH * ghostFrac, bw, boxH * ghostFrac);
        }
        if (hpFrac > 0.002f) {
            Gdiplus::SolidBrush fb(col(hpColor(pal_, hpFrac), 255.0f * A));
            g.FillRectangle(&fb, bx, B - boxH * hpFrac, bw, boxH * hpFrac);
        }
        if (ent.maxShield > 0.0f && ent.shield > 0.0f) {
            const float shFrac = clamp01(ent.shield / ent.maxShield);
            const float sx = bx - bw - 3.0f;
            g.FillRectangle(&back, sx - 1.0f, T - 1.0f, bw + 2.0f, boxH + 2.0f);
            Gdiplus::SolidBrush sb(col(rgb(96, 190, 255), 250.0f * A));
            g.FillRectangle(&sb, sx, B - boxH * shFrac, bw, boxH * shFrac);
        }
    }

    // ---- Head marker ----
    float nameBottom = T - 3.0f;
    if (on(TgHeadMarker) && !ent.isHazardProp) {
        const float s = (std::max)(4.0f, (std::min)(8.0f, boxH * 0.06f));
        const float my = T - 6.0f - s + std::sin(time_ * 2.4f + an.phase) * 1.2f;
        const float spin = std::cos(time_ * 2.0f + an.phase);
        const float wf = 0.3f + 0.7f * std::fabs(spin);
        const PointF top(cx, my - s), bot(cx, my + s);
        const PointF lft(cx - s * 0.62f * wf, my), rgt(cx + s * 0.62f * wf, my);
        PointF lf[3] = {top, lft, bot};
        PointF rf[3] = {top, rgt, bot};
        Gdiplus::SolidBrush lb(col(spin >= 0.0f ? pal_.accentHi : pal_.accent, 245.0f * A));
        Gdiplus::SolidBrush rb(col(spin >= 0.0f ? pal_.accent : pal_.accentHi, 245.0f * A));
        g.FillPolygon(&lb, lf, 3);
        g.FillPolygon(&rb, rf, 3);
        nameBottom = my - s - 3.0f;
    }

    // ---- Name above, distance below ----
    if (on(TgNames)) {
        const std::wstring name = widen(ent.name);
        const float nw = cachedTextWidth(g, name, fEspName_.get(), 3);
        const float nh = 16.0f * espFontScale_;
        const RectF nr(cx - nw * 0.5f - 4.0f, nameBottom - nh, nw + 8.0f, nh);
        fillRound(g, nr, 3.0f, col(shadow, 150.0f * A));
        text(g, name.c_str(), fEspName_.get(), col(mix(main, kWhite, 0.45f), 255.0f * A), nr, kCenter, kCenter);
    }
    if (on(TgDistance)) {
        wchar_t dist[24];
        std::swprintf(dist, 24, L"%.0f m", ent.distance);
        const float dw = cachedTextWidth(g, dist, fEspInfo_.get(), 4);
        const float dh = 14.0f * espFontScale_;
        const RectF dr(cx - dw * 0.5f - 4.0f, B + 3.0f, dw + 8.0f, dh);
        fillRound(g, dr, 3.0f, col(shadow, 130.0f * A));
        text(g, dist, fEspInfo_.get(), col(kEspInk, 220.0f * A), dr, kCenter, kCenter);
    }
}
