// Quartz menu — runs entirely on its own UI thread.
//
// Layout: logo + PREFERENCES navigation on the left, a big caps page title, and content in
// flat cards with small-caps headers. Everything is immediate-mode: hit regions are rebuilt
// while painting, and motion (checkbox pops, slider knobs, nav indicator, page slides,
// theme blends) is eased per frame. The window only repaints when something changes or
// animates, and it never touches the overlay thread except through SharedState.

#include "ControlPanel.h"
#include "Radar.h"
#include "UiKit.h"

#include <windowsx.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

using namespace quartz;
using namespace quartz::ui;

namespace {

// Logical (96-DPI) geometry
constexpr float PW = 880.0f;
constexpr float PH = 580.0f;
constexpr float M = 22.0f;       // shadow margin
constexpr float RAD = 12.0f;
constexpr float SBW = 212.0f;    // sidebar width
constexpr float CX0 = SBW + 24.0f;
constexpr float CX1 = PW - 24.0f;
constexpr float CW = CX1 - CX0;
constexpr float COLW = (CW - 14.0f) * 0.5f;
constexpr float COL2X = CX0 + COLW + 14.0f;
constexpr float CT = 90.0f;      // content top
constexpr float PB = PH - 22.0f; // content bottom
constexpr float NAV_Y0 = 120.0f;
constexpr float NAV_STEP = 44.0f;
constexpr float NAV_H = 38.0f;
constexpr float ROW_H = 32.0f;
constexpr float SLIDER_H = 54.0f;

enum Icon : int { IcEye = 0, IcCrosshair, IcRadar, IcCrystal, IcSliders, IcPulse, IcAim };

int keyOf(int id, int param) { return id * 1000 + param; }

using GetDpiForWindowFn = UINT(WINAPI*)(HWND);

UINT queryDpi(HWND hwnd) {
    static GetDpiForWindowFn fn = []() -> GetDpiForWindowFn {
        HMODULE u = GetModuleHandleW(L"user32.dll");
        return u ? reinterpret_cast<GetDpiForWindowFn>(reinterpret_cast<void*>(GetProcAddress(u, "GetDpiForWindow"))) : nullptr;
    }();
    if (fn && hwnd) {
        const UINT d = fn(hwnd);
        if (d > 0) return d;
    }
    HDC dc = GetDC(nullptr);
    const int d = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return d > 0 ? static_cast<UINT>(d) : 96u;
}

HICON makeCrystalIcon(int size, const RGBf& accent) {
    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        drawCrystalMark(g, RectF(0.0f, 0.0f, static_cast<float>(size), static_cast<float>(size)), accent, 255.0f);
    }
    HICON h = nullptr;
    bmp.GetHICON(&h);
    return h;
}

const wchar_t* kPageTitles[] = {L"VISUALS", L"COMBAT", L"TARGETS", L"RADAR", L"STYLE", L"SETTINGS", L"SYSTEM"};
const wchar_t* kNavLabels[] = {L"Visuals", L"Combat", L"Targets", L"Radar", L"Style", L"Settings", L"System"};
const int kNavIcons[] = {IcEye, IcAim, IcCrosshair, IcRadar, IcCrystal, IcSliders, IcPulse};

const wchar_t* aimBoneName(int b) {
    switch (b) {
        case 0:  return L"Head";
        case 1:  return L"Chest";
        case 2:  return L"Left arm";
        case 3:  return L"Right arm";
        case 4:  return L"Left leg";
        case 5:  return L"Right leg";
        default: return L"Nearest";
    }
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Construction / thread
// ---------------------------------------------------------------------------------------------

ControlPanel::ControlPanel(SharedState& shared) : shared_(shared) {}

ControlPanel::~ControlPanel() {
    stop();
}

bool ControlPanel::start() {
    readyEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_ = std::thread([this]() { threadMain(); });
    WaitForSingleObject(readyEvent_, 10000);
    return startOk_.load();
}

void ControlPanel::stop() {
    if (thread_.joinable()) {
        if (HWND h = shared_.panelHwnd.load()) PostMessageW(h, WM_QUARTZ_EXIT, 0, 0);
        thread_.join();
    }
    if (readyEvent_) {
        CloseHandle(readyEvent_);
        readyEvent_ = nullptr;
    }
}

template <typename F>
void ControlPanel::mutate(F&& fn, bool save) {
    std::lock_guard<std::mutex> lk(shared_.mx);
    fn(shared_.settings);
    ++shared_.settingsVersion;
    if (save) saveSettings(shared_.settings);
    cfg_ = shared_.settings;
    cfgVersion_ = shared_.settingsVersion;
    dirty_ = true;
}

void ControlPanel::threadMain() {
    QueryPerformanceFrequency(&qpcFreq_);
    QueryPerformanceCounter(&qpcStart_);
    qpcLast_ = qpcStart_;

    {
        std::lock_guard<std::mutex> lk(shared_.mx);
        cfg_ = shared_.settings;
        cfgVersion_ = shared_.settingsVersion;
        tel_ = shared_.telem;
    }
    palTheme_ = cfg_.theme;
    palLight_ = cfg_.light ? 1 : 0;
    palTarget_ = buildPalette(kThemes[palTheme_], cfg_.light);
    pal_ = palTarget_;
    modeAnim_ = cfg_.light ? 1.0f : 0.0f;
    userPlaced_ = cfg_.panelX != INT_MIN && cfg_.panelY != INT_MIN;
    for (int i = 0; i < TgCount; ++i) toggleAnim_[i] = cfg_.toggles[i] ? 1.0f : 0.0f;
    for (int i = 0; i < 3; ++i) radioAnim_[i] = static_cast<int>(cfg_.filter) == i ? 1.0f : 0.0f;
    for (int i = 0; i < SlCount; ++i) sliderAnim_[i] = sliderValue01(i);
    for (int i = 0; i < kThemeCount; ++i) themeAnim_[i] = cfg_.theme == i ? 1.0f : 0.0f;
    powerAnim_ = cfg_.overlayEnabled ? 1.0f : 0.0f;

    createFonts();

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"QuartzMenuClass";
    RegisterClassExW(&wc);

    dpi_ = static_cast<float>(queryDpi(nullptr)) / 96.0f;
    const int pw = static_cast<int>(std::ceil((PW + 2.0f * M) * dpi_));
    const int ph = static_cast<int>(std::ceil((PH + 2.0f * M) * dpi_));
    int x = 80, y = 80;
    if (userPlaced_) {
        POINT probe{cfg_.panelX + pw / 2, cfg_.panelY + ph / 2};
        if (MonitorFromPoint(probe, MONITOR_DEFAULTTONULL)) {
            x = cfg_.panelX;
            y = cfg_.panelY;
        } else {
            userPlaced_ = false;
        }
    }

    hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_APPWINDOW, wc.lpszClassName, L"Quartz",
                            WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, x, y, pw, ph, nullptr, nullptr, hInst, this);
    if (!hwnd_) {
        startOk_.store(false);
        SetEvent(readyEvent_);
        destroyFonts();
        return;
    }
    updateDpi();
    makeIcons();
    shared_.panelHwnd.store(hwnd_);
    startOk_.store(true);
    SetEvent(readyEvent_);

    show();

    while (running_) {
        MsgWaitForMultipleObjectsEx(0, nullptr, nextWaitMs(), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running_ = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running_) break;
        frame();
    }

    shared_.panelHwnd.store(nullptr);
    shared_.suppressHotkeys.store(false);
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    releaseBuffer();
    destroyFonts();
    if (iconBig_) { DestroyIcon(iconBig_); iconBig_ = nullptr; }
    if (iconSmall_) { DestroyIcon(iconSmall_); iconSmall_ = nullptr; }
}

void ControlPanel::frame() {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const double freq = static_cast<double>(qpcFreq_.QuadPart);
    const float dt = std::clamp(static_cast<float>(static_cast<double>(now.QuadPart - qpcLast_.QuadPart) / freq), 0.0f, 0.1f);
    qpcLast_ = now;
    time_ = static_cast<float>(static_cast<double>(now.QuadPart - qpcStart_.QuadPart) / freq);

    pullShared();
    tick(dt);
    if (!mapped_) return;

    const double ms = static_cast<double>(time_) * 1000.0;
    const double interval = isAnimating() ? 15.0 : ((page_ == Page::Radar || page_ == Page::Visuals) ? 33.0 : 66.0);
    if (dirty_ || ms - lastPaintMs_ >= interval) {
        paint();
        lastPaintMs_ = ms;
        dirty_ = false;
    }
}

DWORD ControlPanel::nextWaitMs() const {
    if (!mapped_) return 200;
    const double interval = isAnimating() ? 15.0 : ((page_ == Page::Radar || page_ == Page::Visuals) ? 33.0 : 66.0);
    const double due = lastPaintMs_ + interval - static_cast<double>(time_) * 1000.0;
    return due <= 1.0 ? 1u : static_cast<DWORD>(due);
}

// ---------------------------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------------------------

LRESULT CALLBACK ControlPanel::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    auto* self = reinterpret_cast<ControlPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    return self->handle(msg, wParam, lParam);
}

bool ControlPanel::logicalFromScreen(POINT pt, float& x, float& y) const {
    if (!hwnd_ || !ScreenToClient(hwnd_, &pt)) return false;
    x = static_cast<float>(pt.x) / dpi_ - M;
    y = static_cast<float>(pt.y) / dpi_ - M;
    return true;
}

LRESULT ControlPanel::handle(UINT msg, WPARAM wParam, LPARAM lParam) {
    auto logical = [&](float& x, float& y) {
        x = static_cast<float>(GET_X_LPARAM(lParam)) / dpi_ - M;
        y = static_cast<float>(GET_Y_LPARAM(lParam)) / dpi_ - M;
    };

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_NCHITTEST: {
            float x = 0.0f, y = 0.0f;
            if (logicalFromScreen(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, x, y)) {
                if (x < 0.0f || y < 0.0f || x > PW || y > PH) return HTTRANSPARENT;
                const bool dragZone = (x > SBW && y < 78.0f) || (x <= SBW && y < 84.0f);
                if (dragZone && !hitTest(x, y)) return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            float x = 0.0f, y = 0.0f;
            logical(x, y);
            onMouseMove(x, y);
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingLeave_ = false;
            hoverId_ = Hit::None;
            hoverParam_ = 0;
            dirty_ = true;
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && (hoverId_ != Hit::None || dragSlider_ >= 0)) {
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649)));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            float x = 0.0f, y = 0.0f;
            logical(x, y);
            onLeftDown(x, y);
            return 0;
        }
        case WM_LBUTTONUP:
            onLeftUp();
            return 0;
        case WM_MBUTTONDOWN:
            if (listening_ >= 0) finishListening(VK_MBUTTON);
            return 0;
        case WM_XBUTTONDOWN:
            if (listening_ >= 0) finishListening(GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
            return TRUE;
        case WM_RBUTTONDOWN:
            // Right mouse is a valid hold key (classic ADS/aim button), so bind it while
            // listening. Esc or clicking the same field again still cancels.
            if (listening_ >= 0) finishListening(VK_RBUTTON);
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            const int vk = static_cast<int>(wParam);
            if (listening_ >= 0) {
                if (vk == VK_ESCAPE) cancelListening();
                else finishListening(vk);
                return 0;
            }
            if (msg == WM_SYSKEYDOWN) break;
            if (vk == VK_ESCAPE) {
                hide(true);
                return 0;
            }
            if (vk >= '1' && vk < '1' + static_cast<int>(Page::Count)) {
                const Page p = static_cast<Page>(vk - '1');
                if (p != page_) {
                    page_ = p;
                    pageAnim_ = 0.0f;
                }
                return 0;
            }
            if (vk == VK_TAB) {
                const int n = static_cast<int>(Page::Count);
                const int dir = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
                page_ = static_cast<Page>((static_cast<int>(page_) + dir + n) % n);
                pageAnim_ = 0.0f;
                return 0;
            }
            break;
        }
        case WM_SYSCHAR:
            if (listening_ >= 0) return 0;
            break;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && listening_ >= 0) cancelListening();
            dirty_ = true;
            return 0;
        case WM_CAPTURECHANGED:
            if (dragSlider_ >= 0 && reinterpret_cast<HWND>(lParam) != hwnd_) {
                dragSlider_ = -1;
                mutate([](Settings&) {}, true);
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == SC_MINIMIZE) {
                hide(true);
                return 0;
            }
            break;
        case WM_EXITSIZEMOVE: {
            RECT wr{};
            if (GetWindowRect(hwnd_, &wr)) {
                userPlaced_ = true;
                const int px = wr.left, py = wr.top;
                mutate([px, py](Settings& s) { s.panelX = px; s.panelY = py; }, true);
            }
            return 0;
        }
        case WM_DPICHANGED: {
            dpi_ = static_cast<float>(HIWORD(wParam)) / 96.0f;
            const RECT* sug = reinterpret_cast<const RECT*>(lParam);
            const int pw = static_cast<int>(std::ceil((PW + 2.0f * M) * dpi_));
            const int ph = static_cast<int>(std::ceil((PH + 2.0f * M) * dpi_));
            SetWindowPos(hwnd_, nullptr, sug->left, sug->top, pw, ph, SWP_NOZORDER | SWP_NOACTIVATE);
            staticStale_ = true;
            dirty_ = true;
            return 0;
        }
        case WM_CLOSE:
            shared_.quit.store(true);
            return 0;
        default:
            if (msg == WM_QUARTZ_TOGGLE) {
                onToggleRequest();
                return 0;
            }
            if (msg == WM_QUARTZ_EXIT) {
                running_ = false;
                return 0;
            }
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------------------------
// Visibility & focus
// ---------------------------------------------------------------------------------------------

void ControlPanel::forceForeground(HWND target) {
    if (!target || !IsWindow(target)) return;
    if (GetForegroundWindow() == target) return;

    // Windows refuses SetForegroundWindow from a background process (our hotkey is read with
    // GetAsyncKeyState, so the game "owns" the last input). Attaching to the foreground
    // thread's input queue lifts that restriction for the duration of the call.
    HWND fg = GetForegroundWindow();
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD me = GetCurrentThreadId();
    const bool attached = fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE);
    BringWindowToTop(target);
    SetForegroundWindow(target);
    if (target == hwnd_) {
        SetActiveWindow(target);
        SetFocus(target);
    }
    if (attached) AttachThreadInput(me, fgThread, FALSE);

    if (GetForegroundWindow() != target) {
        // Last resort: a synthetic Alt tap grants this process foreground rights.
        INPUT in[2]{};
        in[0].type = INPUT_KEYBOARD;
        in[0].ki.wVk = VK_MENU;
        in[1] = in[0];
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
        SetForegroundWindow(target);
    }
}

void ControlPanel::placeOnGame() {
    if (!hwnd_) return;
    RECT area{};
    bool haveGame = false;
    HWND game = shared_.gameHwnd.load();
    if (game && IsWindow(game) && !IsIconic(game)) {
        RECT cr{};
        POINT tl{0, 0};
        if (GetClientRect(game, &cr) && ClientToScreen(game, &tl) && cr.right > 200 && cr.bottom > 200) {
            area = RECT{tl.x, tl.y, tl.x + cr.right, tl.y + cr.bottom};
            haveGame = true;
        }
    }
    if (!haveGame) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi);
        area = mi.rcWork;
    }
    RECT wr{};
    GetWindowRect(hwnd_, &wr);
    const int pw = wr.right - wr.left;
    const int ph = wr.bottom - wr.top;
    const int x = area.left + ((area.right - area.left) - pw) / 2;
    const int y = area.top + ((area.bottom - area.top) - ph) / 2;
    SetWindowPos(hwnd_, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void ControlPanel::bringCursorToPanel() {
    ClipCursor(nullptr);
    RECT wr{};
    POINT cp{};
    if (!GetWindowRect(hwnd_, &wr) || !GetCursorPos(&cp)) return;
    const int m = static_cast<int>(M * dpi_);
    RECT inner{wr.left + m, wr.top + m, wr.right - m, wr.bottom - m};
    if (!PtInRect(&inner, cp)) {
        SetCursorPos((inner.left + inner.right) / 2, (inner.top + inner.bottom) / 2);
    }
}

void ControlPanel::show() {
    wanted_ = true;
    shared_.panelWanted.store(true);
    lastInputTick_ = GetTickCount64();
    if (!userPlaced_) placeOnGame();
    if (!mapped_) {
        mapped_ = true;
        staticStale_ = true;
        paint();
        lastPaintMs_ = static_cast<double>(time_) * 1000.0;
        ShowWindow(hwnd_, SW_SHOWNA);
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    forceForeground(hwnd_);
    bringCursorToPanel();
    dirty_ = true;
}

void ControlPanel::hide(bool returnFocus) {
    wanted_ = false;
    shared_.panelWanted.store(false);
    cancelListening();
    if (dragSlider_ >= 0) {
        dragSlider_ = -1;
        ReleaseCapture();
        mutate([](Settings&) {}, true);
    }
    hoverId_ = Hit::None;
    if (returnFocus) {
        HWND game = shared_.gameHwnd.load();
        if (game && IsWindow(game)) forceForeground(game);
    }
    dirty_ = true;
}

void ControlPanel::onToggleRequest() {
    if (!wanted_) {
        show();
        return;
    }
    // Visible but the game grabbed focus back: pull the menu forward instead of closing it.
    if (GetForegroundWindow() != hwnd_) {
        forceForeground(hwnd_);
        bringCursorToPanel();
        dirty_ = true;
        return;
    }
    hide(true);
}

// ---------------------------------------------------------------------------------------------
// Shared state
// ---------------------------------------------------------------------------------------------

void ControlPanel::pullShared() {
    {
        std::lock_guard<std::mutex> lk(shared_.mx);
        if (shared_.settingsVersion != cfgVersion_) {
            cfg_ = shared_.settings;
            cfgVersion_ = shared_.settingsVersion;
            dirty_ = true;
        }
        tel_ = shared_.telem;
    }
    if (cfg_.theme != palTheme_ || (cfg_.light ? 1 : 0) != palLight_) {
        palTheme_ = cfg_.theme;
        palLight_ = cfg_.light ? 1 : 0;
        palTarget_ = buildPalette(kThemes[palTheme_], cfg_.light);
        makeIcons();
    }
}

float ControlPanel::sliderValue01(int slider) const {
    const SliderSpec& sp = kSliders[slider];
    return clamp01((cfg_.sliders[slider] - sp.min) / (sp.max - sp.min));
}

void ControlPanel::setSliderFromX(int slider, float x) {
    if (slider < 0 || slider >= SlCount) return;
    const RectF& tr = sliderTrack_[slider];
    if (tr.Width <= 1.0f) return;
    const SliderSpec& sp = kSliders[slider];
    const float t = clamp01((x - tr.X) / tr.Width);
    float v = sp.min + t * (sp.max - sp.min);
    v = std::round(v / sp.step) * sp.step;
    v = std::clamp(v, sp.min, sp.max);
    if (std::fabs(v - cfg_.sliders[slider]) < 1e-4f) return;
    mutate([slider, v](Settings& s) { s.sliders[slider] = v; }, false);
}

// ---------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------

void ControlPanel::addHit(const RectF& r, Hit id, int param) {
    hits_.push_back({r, id, param});
}

const ControlPanel::HitRegion* ControlPanel::hitTest(float x, float y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (hit(it->r, x, y)) return &*it;
    }
    return nullptr;
}

float& ControlPanel::hov(Hit id, int param) {
    return hoverAnims_[keyOf(static_cast<int>(id), param)];
}

float ControlPanel::hoverTarget(Hit id, int param) const {
    if (dragSlider_ >= 0) return (id == Hit::Slider && param == dragSlider_) ? 1.0f : 0.0f;
    return (hoverId_ == id && hoverParam_ == param) ? 1.0f : 0.0f;
}

void ControlPanel::onMouseMove(float x, float y) {
    if (!trackingLeave_) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        if (TrackMouseEvent(&tme)) trackingLeave_ = true;
    }
    lastInputTick_ = GetTickCount64();
    if (dragSlider_ >= 0) {
        setSliderFromX(dragSlider_, x);
        return;
    }
    const HitRegion* h = hitTest(x, y);
    const Hit id = h ? h->id : Hit::None;
    const int param = h ? h->param : 0;
    if (id != hoverId_ || param != hoverParam_) {
        hoverId_ = id;
        hoverParam_ = param;
        dirty_ = true;
    }
}

void ControlPanel::onLeftDown(float x, float y) {
    lastInputTick_ = GetTickCount64();
    const HitRegion* h = hitTest(x, y);
    if (listening_ >= 0) {
        const bool sameButton = h && h->id == Hit::Keybind && h->param == listening_;
        cancelListening();
        if (sameButton) return;
    }
    if (!h) return;
    const Hit id = h->id;
    const int p = h->param;

    switch (id) {
        case Hit::WinHide:
        case Hit::BtnHide:
            hide(true);
            break;
        case Hit::WinClose:
        case Hit::BtnQuit:
            shared_.quit.store(true);
            break;
        case Hit::Nav:
            if (static_cast<int>(page_) != p) {
                page_ = static_cast<Page>(p);
                pageAnim_ = 0.0f;
            }
            break;
        case Hit::Power:
            mutate([](Settings& s) { s.overlayEnabled = !s.overlayEnabled; });
            break;
        case Hit::Toggle:
            mutate([p](Settings& s) { s.toggles[p] = !s.toggles[p]; });
            break;
        case Hit::Radio:
            mutate([p](Settings& s) { s.filter = static_cast<EntityFilterMode>(p); });
            break;
        case Hit::Slider:
            dragSlider_ = p;
            SetCapture(hwnd_);
            setSliderFromX(p, x);
            break;
        case Hit::Theme:
            mutate([p](Settings& s) { s.theme = p; });
            break;
        case Hit::Mode:
            mutate([p](Settings& s) { s.light = p == 1; });
            break;
        case Hit::Keybind:
            beginListening(p);
            break;
        case Hit::KeyClear:
            mutate([p](Settings& s) {
                const bool lastMenuKey = (p == KbMenu && s.keys[KbMenuAlt] == 0) || (p == KbMenuAlt && s.keys[KbMenu] == 0);
                if (!lastMenuKey) s.keys[p] = 0;
            });
            break;
        case Hit::BoneCycle:
            mutate([](Settings& s) { s.aimBone = (s.aimBone + 1) % kAimBoneCount; });
            break;
        case Hit::BtnReset:
            mutate([](Settings& s) { s = Settings{}; });
            userPlaced_ = false;
            placeOnGame();
            break;
        case Hit::None:
            break;
    }
    dirty_ = true;
}

void ControlPanel::onLeftUp() {
    if (dragSlider_ >= 0) {
        dragSlider_ = -1;
        ReleaseCapture();
        mutate([](Settings&) {}, true);
    }
}

void ControlPanel::beginListening(int kb) {
    listening_ = kb;
    shared_.suppressHotkeys.store(true);
    dirty_ = true;
}

void ControlPanel::finishListening(int vk) {
    const int kb = listening_;
    listening_ = -1;
    if (kb < 0) return;
    mutate([kb, vk](Settings& s) {
        for (int j = 0; j < KbCount; ++j) {
            if (j != kb && s.keys[j] == vk) s.keys[j] = 0;
        }
        s.keys[kb] = vk;
        if (s.keys[KbMenu] == 0 && s.keys[KbMenuAlt] == 0) s.keys[KbMenu] = VK_INSERT;
    });
    // Keep hotkeys muted until the freshly bound key is released, so binding a key
    // never immediately triggers its new action.
    releaseGuardVk_ = vk;
}

void ControlPanel::cancelListening() {
    if (listening_ < 0) return;
    listening_ = -1;
    if (!releaseGuardVk_) shared_.suppressHotkeys.store(false);
    dirty_ = true;
}

// ---------------------------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------------------------

void ControlPanel::tick(float dt) {
    const float target = wanted_ ? 1.0f : 0.0f;
    alpha_ = approach(alpha_, target, wanted_ ? 14.0f : 18.0f, dt);
    if (std::fabs(alpha_ - target) < 0.004f) alpha_ = target;
    if (!wanted_ && alpha_ <= 0.0f && mapped_) {
        ShowWindow(hwnd_, SW_HIDE);
        mapped_ = false;
    }

    if (releaseGuardVk_ && !(GetAsyncKeyState(releaseGuardVk_) & 0x8000)) {
        releaseGuardVk_ = 0;
        if (listening_ < 0) shared_.suppressHotkeys.store(false);
    }

    if (!paletteClose(pal_, palTarget_)) {
        pal_ = lerpPalette(pal_, palTarget_, 1.0f - std::exp(-10.0f * dt));
        staticStale_ = true;
        unsettled_ = true;
    } else if (std::memcmp(&pal_, &palTarget_, sizeof(Palette)) != 0) {
        pal_ = palTarget_;
        staticStale_ = true;
    }

    bool moving = std::fabs(alpha_ - target) > 0.0f;
    auto drive = [&](float& v, float to, float rate) {
        v = approach(v, to, rate, dt);
        if (std::fabs(v - to) < 0.003f) v = to;
        else moving = true;
    };
    for (int i = 0; i < TgCount; ++i) drive(toggleAnim_[i], cfg_.toggles[i] ? 1.0f : 0.0f, 16.0f);
    for (int i = 0; i < 3; ++i) drive(radioAnim_[i], static_cast<int>(cfg_.filter) == i ? 1.0f : 0.0f, 16.0f);
    for (int i = 0; i < SlCount; ++i) drive(sliderAnim_[i], sliderValue01(i), 24.0f);
    for (int i = 0; i < kThemeCount; ++i) drive(themeAnim_[i], cfg_.theme == i ? 1.0f : 0.0f, 14.0f);
    drive(powerAnim_, cfg_.overlayEnabled ? 1.0f : 0.0f, 16.0f);
    drive(modeAnim_, cfg_.light ? 1.0f : 0.0f, 16.0f);

    const float navTarget = NAV_Y0 + static_cast<float>(static_cast<int>(page_)) * NAV_STEP;
    if (navY_ < 0.0f) navY_ = navTarget;
    drive(navY_, navTarget, 18.0f);

    if (pageAnim_ < 1.0f) {
        pageAnim_ = (std::min)(1.0f, pageAnim_ + dt * 5.5f);
        moving = true;
    }
    for (auto& kv : hoverAnims_) {
        drive(kv.second, hoverTarget(static_cast<Hit>(kv.first / 1000), kv.first % 1000), 18.0f);
    }
    unsettled_ = moving || !paletteClose(pal_, palTarget_);
}

bool ControlPanel::isAnimating() const {
    return unsettled_ || dragSlider_ >= 0 || listening_ >= 0 || GetTickCount64() - lastInputTick_ < 400;
}

// ---------------------------------------------------------------------------------------------
// Surfaces, fonts, icons
// ---------------------------------------------------------------------------------------------

void ControlPanel::createFonts() {
    fTitle_   = makeFont({L"Bahnschrift"}, 25.0f, Gdiplus::FontStyleBold);
    if (!fTitle_) fTitle_ = makeFont({L"Segoe UI"}, 24.0f, Gdiplus::FontStyleBold);
    fWord_    = makeFont({L"Bahnschrift"}, 19.0f, Gdiplus::FontStyleBold);
    fCaps_    = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 10.5f, Gdiplus::FontStyleRegular);
    fSub_     = makeFont({L"Bahnschrift", L"Segoe UI"}, 9.5f, Gdiplus::FontStyleRegular);
    fNav_     = makeFont({L"Segoe UI Semibold", L"Segoe UI"}, 13.0f, Gdiplus::FontStyleRegular);
    fLabel_   = makeFont({L"Segoe UI Semibold", L"Segoe UI"}, 12.5f, Gdiplus::FontStyleRegular);
    fBody_    = makeFont({L"Segoe UI"}, 12.0f, Gdiplus::FontStyleRegular);
    fSmall_   = makeFont({L"Segoe UI"}, 11.0f, Gdiplus::FontStyleRegular);
    fMono_    = makeFont({L"Cascadia Mono", L"Consolas"}, 11.5f, Gdiplus::FontStyleRegular);
    fValue_   = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 11.5f, Gdiplus::FontStyleRegular);
    fStat_    = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 26.0f, Gdiplus::FontStyleRegular);
    fEspName_ = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 12.5f, Gdiplus::FontStyleRegular);
    fEspInfo_ = makeFont({L"Bahnschrift", L"Segoe UI"}, 11.0f, Gdiplus::FontStyleRegular);
}

void ControlPanel::destroyFonts() {
    fTitle_.reset(); fWord_.reset(); fCaps_.reset(); fSub_.reset(); fNav_.reset(); fLabel_.reset();
    fBody_.reset(); fSmall_.reset(); fMono_.reset(); fValue_.reset(); fStat_.reset();
    fEspName_.reset(); fEspInfo_.reset();
}

void ControlPanel::makeIcons() {
    const int key = cfg_.theme * 2 + (cfg_.light ? 1 : 0);
    if (!hwnd_ || iconTheme_ == key) return;
    iconTheme_ = key;
    // The taskbar may be dark or light, so Mono gets a silver crystal that reads on both.
    const RGBf ia = kThemes[cfg_.theme].mono ? rgb(170, 172, 182) : kThemes[cfg_.theme].accent;
    HICON big = makeCrystalIcon(48, ia);
    HICON small = makeCrystalIcon(20, ia);
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small));
    if (iconBig_) DestroyIcon(iconBig_);
    if (iconSmall_) DestroyIcon(iconSmall_);
    iconBig_ = big;
    iconSmall_ = small;
}

void ControlPanel::updateDpi() {
    const float s = static_cast<float>(queryDpi(hwnd_)) / 96.0f;
    if (std::fabs(s - dpi_) > 0.001f) {
        dpi_ = s;
        resizeWindow();
    }
}

void ControlPanel::resizeWindow() {
    const int pw = static_cast<int>(std::ceil((PW + 2.0f * M) * dpi_));
    const int ph = static_cast<int>(std::ceil((PH + 2.0f * M) * dpi_));
    SetWindowPos(hwnd_, nullptr, 0, 0, pw, ph, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    staticStale_ = true;
}

void ControlPanel::ensureBuffer(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (dc_ && bufW_ == w && bufH_ == h) return;
    releaseBuffer();
    HDC screen = GetDC(nullptr);
    dc_ = CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    bmp_ = CreateDIBSection(dc_, &bmi, DIB_RGB_COLORS, &bits_, nullptr, 0);
    if (bmp_) {
        oldBmp_ = static_cast<HBITMAP>(SelectObject(dc_, bmp_));
        bufW_ = w;
        bufH_ = h;
    }
    ReleaseDC(nullptr, screen);
    staticStale_ = true;
}

void ControlPanel::releaseBuffer() {
    static_.reset();
    if (dc_) {
        if (oldBmp_) {
            SelectObject(dc_, oldBmp_);
            oldBmp_ = nullptr;
        }
        DeleteDC(dc_);
        dc_ = nullptr;
    }
    if (bmp_) {
        DeleteObject(bmp_);
        bmp_ = nullptr;
    }
    bits_ = nullptr;
    bufW_ = bufH_ = 0;
}

Gdiplus::Color ControlPanel::C(const RGBf& c, float alpha) const {
    return col(c, alpha * contentAlpha_);
}

// Static chrome: shadow, panel, sidebar, logo. Rebuilt only on theme/DPI changes.
void ControlPanel::renderStatic(int pw, int ph) {
    if (!static_ || static_cast<int>(static_->GetWidth()) != pw || static_cast<int>(static_->GetHeight()) != ph) {
        static_ = std::make_unique<Gdiplus::Bitmap>(pw, ph, PixelFormat32bppPARGB);
    }
    Gdiplus::Graphics g(static_.get());
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
    g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    g.ScaleTransform(dpi_, dpi_);
    g.TranslateTransform(M, M);

    const RectF panel(0.0f, 0.0f, PW, PH);
    for (int i = 9; i >= 1; --i) {
        const float d = static_cast<float>(i) * 1.8f;
        RectF sr = inflate(panel, d);
        sr.Y += 5.0f;
        fillRound(g, sr, RAD + d, col(kBlack, 9.0f));
    }
    GraphicsPath pp;
    roundRect(pp, panel, RAD);
    Gdiplus::SolidBrush bg(col(pal_.bg));
    g.FillPath(&bg, &pp);

    g.SetClip(&pp);
    Gdiplus::LinearGradientBrush sb(RectF(0.0f, -1.0f, SBW, PH + 2.0f), col(pal_.sidebar), col(pal_.sidebarLow), Gdiplus::LinearGradientModeVertical);
    g.FillRectangle(&sb, 0.0f, 0.0f, SBW, PH);
    g.ResetClip();

    Gdiplus::Pen edge(col(pal_.border), 1.0f);
    g.DrawLine(&edge, SBW, 0.0f, SBW, PH);
    strokeRound(g, panel, RAD, col(pal_.border), 1.0f);

    drawCrystalMark(g, RectF(22.0f, 22.0f, 32.0f, 36.0f), pal_.accent, 255.0f);
    text(g, spaced(L"QUARTZ").c_str(), fWord_.get(), col(pal_.text), RectF(63.0f, 21.0f, 140.0f, 24.0f));
    text(g, L"external overlay  ·  v2", fSmall_.get(), col(pal_.dim), RectF(64.0f, 44.0f, 140.0f, 16.0f));
    g.DrawLine(&edge, 20.0f, 80.0f, SBW - 20.0f, 80.0f);
    text(g, spaced(L"PREFERENCES").c_str(), fSub_.get(), col(pal_.dim), RectF(24.0f, 92.0f, 170.0f, 16.0f));

    staticStale_ = false;
}

void ControlPanel::paint() {
    if (!hwnd_) return;
    const int pw = static_cast<int>(std::ceil((PW + 2.0f * M) * dpi_));
    const int ph = static_cast<int>(std::ceil((PH + 2.0f * M) * dpi_));
    ensureBuffer(pw, ph);
    if (!dc_ || !bits_) return;
    if (staticStale_ || !static_) renderStatic(pw, ph);

    hits_.clear();
    {
        Gdiplus::Bitmap surface(pw, ph, pw * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits_));
        Gdiplus::Graphics g(&surface);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.DrawImage(static_.get(), 0, 0, pw, ph);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
        g.ScaleTransform(dpi_, dpi_);
        g.TranslateTransform(M, M);

        paintSidebar(g);
        paintWindowButtons(g);

        const float t = easeOutCubic(pageAnim_);
        contentAlpha_ = t;
        Gdiplus::GraphicsState st = g.Save();
        g.TranslateTransform(0.0f, (1.0f - t) * 8.0f);
        switch (page_) {
            case Page::Visuals:  pageVisuals(g); break;
            case Page::Combat:   pageCombat(g); break;
            case Page::Targets:  pageTargets(g); break;
            case Page::Radar:    pageRadar(g); break;
            case Page::Style:    pageStyle(g); break;
            case Page::Settings: pageSettings(g); break;
            case Page::System:   pageSystem(g); break;
            default: break;
        }
        g.Restore(st);
        contentAlpha_ = 1.0f;
        g.Flush(Gdiplus::FlushIntentionSync);
    }

    POINT src{0, 0};
    SIZE sz{pw, ph};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, clampByte(easeOutCubic(alpha_) * 255.0f), AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, nullptr, &sz, dc_, &src, 0, &blend, ULW_ALPHA);
}

// ---------------------------------------------------------------------------------------------
// Chrome
// ---------------------------------------------------------------------------------------------

void ControlPanel::paintSidebar(G& g) {
    // Active indicator glides between items
    const RectF ind(14.0f, navY_, SBW - 28.0f, NAV_H);
    fillRound(g, ind, 8.0f, col(pal_.accent, 30.0f));
    strokeRound(g, ind, 8.0f, col(pal_.accent, 80.0f));
    fillRound(g, RectF(14.0f, navY_ + 10.0f, 3.0f, NAV_H - 20.0f), 1.5f, col(pal_.accent));

    for (int i = 0; i < static_cast<int>(Page::Count); ++i) {
        const float y = NAV_Y0 + static_cast<float>(i) * NAV_STEP;
        const RectF r(14.0f, y, SBW - 28.0f, NAV_H);
        addHit(r, Hit::Nav, i);
        const bool active = static_cast<int>(page_) == i;
        const float hv = hov(Hit::Nav, i);
        if (!active && hv > 0.01f) fillRound(g, r, 8.0f, col(pal_.cardHi, 150.0f * hv));
        const RGBf lc = active ? pal_.text : mix(pal_.muted, pal_.text, hv * 0.7f);
        icon(g, kNavIcons[i], RectF(30.0f, y + 10.0f, 18.0f, 18.0f), active ? pal_.accent : lc);
        text(g, kNavLabels[i], fNav_.get(), col(lc), RectF(60.0f, y, 120.0f, NAV_H));
    }

    // Status block
    const RectF sb(14.0f, PH - 106.0f, SBW - 28.0f, 90.0f);
    fillRound(g, sb, 9.0f, col(pal_.card, 210.0f));
    strokeRound(g, sb, 9.0f, col(pal_.border));
    const bool linked = tel_.connected;
    const RGBf sc = linked ? pal_.good : pal_.warn;
    const float dx = sb.X + 16.0f;
    const float dy = sb.Y + 22.0f;
    const float breathe = 0.5f + 0.5f * std::sin(time_ * 3.0f);
    Gdiplus::SolidBrush halo(col(sc, 50.0f * breathe));
    g.FillEllipse(&halo, dx - 7.0f, dy - 7.0f, 14.0f, 14.0f);
    Gdiplus::SolidBrush dot(col(sc));
    g.FillEllipse(&dot, dx - 3.5f, dy - 3.5f, 7.0f, 7.0f);
    text(g, linked ? L"Linked" : L"Searching…", fLabel_.get(), col(pal_.text), RectF(sb.X + 28.0f, sb.Y + 12.0f, 90.0f, 20.0f));
    wchar_t pid[32];
    if (linked) std::swprintf(pid, 32, L"PID %lu", static_cast<unsigned long>(tel_.pid));
    else std::swprintf(pid, 32, L"no game");
    text(g, pid, fMono_.get(), col(pal_.dim), RectF(sb.X + 90.0f, sb.Y + 12.0f, sb.Width - 104.0f, 20.0f), kFar, kCenter);

    Gdiplus::Pen div(col(pal_.border), 1.0f);
    g.DrawLine(&div, sb.X + 12.0f, sb.Y + 44.0f, sb.X + sb.Width - 12.0f, sb.Y + 44.0f);

    const RectF row(sb.X + 4.0f, sb.Y + 48.0f, sb.Width - 8.0f, 36.0f);
    addHit(row, Hit::Power);
    const float hv = hov(Hit::Power, 0);
    if (hv > 0.01f) fillRound(g, row, 6.0f, col(pal_.cardHi, 150.0f * hv));
    text(g, L"Overlay", fLabel_.get(), col(pal_.text), RectF(sb.X + 12.0f, row.Y, 80.0f, row.Height));
    const std::wstring k = keyName(cfg_.keys[KbOverlay]);
    if (cfg_.keys[KbOverlay]) text(g, k.c_str(), fSmall_.get(), col(pal_.dim), RectF(sb.X + 70.0f, row.Y, 50.0f, row.Height));
    miniSwitch(g, RectF(sb.X + sb.Width - 50.0f, row.Y + 8.0f, 36.0f, 20.0f), powerAnim_, hv);
}

void ControlPanel::paintWindowButtons(G& g) {
    auto btn = [&](const RectF& r, Hit id, bool close) {
        addHit(r, id);
        const float hv = hov(id, 0);
        if (hv > 0.01f) fillRound(g, r, 6.0f, col(close ? pal_.danger : pal_.cardHi, (close ? 210.0f : 230.0f) * hv));
        Gdiplus::Pen p(col(mix(pal_.muted, close ? kWhite : pal_.text, hv)), 1.5f);
        p.SetStartCap(Gdiplus::LineCapRound);
        p.SetEndCap(Gdiplus::LineCapRound);
        const float cx = r.X + r.Width * 0.5f;
        const float cy = r.Y + r.Height * 0.5f;
        if (close) {
            g.DrawLine(&p, cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f);
            g.DrawLine(&p, cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f);
        } else {
            g.DrawLine(&p, cx - 5.0f, cy, cx + 5.0f, cy);
        }
    };
    btn(RectF(PW - 80.0f, 22.0f, 28.0f, 26.0f), Hit::WinHide, false);
    btn(RectF(PW - 46.0f, 22.0f, 28.0f, 26.0f), Hit::WinClose, true);
}

void ControlPanel::paintHeader(G& g, const wchar_t* title, const wchar_t* subtitle) {
    text(g, title, fTitle_.get(), C(pal_.text), RectF(CX0 - 1.0f, 18.0f, 420.0f, 34.0f));
    text(g, spaced(subtitle).c_str(), fSub_.get(), C(pal_.dim), RectF(CX0 + 1.0f, 52.0f, 420.0f, 16.0f));
}

// ---------------------------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------------------------

void ControlPanel::card(G& g, const RectF& r, const wchar_t* title, const wchar_t* note) {
    fillRound(g, r, 10.0f, C(pal_.card));
    strokeRound(g, r, 10.0f, C(pal_.border));
    fillRound(g, RectF(r.X + 16.0f, r.Y + 15.0f, 3.0f, 11.0f), 1.5f, C(pal_.accent));
    text(g, spaced(title).c_str(), fCaps_.get(), C(mix(pal_.text, pal_.muted, 0.2f)), RectF(r.X + 26.0f, r.Y + 10.0f, r.Width - 40.0f, 20.0f));
    if (note) text(g, note, fSmall_.get(), C(pal_.dim), RectF(r.X + r.Width * 0.35f, r.Y + 10.0f, r.Width * 0.65f - 16.0f, 20.0f), kFar, kCenter, true);
    Gdiplus::Pen div(C(pal_.border), 1.0f);
    g.DrawLine(&div, r.X + 16.0f, r.Y + 38.0f, r.X + r.Width - 16.0f, r.Y + 38.0f);
}

void ControlPanel::checkbox(G& g, const RectF& r, float t, float hover) {
    const float pop = (t > 0.0f && t < 1.0f) ? std::sin(kPi * t) * 0.12f : 0.0f;
    const RectF rr = inflate(r, pop * r.Width * 0.5f);
    fillRound(g, rr, 4.0f, C(pal_.field));
    strokeRound(g, rr, 4.0f, C(mix(pal_.borderHi, pal_.accent, hover * 0.6f)));
    if (t <= 0.01f) return;
    fillRound(g, rr, 4.0f, C(pal_.accent, 255.0f * clamp01(t * 1.5f)));
    const PointF a(rr.X + rr.Width * 0.26f, rr.Y + rr.Height * 0.52f);
    const PointF b(rr.X + rr.Width * 0.43f, rr.Y + rr.Height * 0.69f);
    const PointF c(rr.X + rr.Width * 0.75f, rr.Y + rr.Height * 0.32f);
    const float l1 = std::hypot(b.X - a.X, b.Y - a.Y);
    const float l2 = std::hypot(c.X - b.X, c.Y - b.Y);
    const float len = (l1 + l2) * smooth(t);
    Gdiplus::Pen pen(C(pal_.onAccent), 1.9f);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    if (len <= l1) {
        const float k = len / l1;
        g.DrawLine(&pen, a, PointF(a.X + (b.X - a.X) * k, a.Y + (b.Y - a.Y) * k));
    } else {
        const float k = (len - l1) / l2;
        PointF pts[3] = {a, b, PointF(b.X + (c.X - b.X) * k, b.Y + (c.Y - b.Y) * k)};
        g.DrawLines(&pen, pts, 3);
    }
}

void ControlPanel::miniSwitch(G& g, const RectF& r, float t, float hover) {
    const float rad = r.Height * 0.5f;
    fillRound(g, r, rad, col(mix(mix(pal_.borderHi, pal_.cardHi, 0.3f), pal_.accent, t)));
    strokeRound(g, r, rad, col(mix(pal_.borderHi, pal_.accent, (std::max)(t, hover * 0.5f))));
    const float kd = r.Height - 6.0f;
    const float kx = r.X + 3.0f + smooth(t) * (r.Width - kd - 6.0f);
    Gdiplus::SolidBrush knob(col(mix(pal_.knobOff, pal_.onAccent, t)));
    g.FillEllipse(&knob, kx, r.Y + 3.0f, kd, kd);
}

float ControlPanel::checkRow(G& g, float x, float y, float w, const wchar_t* label, int toggle, const wchar_t* key) {
    const RectF row(x + 6.0f, y, w - 12.0f, ROW_H - 2.0f);
    const Hit id = toggle < 0 ? Hit::Power : Hit::Toggle;
    const int param = toggle < 0 ? 0 : toggle;
    addHit(row, id, param);
    const float hv = hov(id, param);
    if (hv > 0.01f) fillRound(g, row, 6.0f, C(pal_.cardHi, 170.0f * hv));
    text(g, label, fLabel_.get(), C(mix(pal_.text, pal_.muted, 0.1f)), RectF(x + 16.0f, y, w - 90.0f, ROW_H - 2.0f));
    if (key && *key) {
        const float lw = textWidth(g, label, fLabel_.get());
        text(g, key, fSmall_.get(), C(pal_.dim), RectF(x + 16.0f + lw + 6.0f, y, 70.0f, ROW_H - 2.0f));
    }
    const float t = toggle < 0 ? powerAnim_ : toggleAnim_[toggle];
    checkbox(g, RectF(x + w - 34.0f, y + (ROW_H - 2.0f - 18.0f) * 0.5f, 18.0f, 18.0f), t, hv);
    return y + ROW_H;
}

float ControlPanel::radioRow(G& g, float x, float y, float w, const wchar_t* label, int value) {
    const RectF row(x + 6.0f, y, w - 12.0f, ROW_H - 2.0f);
    addHit(row, Hit::Radio, value);
    const float hv = hov(Hit::Radio, value);
    if (hv > 0.01f) fillRound(g, row, 6.0f, C(pal_.cardHi, 170.0f * hv));
    const float t = radioAnim_[value];
    text(g, label, fLabel_.get(), C(mix(mix(pal_.text, pal_.muted, 0.35f), pal_.text, t)), RectF(x + 16.0f, y, w - 70.0f, ROW_H - 2.0f));
    const float cx = x + w - 25.0f;
    const float cy = y + (ROW_H - 2.0f) * 0.5f;
    Gdiplus::SolidBrush f(C(pal_.field));
    g.FillEllipse(&f, cx - 9.0f, cy - 9.0f, 18.0f, 18.0f);
    Gdiplus::Pen ring(C(mix(mix(pal_.borderHi, pal_.accent, hv * 0.6f), pal_.accent, t)), 1.0f + t * 0.6f);
    g.DrawEllipse(&ring, cx - 9.0f, cy - 9.0f, 18.0f, 18.0f);
    if (t > 0.01f) {
        const float r = 4.5f * t;
        Gdiplus::SolidBrush d(C(pal_.accent));
        g.FillEllipse(&d, cx - r, cy - r, r * 2.0f, r * 2.0f);
    }
    return y + ROW_H;
}

float ControlPanel::sliderRow(G& g, float x, float y, float w, const wchar_t* label, int slider, const wchar_t* value) {
    const float hv = hov(Hit::Slider, slider);
    text(g, label, fLabel_.get(), C(mix(pal_.text, pal_.muted, 0.1f)), RectF(x + 16.0f, y + 2.0f, w - 130.0f, 20.0f));
    const float vw = textWidth(g, value, fValue_.get()) + 14.0f;
    const RectF pill(x + w - 16.0f - vw, y + 2.0f, vw, 20.0f);
    fillRound(g, pill, 4.0f, C(pal_.accent, 34.0f));
    text(g, value, fValue_.get(), C(pal_.accentHi), pill, kCenter, kCenter);

    const RectF track(x + 16.0f, y + 35.0f, w - 32.0f, 3.0f);
    sliderTrack_[slider] = track;
    addHit(RectF(track.X - 8.0f, y + 22.0f, track.Width + 16.0f, 28.0f), Hit::Slider, slider);
    fillRound(g, track, 1.5f, C(pal_.borderHi));
    const float t = sliderAnim_[slider];
    if (t > 0.002f) fillRound(g, RectF(track.X, track.Y, track.Width * t, track.Height), 1.5f, C(pal_.accent));
    const float kx = track.X + track.Width * t;
    const float ky = track.Y + track.Height * 0.5f;
    const float kr = 6.0f + hv * 1.5f;
    if (hv > 0.01f) {
        Gdiplus::SolidBrush halo(C(pal_.accent, 45.0f * hv));
        g.FillEllipse(&halo, kx - kr - 5.0f, ky - kr - 5.0f, (kr + 5.0f) * 2.0f, (kr + 5.0f) * 2.0f);
    }
    Gdiplus::SolidBrush knob(C(kWhite));
    g.FillEllipse(&knob, kx - kr, ky - kr, kr * 2.0f, kr * 2.0f);
    Gdiplus::Pen ring(C(pal_.accent), 2.0f);
    g.DrawEllipse(&ring, kx - kr + 1.0f, ky - kr + 1.0f, kr * 2.0f - 2.0f, kr * 2.0f - 2.0f);
    return y + SLIDER_H;
}

float ControlPanel::keybindRow(G& g, float x, float y, float w, const wchar_t* label, const wchar_t* desc, int kb) {
    const bool hasDesc = desc && *desc;
    text(g, label, fLabel_.get(), C(mix(pal_.text, pal_.muted, 0.1f)), RectF(x + 16.0f, hasDesc ? y + 5.0f : y + 7.0f, 280.0f, hasDesc ? 18.0f : 30.0f));
    if (hasDesc) text(g, desc, fSmall_.get(), C(pal_.dim), RectF(x + 16.0f, y + 23.0f, 300.0f, 15.0f));

    const RectF clr(x + w - 16.0f - 30.0f, y + 7.0f, 30.0f, 30.0f);
    const RectF btn(clr.X - 8.0f - 160.0f, y + 7.0f, 160.0f, 30.0f);
    const bool lis = listening_ == kb;
    const float hv = hov(Hit::Keybind, kb);
    addHit(btn, Hit::Keybind, kb);
    fillRound(g, btn, 6.0f, C(mix(pal_.field, pal_.cardHi, hv * 0.6f)));
    if (lis) {
        const float pulse = 0.5f + 0.5f * std::sin(time_ * 7.0f);
        strokeRound(g, btn, 6.0f, C(pal_.accent, 140.0f + 115.0f * pulse), 1.4f);
        text(g, L"Press a key…", fValue_.get(), C(pal_.accentHi), btn, kCenter, kCenter);
    } else {
        strokeRound(g, btn, 6.0f, C(mix(pal_.border, pal_.borderHi, hv)));
        const std::wstring kn = keyName(cfg_.keys[kb]);
        text(g, kn.c_str(), fValue_.get(), C(cfg_.keys[kb] ? pal_.text : pal_.dim), btn, kCenter, kCenter);
    }
    const float hc = hov(Hit::KeyClear, kb);
    addHit(clr, Hit::KeyClear, kb);
    fillRound(g, clr, 6.0f, C(mix(pal_.field, pal_.cardHi, hc)));
    strokeRound(g, clr, 6.0f, C(pal_.border));
    Gdiplus::Pen xp(C(mix(pal_.dim, pal_.text, hc)), 1.4f);
    xp.SetStartCap(Gdiplus::LineCapRound);
    xp.SetEndCap(Gdiplus::LineCapRound);
    const float cx = clr.X + 15.0f, cy = clr.Y + 15.0f;
    g.DrawLine(&xp, cx - 3.5f, cy - 3.5f, cx + 3.5f, cy + 3.5f);
    g.DrawLine(&xp, cx + 3.5f, cy - 3.5f, cx - 3.5f, cy + 3.5f);
    return y + 44.0f;
}

void ControlPanel::button(G& g, const RectF& r, Hit id, const wchar_t* label, int style) {
    addHit(r, id);
    const float hv = hov(id, 0);
    if (style == 2) {
        fillRound(g, r, 7.0f, C(mix(mix(pal_.field, pal_.danger, 0.16f), pal_.danger, hv * 0.5f)));
        strokeRound(g, r, 7.0f, C(pal_.danger, 150.0f + 100.0f * hv));
        text(g, label, fLabel_.get(), C(isLight(pal_) ? pal_.dangerText : mix(pal_.dangerText, kWhite, hv)), r, kCenter, kCenter);
    } else if (style == 1) {
        fillRound(g, r, 7.0f, C(mix(pal_.accent, pal_.accentHi, hv * 0.4f)));
        text(g, label, fLabel_.get(), C(pal_.onAccent), r, kCenter, kCenter);
    } else {
        fillRound(g, r, 7.0f, C(mix(pal_.field, pal_.cardHi, 0.4f + hv * 0.6f)));
        strokeRound(g, r, 7.0f, C(mix(pal_.border, pal_.borderHi, hv)));
        text(g, label, fLabel_.get(), C(mix(pal_.muted, pal_.text, 0.6f + hv * 0.4f)), r, kCenter, kCenter);
    }
}

void ControlPanel::icon(G& g, int ic, const RectF& r, const RGBf& c, float alpha) {
    const float s = (std::min)(r.Width, r.Height);
    const Gdiplus::Color cc = C(c, alpha);
    Gdiplus::Pen p(cc, 1.5f);
    p.SetStartCap(Gdiplus::LineCapRound);
    p.SetEndCap(Gdiplus::LineCapRound);
    p.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush b(cc);
    auto P = [&](float fx, float fy) { return PointF(r.X + r.Width * fx, r.Y + r.Height * fy); };
    auto circle = [&](float fx, float fy, float fr, bool fill) {
        const PointF c0 = P(fx, fy);
        const float rr = s * fr;
        if (fill) g.FillEllipse(&b, c0.X - rr, c0.Y - rr, rr * 2.0f, rr * 2.0f);
        else g.DrawEllipse(&p, c0.X - rr, c0.Y - rr, rr * 2.0f, rr * 2.0f);
    };
    switch (ic) {
        case IcEye:
            g.DrawBezier(&p, P(0.02f, 0.5f), P(0.28f, 0.12f), P(0.72f, 0.12f), P(0.98f, 0.5f));
            g.DrawBezier(&p, P(0.02f, 0.5f), P(0.28f, 0.88f), P(0.72f, 0.88f), P(0.98f, 0.5f));
            circle(0.5f, 0.5f, 0.15f, false);
            break;
        case IcCrosshair:
            circle(0.5f, 0.5f, 0.32f, false);
            g.DrawLine(&p, P(0.5f, 0.0f), P(0.5f, 0.28f));
            g.DrawLine(&p, P(0.5f, 0.72f), P(0.5f, 1.0f));
            g.DrawLine(&p, P(0.0f, 0.5f), P(0.28f, 0.5f));
            g.DrawLine(&p, P(0.72f, 0.5f), P(1.0f, 0.5f));
            circle(0.5f, 0.5f, 0.05f, true);
            break;
        case IcRadar:
            circle(0.5f, 0.5f, 0.45f, false);
            circle(0.5f, 0.5f, 0.22f, false);
            g.DrawLine(&p, P(0.5f, 0.5f), P(0.84f, 0.2f));
            circle(0.68f, 0.66f, 0.06f, true);
            break;
        case IcCrystal: {
            PointF pts[5] = {P(0.5f, 0.0f), P(0.8f, 0.26f), P(0.8f, 1.0f), P(0.2f, 1.0f), P(0.2f, 0.26f)};
            g.DrawPolygon(&p, pts, 5);
            g.DrawLine(&p, P(0.5f, 0.0f), P(0.5f, 1.0f));
            break;
        }
        case IcSliders:
            g.DrawLine(&p, P(0.0f, 0.2f), P(1.0f, 0.2f));
            g.DrawLine(&p, P(0.0f, 0.5f), P(1.0f, 0.5f));
            g.DrawLine(&p, P(0.0f, 0.8f), P(1.0f, 0.8f));
            circle(0.3f, 0.2f, 0.1f, true);
            circle(0.7f, 0.5f, 0.1f, true);
            circle(0.42f, 0.8f, 0.1f, true);
            break;
        case IcPulse: {
            PointF pts[6] = {P(0.0f, 0.55f), P(0.26f, 0.55f), P(0.38f, 0.18f), P(0.56f, 0.86f), P(0.68f, 0.55f), P(1.0f, 0.55f)};
            g.DrawLines(&p, pts, 6);
            break;
        }
        case IcAim:
            circle(0.5f, 0.5f, 0.42f, false);
            g.DrawLine(&p, P(0.5f, 0.02f), P(0.5f, 0.30f));
            g.DrawLine(&p, P(0.5f, 0.70f), P(0.5f, 0.98f));
            g.DrawLine(&p, P(0.02f, 0.5f), P(0.30f, 0.5f));
            g.DrawLine(&p, P(0.70f, 0.5f), P(0.98f, 0.5f));
            circle(0.5f, 0.5f, 0.12f, true);
            break;
    }
}

// A miniature, settings-accurate mock of what the overlay draws.
void ControlPanel::paintPreview(G& g, const RectF& r) {
    const float glow = cfg_.sliders[SlGlow];
    const float th = cfg_.sliders[SlThickness];
    const RGBf main = pal_.hostile;
    const RGBf limb = mix(main, kWhite, 0.25f);
    const RGBf shadow = kEspShadow;
    const float master = cfg_.overlayEnabled ? 1.0f : 0.25f;

    const float cx = r.X + r.Width * 0.5f;
    const float boxH = r.Height * 0.62f;
    const float boxW = boxH * 0.42f;
    const float T = r.Y + r.Height * 0.18f;
    const float B = T + boxH;
    const float L = cx - boxW * 0.5f;
    const float R = cx + boxW * 0.5f;

    // Ground shadow
    Gdiplus::SolidBrush gs(C(kBlack, 70.0f));
    g.FillEllipse(&gs, cx - boxW * 0.6f, B - 4.0f, boxW * 1.2f, 10.0f);

    auto P = [&](float fx, float fy) { return PointF(L + boxW * fx, T + boxH * fy); };
    const PointF head = P(0.5f, 0.10f), neck = P(0.5f, 0.21f), chest = P(0.5f, 0.36f), pelvis = P(0.5f, 0.55f);
    const PointF ls = P(0.20f, 0.25f), le = P(0.10f, 0.42f), lh = P(0.14f, 0.57f);
    const PointF rs = P(0.80f, 0.25f), re = P(0.92f, 0.40f), rh = P(0.88f, 0.55f);
    const PointF lhip = P(0.38f, 0.56f), lk = P(0.34f, 0.77f), lf = P(0.30f, 0.98f);
    const PointF rhip = P(0.62f, 0.56f), rk = P(0.66f, 0.77f), rf = P(0.70f, 0.98f);
    const PointF bones[][2] = {{head, neck}, {neck, chest}, {chest, pelvis}, {neck, ls}, {ls, le}, {le, lh},
                               {neck, rs}, {rs, re}, {re, rh}, {pelvis, lhip}, {lhip, lk}, {lk, lf},
                               {pelvis, rhip}, {rhip, rk}, {rk, rf}};

    // Body silhouette (always, dim) so the preview reads as a person
    {
        Gdiplus::Pen body(C(pal_.borderHi, 255.0f), boxW * 0.16f);
        body.SetStartCap(Gdiplus::LineCapRound);
        body.SetEndCap(Gdiplus::LineCapRound);
        for (const auto& b : bones) g.DrawLine(&body, b[0], b[1]);
        Gdiplus::SolidBrush hb(C(pal_.borderHi));
        const float hr = boxW * 0.15f;
        g.FillEllipse(&hb, head.X - hr, head.Y - hr * 0.6f, hr * 2.0f, hr * 2.0f);
    }

    if (cfg_.toggles[TgSnaplines]) {
        Gdiplus::Pen sp(C(main, 150.0f * master), (std::max)(1.0f, th - 0.25f));
        g.DrawLine(&sp, cx, r.Y + r.Height, cx, B);
    }
    if (cfg_.toggles[TgPartBoxes]) {
        Gdiplus::Pen pp(C(main, 120.0f * master), 1.0f);
        g.DrawRectangle(&pp, L + boxW * 0.33f, T, boxW * 0.34f, boxH * 0.18f);
        g.DrawRectangle(&pp, L + boxW * 0.24f, T + boxH * 0.2f, boxW * 0.52f, boxH * 0.36f);
        g.DrawRectangle(&pp, L + boxW * 0.02f, T + boxH * 0.22f, boxW * 0.18f, boxH * 0.38f);
        g.DrawRectangle(&pp, L + boxW * 0.80f, T + boxH * 0.22f, boxW * 0.18f, boxH * 0.38f);
        g.DrawRectangle(&pp, L + boxW * 0.24f, T + boxH * 0.56f, boxW * 0.22f, boxH * 0.44f);
        g.DrawRectangle(&pp, L + boxW * 0.54f, T + boxH * 0.56f, boxW * 0.22f, boxH * 0.44f);
    }
    if (cfg_.toggles[TgSkeleton]) {
        Gdiplus::Pen under(C(shadow, 170.0f * master), th + 2.0f);
        under.SetStartCap(Gdiplus::LineCapRound);
        under.SetEndCap(Gdiplus::LineCapRound);
        Gdiplus::Pen core(C(limb, 240.0f * master), th);
        core.SetStartCap(Gdiplus::LineCapRound);
        core.SetEndCap(Gdiplus::LineCapRound);
        for (const auto& b : bones) g.DrawLine(&under, b[0], b[1]);
        for (const auto& b : bones) g.DrawLine(&core, b[0], b[1]);
        const float hr = boxW * 0.11f;
        g.DrawEllipse(&core, head.X - hr, head.Y - hr, hr * 2.0f, hr * 2.0f);
    }
    if (cfg_.toggles[TgBoxes]) {
        GraphicsPath p;
        if (cfg_.toggles[TgCornerBoxes]) {
            const float cl = boxW * 0.25f, ch = boxH * 0.16f;
            p.StartFigure(); p.AddLine(L, T + ch, L, T); p.AddLine(L, T, L + cl, T);
            p.StartFigure(); p.AddLine(R - cl, T, R, T); p.AddLine(R, T, R, T + ch);
            p.StartFigure(); p.AddLine(L, B - ch, L, B); p.AddLine(L, B, L + cl, B);
            p.StartFigure(); p.AddLine(R - cl, B, R, B); p.AddLine(R, B, R, B - ch);
        } else {
            p.AddRectangle(RectF(L, T, boxW, boxH));
        }
        glowPath(g, p, main, 110.0f * glow * contentAlpha_ * master, 2.0f + th);
        Gdiplus::Pen dark(C(shadow, 170.0f * master), th + 2.0f);
        g.DrawPath(&dark, &p);
        Gdiplus::Pen pen(C(main, 250.0f * master), th);
        g.DrawPath(&pen, &p);
    }
    if (cfg_.toggles[TgHpBars]) {
        const float hp = 0.3f + 0.7f * (0.5f + 0.5f * std::cos(time_ * 0.8f));
        const float bw = 1.5f + th;
        const float bx = L - bw - 4.0f;
        Gdiplus::SolidBrush back(C(shadow, 200.0f));
        g.FillRectangle(&back, bx - 1.0f, T - 1.0f, bw + 2.0f, boxH + 2.0f);
        const RGBf hc = hp > 0.6f ? mix(pal_.warn, pal_.good, (hp - 0.6f) / 0.4f) : (hp > 0.3f ? mix(pal_.danger, pal_.warn, (hp - 0.3f) / 0.3f) : pal_.danger);
        Gdiplus::SolidBrush fb(C(hc, 255.0f * master));
        g.FillRectangle(&fb, bx, B - boxH * hp, bw, boxH * hp);
    }
    float nameBottom = T - 3.0f;
    if (cfg_.toggles[TgHeadMarker]) {
        const float s = 7.0f;
        const float my = T - 6.0f - s + std::sin(time_ * 2.4f) * 1.2f;
        const float spin = std::cos(time_ * 2.0f);
        const float wf = 0.3f + 0.7f * std::fabs(spin);
        PointF lf2[3] = {PointF(cx, my - s), PointF(cx - s * 0.62f * wf, my), PointF(cx, my + s)};
        PointF rf2[3] = {PointF(cx, my - s), PointF(cx + s * 0.62f * wf, my), PointF(cx, my + s)};
        Gdiplus::SolidBrush lb(C(spin >= 0.0f ? pal_.accentHi : pal_.accent));
        Gdiplus::SolidBrush rb(C(spin >= 0.0f ? pal_.accent : pal_.accentHi));
        g.FillPolygon(&lb, lf2, 3);
        g.FillPolygon(&rb, rf2, 3);
        nameBottom = my - s - 3.0f;
    }
    if (cfg_.toggles[TgNames]) {
        const float nw = textWidth(g, L"Striker", fEspName_.get());
        const RectF nr(cx - nw * 0.5f - 4.0f, nameBottom - 16.0f, nw + 8.0f, 16.0f);
        fillRound(g, nr, 3.0f, C(shadow, 150.0f));
        text(g, L"Striker", fEspName_.get(), C(mix(main, kWhite, 0.45f)), nr, kCenter, kCenter);
    }
    if (cfg_.toggles[TgDistance]) {
        const float dw = textWidth(g, L"24 m", fEspInfo_.get());
        const RectF dr(cx - dw * 0.5f - 4.0f, B + 4.0f, dw + 8.0f, 14.0f);
        fillRound(g, dr, 3.0f, C(shadow, 130.0f));
        text(g, L"24 m", fEspInfo_.get(), C(kEspInk, 220.0f), dr, kCenter, kCenter);
    }
}

// ---------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------

void ControlPanel::pageVisuals(G& g) {
    paintHeader(g, kPageTitles[0], L"PLAYER OVERLAY");

    const RectF l(CX0, CT, COLW, PB - CT);
    card(g, l, L"ESP ELEMENTS");
    const std::wstring kOverlay = keyName(cfg_.keys[KbOverlay]);
    const std::wstring kSnap = keyName(cfg_.keys[KbSnaplines]);
    const std::wstring kHp = keyName(cfg_.keys[KbHpBars]);
    float y = l.Y + 46.0f;
    y = checkRow(g, l.X, y, l.Width, L"Enabled", -1, cfg_.keys[KbOverlay] ? kOverlay.c_str() : nullptr);
    y = checkRow(g, l.X, y, l.Width, L"Boxes", TgBoxes);
    y = checkRow(g, l.X, y, l.Width, L"Corner boxes", TgCornerBoxes);
    y = checkRow(g, l.X, y, l.Width, L"Names", TgNames);
    y = checkRow(g, l.X, y, l.Width, L"Distance", TgDistance);
    y = checkRow(g, l.X, y, l.Width, L"Health bars", TgHpBars, cfg_.keys[KbHpBars] ? kHp.c_str() : nullptr);
    y = checkRow(g, l.X, y, l.Width, L"Skeleton", TgSkeleton);
    y = checkRow(g, l.X, y, l.Width, L"Hitbox cages", TgPartBoxes);
    y = checkRow(g, l.X, y, l.Width, L"Head marker", TgHeadMarker);
    y = checkRow(g, l.X, y, l.Width, L"Snaplines", TgSnaplines, cfg_.keys[KbSnaplines] ? kSnap.c_str() : nullptr);
    y += 6.0f;
    wchar_t dv[32];
    if (cfg_.sliders[SlMaxDistance] >= 299.5f) std::swprintf(dv, 32, L"Unlimited");
    else std::swprintf(dv, 32, L"%.0f m", cfg_.sliders[SlMaxDistance]);
    sliderRow(g, l.X, y, l.Width, L"Maximum distance", SlMaxDistance, dv);

    const RectF r(COL2X, CT, COLW, PB - CT);
    card(g, r, L"LAYOUT PREVIEW");
    paintPreview(g, RectF(r.X + 16.0f, r.Y + 56.0f, r.Width - 32.0f, r.Height - 56.0f - 86.0f));

    Gdiplus::Pen div(C(pal_.border), 1.0f);
    const float ly = r.Y + r.Height - 72.0f;
    g.DrawLine(&div, r.X + 16.0f, ly, r.X + r.Width - 16.0f, ly);
    struct Legend { const wchar_t* name; RGBf c; };
    const Legend lg[3] = {{L"BOTS", pal_.hostile}, {L"DUMMIES", pal_.dummy}, {L"BARRELS", pal_.prop}};
    const float cw = (r.Width - 32.0f - 20.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        const float x = r.X + 16.0f + static_cast<float>(i) * (cw + 10.0f);
        text(g, spaced(lg[i].name).c_str(), fSub_.get(), C(pal_.dim), RectF(x, ly + 12.0f, cw, 14.0f), kCenter, kCenter);
        fillRound(g, RectF(x, ly + 34.0f, cw, 16.0f), 4.0f, C(lg[i].c));
    }
}

void ControlPanel::pageCombat(G& g) {
    paintHeader(g, kPageTitles[1], L"AIM ASSISTANCE");

    // Left column — TARGETING
    const RectF l(CX0, CT, COLW, 46.0f + 2.0f * ROW_H + 2.0f * 44.0f + 3.0f * SLIDER_H + 8.0f);
    card(g, l, L"TARGETING");
    float y = l.Y + 46.0f;
    y = checkRow(g, l.X, y, l.Width, L"Enabled", TgAimEnable);
    y = keybindRow(g, l.X, y, l.Width, L"Hold key", nullptr, KbAimHold);
    y = keybindRow(g, l.X, y, l.Width, L"Second key", nullptr, KbAimHold2);
    wchar_t v[32];
    std::swprintf(v, 32, L"%.1f", cfg_.sliders[SlAimSmooth]);
    y = sliderRow(g, l.X, y, l.Width, L"Smooth", SlAimSmooth, v);
    std::swprintf(v, 32, L"%.1f deg", cfg_.sliders[SlAimFov]);
    y = sliderRow(g, l.X, y, l.Width, L"Radius", SlAimFov, v);
    std::swprintf(v, 32, L"%.0f ms", cfg_.sliders[SlAimPredict]);
    y = sliderRow(g, l.X, y, l.Width, L"Predict", SlAimPredict, v);
    checkRow(g, l.X, y, l.Width, L"Show FOV", TgAimShowFov);

    // Right column top — TARGET BONE
    const RectF r(COL2X, CT, COLW, 46.0f + 46.0f);
    card(g, r, L"TARGET BONE");
    text(g, L"Hitbox", fLabel_.get(), C(mix(pal_.text, pal_.muted, 0.1f)), RectF(r.X + 16.0f, r.Y + 52.0f, 120.0f, 30.0f));
    const RectF field(r.X + r.Width * 0.40f, r.Y + 52.0f, r.Width * 0.60f - 16.0f, 30.0f);
    addHit(field, Hit::BoneCycle, 0);
    const float bh = hov(Hit::BoneCycle, 0);
    fillRound(g, field, 6.0f, C(mix(pal_.field, pal_.cardHi, bh * 0.6f)));
    strokeRound(g, field, 6.0f, C(mix(pal_.border, pal_.borderHi, bh)));
    text(g, aimBoneName(cfg_.aimBone), fValue_.get(), C(pal_.text), RectF(field.X + 12.0f, field.Y, field.Width - 34.0f, field.Height));
    {
        Gdiplus::Pen chev(C(mix(pal_.muted, pal_.text, bh)), 1.6f);
        chev.SetStartCap(Gdiplus::LineCapRound);
        chev.SetEndCap(Gdiplus::LineCapRound);
        const float chx = field.X + field.Width - 16.0f, chy = field.Y + field.Height * 0.5f;
        g.DrawLine(&chev, chx - 4.0f, chy - 2.5f, chx, chy + 2.5f);
        g.DrawLine(&chev, chx + 4.0f, chy - 2.5f, chx, chy + 2.5f);
    }

    // Right column bottom — TARGET FILTERS
    const RectF fc(COL2X, r.Y + r.Height + 14.0f, COLW, 46.0f + 4.0f * ROW_H + 10.0f);
    card(g, fc, L"TARGET FILTERS");
    y = fc.Y + 46.0f;
    y = checkRow(g, fc.X, y, fc.Width, L"Ignore knocked", TgAimIgnoreKnocked);
    y = checkRow(g, fc.X, y, fc.Width, L"Ignore civilians", TgAimIgnoreCivilians);
    y = checkRow(g, fc.X, y, fc.Width, L"Visible only", TgAimVisibleOnly);
    checkRow(g, fc.X, y, fc.Width, L"Ignore clan member", TgAimIgnoreClan);
}

void ControlPanel::pageTargets(G& g) {
    paintHeader(g, kPageTitles[2], L"WHO GETS HIGHLIGHTED");

    std::wstring note = keyName(cfg_.keys[KbFilter]);
    note += L" cycles";
    const RectF f(CX0, CT, COLW, 46.0f + 3.0f * ROW_H + 36.0f);
    card(g, f, L"FILTER", cfg_.keys[KbFilter] ? note.c_str() : nullptr);
    float y = f.Y + 46.0f;
    y = radioRow(g, f.X, y, f.Width, L"Bots and dummies", 0);
    y = radioRow(g, f.X, y, f.Width, L"Bots only", 1);
    y = radioRow(g, f.X, y, f.Width, L"Everything, including barrels", 2);
    text(g, L"Training dummies are the static targets on the range.", fSmall_.get(), C(pal_.dim), RectF(f.X + 16.0f, y + 4.0f, f.Width - 32.0f, 18.0f), kNear, kCenter, true);

    const RectF b(CX0, f.Y + f.Height + 14.0f, COLW, 46.0f + 3.0f * ROW_H + 10.0f);
    card(g, b, L"BEHAVIOUR");
    y = b.Y + 46.0f;
    y = checkRow(g, b.X, y, b.Width, L"Fade distant targets", TgDistanceFade);
    y = checkRow(g, b.X, y, b.Width, L"Hide when tabbed out", TgAutoHide);
    checkRow(g, b.X, y, b.Width, L"Status badge (top left)", TgHud);

    const RectF c(COL2X, CT, COLW, 46.0f + 5.0f * 38.0f + 10.0f);
    card(g, c, L"IN VIEW", L"live");
    struct Row { const wchar_t* name; int value; RGBf color; };
    const Row rows[4] = {
        {L"Bots", tel_.bots, pal_.hostile},
        {L"Dummies", tel_.dummies, pal_.dummy},
        {L"Barrels", tel_.props, pal_.prop},
        {L"Entities read", tel_.total, pal_.muted},
    };
    y = c.Y + 46.0f;
    Gdiplus::Pen sep(C(pal_.border), 1.0f);
    for (int i = 0; i < 4; ++i) {
        fillRound(g, RectF(c.X + 16.0f, y + 13.0f, 8.0f, 8.0f), 2.0f, C(rows[i].color));
        text(g, rows[i].name, fLabel_.get(), C(pal_.text), RectF(c.X + 32.0f, y, 160.0f, 34.0f));
        wchar_t v[16];
        std::swprintf(v, 16, L"%d", rows[i].value);
        text(g, v, fValue_.get(), C(pal_.text), RectF(c.X + c.Width - 96.0f, y, 80.0f, 34.0f), kFar, kCenter);
        y += 38.0f;
        g.DrawLine(&sep, c.X + 16.0f, y - 2.0f, c.X + c.Width - 16.0f, y - 2.0f);
    }
    text(g, L"Link", fLabel_.get(), C(pal_.text), RectF(c.X + 32.0f, y, 160.0f, 34.0f));
    fillRound(g, RectF(c.X + 16.0f, y + 13.0f, 8.0f, 8.0f), 4.0f, C(tel_.connected ? pal_.good : pal_.warn));
    text(g, tel_.connected ? L"connected" : L"waiting", fValue_.get(), C(tel_.connected ? pal_.good : pal_.warn), RectF(c.X + c.Width - 136.0f, y, 120.0f, 34.0f), kFar, kCenter);
}

void ControlPanel::pageRadar(G& g) {
    paintHeader(g, kPageTitles[3], L"MINIMAP OVERLAY");

    const RectF l(CX0, CT, COLW, 46.0f + 4.0f * ROW_H + 3.0f * SLIDER_H + 14.0f);
    card(g, l, L"RADAR");
    float y = l.Y + 46.0f;
    y = checkRow(g, l.X, y, l.Width, L"Enabled", TgRadar);
    y = checkRow(g, l.X, y, l.Width, L"Show bots", TgRadarBots);
    y = checkRow(g, l.X, y, l.Width, L"Show dummies", TgRadarDummies);
    y = checkRow(g, l.X, y, l.Width, L"Show barrels", TgRadarProps);
    y += 6.0f;
    wchar_t v[32];
    std::swprintf(v, 32, L"%.0f m", cfg_.sliders[SlRadarRange]);
    y = sliderRow(g, l.X, y, l.Width, L"Range", SlRadarRange, v);
    std::swprintf(v, 32, L"%.0f px", cfg_.sliders[SlRadarSize]);
    y = sliderRow(g, l.X, y, l.Width, L"Size", SlRadarSize, v);
    std::swprintf(v, 32, L"%.0f%%", cfg_.sliders[SlRadarAlpha] * 100.0f);
    sliderRow(g, l.X, y, l.Width, L"Opacity", SlRadarAlpha, v);

    const RectF r(COL2X, CT, COLW, l.Height);
    card(g, r, L"LIVE PREVIEW", tel_.connected ? L"from the game" : L"waiting for game");
    const float rad = (std::min)(r.Width - 60.0f, r.Height - 46.0f - 40.0f) * 0.5f;
    RadarStyle st;
    st.range = cfg_.sliders[SlRadarRange];
    st.alpha = (cfg_.toggles[TgRadar] ? cfg_.sliders[SlRadarAlpha] : 0.3f) * contentAlpha_;
    st.bots = cfg_.toggles[TgRadarBots];
    st.dummies = cfg_.toggles[TgRadarDummies];
    st.props = cfg_.toggles[TgRadarProps];
    st.fovDeg = tel_.cam.valid ? tel_.cam.fov : 100.0f; // the game reports horizontal FOV
    st.time = time_;
    drawRadar(g, r.X + r.Width * 0.5f, r.Y + 46.0f + (r.Height - 46.0f) * 0.5f, rad, pal_, tel_.blips, st, fSmall_.get());
}

void ControlPanel::pageStyle(G& g) {
    paintHeader(g, kPageTitles[4], L"APPEARANCE & RENDERING");

    const bool light = cfg_.light;
    const float tw = (COLW - 32.0f - 16.0f) / 3.0f;
    const float th = 76.0f;
    const RectF l(CX0, CT, COLW, 48.0f + 36.0f + 40.0f + 3.0f * th + 16.0f + 16.0f);
    card(g, l, L"APPEARANCE", light ? L"White" : L"Black");

    // White / Black segmented control with a sliding thumb
    const RectF seg(l.X + 16.0f, l.Y + 50.0f, l.Width - 32.0f, 36.0f);
    fillRound(g, seg, 8.0f, C(pal_.field));
    strokeRound(g, seg, 8.0f, C(pal_.border));
    const float half = (seg.Width - 6.0f) * 0.5f;
    const RectF thumb(seg.X + 3.0f + (1.0f - smooth(modeAnim_)) * half, seg.Y + 3.0f, half, seg.Height - 6.0f);
    fillRound(g, thumb, 6.0f, C(pal_.card));
    strokeRound(g, thumb, 6.0f, C(pal_.borderHi));
    for (int m = 0; m < 2; ++m) {
        const int value = m == 0 ? 1 : 0; // left = White (light = 1), right = Black
        const RectF hr(seg.X + 3.0f + static_cast<float>(m) * half, seg.Y + 3.0f, half, seg.Height - 6.0f);
        addHit(hr, Hit::Mode, value);
        const float hv = hov(Hit::Mode, value);
        const float sel = value == 1 ? modeAnim_ : 1.0f - modeAnim_;
        const wchar_t* label = value == 1 ? L"White" : L"Black";
        const float lw = textWidth(g, label, fLabel_.get());
        const float sx = hr.X + (hr.Width - (14.0f + 8.0f + lw)) * 0.5f;
        const float sy = hr.Y + hr.Height * 0.5f - 7.0f;
        Gdiplus::SolidBrush sw(C(value == 1 ? kWhite : rgb(17, 18, 23)));
        g.FillEllipse(&sw, sx, sy, 14.0f, 14.0f);
        Gdiplus::Pen swp(C(pal_.borderHi), 1.0f);
        g.DrawEllipse(&swp, sx, sy, 14.0f, 14.0f);
        text(g, label, fLabel_.get(), C(mix(pal_.muted, pal_.text, (std::max)(sel, hv * 0.7f))), RectF(sx + 22.0f, hr.Y, lw + 6.0f, hr.Height));
    }

    // Accent tiles
    const float ay = seg.Y + seg.Height + 14.0f;
    text(g, spaced(L"ACCENT").c_str(), fSub_.get(), C(pal_.dim), RectF(l.X + 18.0f, ay, 120.0f, 16.0f));
    text(g, kThemes[cfg_.theme].name, fSmall_.get(), C(pal_.dim), RectF(l.X + l.Width - 176.0f, ay, 160.0f, 16.0f), kFar, kCenter, true);
    for (int i = 0; i < kThemeCount; ++i) {
        const int cx = i % 3, cy = i / 3;
        const RectF t(l.X + 16.0f + static_cast<float>(cx) * (tw + 8.0f), ay + 26.0f + static_cast<float>(cy) * (th + 8.0f), tw, th);
        addHit(t, Hit::Theme, i);
        const float hv = hov(Hit::Theme, i);
        const float sel = themeAnim_[i];
        const RGBf ta = themeAccent(kThemes[i], light);
        fillRound(g, t, 8.0f, C(mix(pal_.field, pal_.cardHi, hv * 0.8f)));
        strokeRound(g, t, 8.0f, C(mix(mix(pal_.border, pal_.borderHi, hv), ta, sel)), 1.0f + sel * 0.6f);
        drawCrystalMark(g, RectF(t.X + tw * 0.5f - 13.0f, t.Y + 10.0f, 26.0f, 31.0f), ta, 255.0f * contentAlpha_);
        text(g, kThemes[i].name, fSmall_.get(), C(mix(pal_.muted, pal_.text, (std::max)(sel, hv))), RectF(t.X + 2.0f, t.Y + 48.0f, t.Width - 4.0f, 20.0f), kCenter, kCenter, true);
        if (sel > 0.01f) {
            const float s2 = 6.0f * sel;
            fillRound(g, RectF(t.X + t.Width - 12.0f - s2 * 0.5f, t.Y + 10.0f - s2 * 0.5f, s2, s2), 1.5f, C(ta));
        }
    }

    const RectF r(COL2X, CT, COLW, 46.0f + 3.0f * SLIDER_H + 12.0f);
    card(g, r, L"RENDERING");
    float y = r.Y + 48.0f;
    wchar_t v[32];
    std::swprintf(v, 32, L"%.0f%%", cfg_.sliders[SlGlow] * 100.0f);
    y = sliderRow(g, r.X, y, r.Width, L"Glow", SlGlow, v);
    std::swprintf(v, 32, L"%.2f px", cfg_.sliders[SlThickness]);
    y = sliderRow(g, r.X, y, r.Width, L"Line weight", SlThickness, v);
    std::swprintf(v, 32, L"%.0f%%", cfg_.sliders[SlTextSize] * 100.0f);
    sliderRow(g, r.X, y, r.Width, L"Text size", SlTextSize, v);
}

void ControlPanel::pageSettings(G& g) {
    paintHeader(g, kPageTitles[5], L"MENU & CONTROLS");

    struct Bind { int kb; const wchar_t* label; const wchar_t* desc; };
    static const Bind binds[KbCount] = {
        {KbMenu,      L"Menu",                L"Show or hide this menu"},
        {KbMenuAlt,   L"Menu (secondary)",    L"Optional second menu key"},
        {KbOverlay,   L"Toggle overlay",      L"Turns all drawing on or off"},
        {KbSnaplines, L"Toggle snaplines",    L""},
        {KbFilter,    L"Cycle target filter", L""},
        {KbHpBars,    L"Toggle health bars",  L""},
        {KbUnload,    L"Unload Quartz",       L"Closes Quartz completely"},
    };
    const RectF k(CX0, CT, CW, 46.0f + static_cast<float>(KbCount) * 44.0f + 6.0f);
    card(g, k, L"KEYBINDS", L"click a key, then press the new one  ·  Esc cancels");
    float y = k.Y + 44.0f;
    for (const Bind& b : binds) y = keybindRow(g, k.X, y, k.Width, b.label, b.desc, b.kb);

    const RectF s(CX0, k.Y + k.Height + 14.0f, CW, PB - (k.Y + k.Height + 14.0f));
    card(g, s, L"SESSION", L"settings save to Quartz.ini automatically");
    const float by = s.Y + 50.0f;
    button(g, RectF(s.X + 16.0f, by, 150.0f, 32.0f), Hit::BtnReset, L"Reset to defaults", 0);
    button(g, RectF(s.X + 176.0f, by, 120.0f, 32.0f), Hit::BtnHide, L"Hide menu", 0);
    button(g, RectF(s.X + s.Width - 16.0f - 140.0f, by, 140.0f, 32.0f), Hit::BtnQuit, L"Unload Quartz", 2);
}

void ControlPanel::pageSystem(G& g) {
    paintHeader(g, kPageTitles[6], L"LIVE TELEMETRY");

    struct Tile { const wchar_t* label; wchar_t value[24]; RGBf c; };
    Tile tiles[4] = {
        {L"OVERLAY FPS", {}, pal_.accent},
        {L"BOTS", {}, pal_.hostile},
        {L"DUMMIES", {}, pal_.dummy},
        {L"ENTITIES", {}, pal_.muted},
    };
    std::swprintf(tiles[0].value, 24, L"%.0f", tel_.fps);
    std::swprintf(tiles[1].value, 24, L"%d", tel_.bots);
    std::swprintf(tiles[2].value, 24, L"%d", tel_.dummies);
    std::swprintf(tiles[3].value, 24, L"%d", tel_.total);
    const float tw = (CW - 30.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        const RectF r(CX0 + static_cast<float>(i) * (tw + 10.0f), CT, tw, 72.0f);
        fillRound(g, r, 10.0f, C(pal_.card));
        strokeRound(g, r, 10.0f, C(pal_.border));
        fillRound(g, RectF(r.X + r.Width - 20.0f, r.Y + 14.0f, 6.0f, 6.0f), 1.5f, C(tiles[i].c));
        text(g, tiles[i].value, fStat_.get(), C(pal_.text), RectF(r.X + 14.0f, r.Y + 6.0f, r.Width - 30.0f, 38.0f));
        text(g, spaced(tiles[i].label).c_str(), fSub_.get(), C(pal_.dim), RectF(r.X + 15.0f, r.Y + 46.0f, r.Width - 20.0f, 16.0f));
    }

    // FPS graph
    const float y2 = CT + 84.0f;
    const RectF gc(CX0, y2, CW * 0.6f, 180.0f);
    wchar_t stats[64] = L"";
    float mn = 1e9f, mx = 0.0f, sum = 0.0f;
    const int n = tel_.fpsCount;
    for (int i = 0; i < n; ++i) {
        const float v = tel_.fpsHistory[(tel_.fpsHead - n + i + kFpsHistory) % kFpsHistory];
        if (v > 0.5f) mn = (std::min)(mn, v);
        mx = (std::max)(mx, v);
        sum += v;
    }
    if (mn > 1e8f) mn = 0.0f;
    if (n > 0) std::swprintf(stats, 64, L"min %.0f  ·  avg %.0f  ·  max %.0f", mn, sum / static_cast<float>(n), mx);
    card(g, gc, L"OVERLAY FPS", stats);
    const RectF ga(gc.X + 16.0f, gc.Y + 52.0f, gc.Width - 32.0f, gc.Height - 66.0f);
    Gdiplus::Pen grid(C(pal_.border), 1.0f);
    for (int i = 0; i <= 3; ++i) {
        const float gy = ga.Y + ga.Height * static_cast<float>(i) / 3.0f;
        g.DrawLine(&grid, ga.X, gy, ga.X + ga.Width, gy);
    }
    if (n > 1) {
        const float hi = (std::max)(30.0f, mx * 1.15f);
        PointF pts[kFpsHistory];
        for (int i = 0; i < n; ++i) {
            const float v = tel_.fpsHistory[(tel_.fpsHead - n + i + kFpsHistory) % kFpsHistory];
            pts[i] = PointF(ga.X + ga.Width * static_cast<float>(i + (kFpsHistory - n)) / static_cast<float>(kFpsHistory - 1),
                            ga.Y + ga.Height * (1.0f - clamp01(v / hi)));
        }
        GraphicsPath area;
        area.AddLines(pts, n);
        area.AddLine(pts[n - 1], PointF(pts[n - 1].X, ga.Y + ga.Height));
        area.AddLine(PointF(pts[n - 1].X, ga.Y + ga.Height), PointF(pts[0].X, ga.Y + ga.Height));
        area.CloseFigure();
        Gdiplus::SolidBrush ab(C(pal_.accent, 28.0f));
        g.FillPath(&ab, &area);
        Gdiplus::Pen lp(C(pal_.accent), 1.6f);
        lp.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawLines(&lp, pts, n);
        Gdiplus::SolidBrush hd(C(pal_.accentHi));
        g.FillEllipse(&hd, pts[n - 1].X - 2.5f, pts[n - 1].Y - 2.5f, 5.0f, 5.0f);
    } else {
        text(g, L"collecting samples…", fSmall_.get(), C(pal_.dim), ga, kCenter, kCenter);
    }

    // Camera
    const RectF cc(gc.X + gc.Width + 14.0f, y2, CW - gc.Width - 14.0f, 180.0f);
    card(g, cc, L"CAMERA");
    wchar_t vpos[48], vang[48], vfov[24], vview[32];
    const wchar_t* focus = tel_.focus == 0 ? L"waiting" : (tel_.focus == 1 ? L"no window" : (tel_.focus == 2 ? L"in game" : L"tabbed out"));
    if (tel_.cam.valid) {
        std::swprintf(vpos, 48, L"%.1f, %.1f, %.1f", tel_.cam.position.x, tel_.cam.position.y, tel_.cam.position.z);
        float yawW = std::fmod(tel_.cam.yaw, 360.0f);
        if (yawW < 0.0f) yawW += 360.0f;
        float pitchW = std::fmod(tel_.cam.pitch + 180.0f, 360.0f);
        if (pitchW < 0.0f) pitchW += 360.0f;
        std::swprintf(vang, 48, L"%.0f° / %.0f°", yawW, pitchW - 180.0f);
        std::swprintf(vfov, 24, L"%.0f°", tel_.cam.fov);
    } else {
        std::swprintf(vpos, 48, L"—");
        std::swprintf(vang, 48, L"—");
        std::swprintf(vfov, 24, L"—");
    }
    std::swprintf(vview, 32, L"%d × %d", tel_.viewW, tel_.viewH);
    const wchar_t* labels[5] = {L"Position", L"Yaw / pitch", L"FOV", L"Viewport", L"Focus"};
    const wchar_t* values[5] = {vpos, vang, vfov, vview, focus};
    float y = cc.Y + 46.0f;
    for (int i = 0; i < 5; ++i) {
        text(g, labels[i], fSmall_.get(), C(pal_.dim), RectF(cc.X + 16.0f, y, 90.0f, 24.0f));
        text(g, values[i], fMono_.get(), C(pal_.text), RectF(cc.X + 96.0f, y, cc.Width - 112.0f, 24.0f), kFar, kCenter, true);
        y += 25.0f;
    }

    // Process
    const RectF pc(CX0, y2 + 192.0f, CW, 46.0f + 3.0f * 23.0f + 10.0f);
    card(g, pc, L"PROCESS");
    wchar_t vpid[32];
    if (tel_.connected) std::swprintf(vpid, 32, L"%lu", static_cast<unsigned long>(tel_.pid));
    else std::swprintf(vpid, 32, L"—");
    const std::wstring ini = iniPath();
    const wchar_t* pl[3] = {L"Target", L"Process ID", L"Config file"};
    const wchar_t* pv[3] = {L"ModArenaShooter.exe", vpid, ini.c_str()};
    y = pc.Y + 44.0f;
    for (int i = 0; i < 3; ++i) {
        text(g, pl[i], fSmall_.get(), C(pal_.dim), RectF(pc.X + 16.0f, y, 110.0f, 22.0f));
        text(g, pv[i], fMono_.get(), C(pal_.text), RectF(pc.X + 130.0f, y, pc.Width - 146.0f, 22.0f), kFar, kCenter, true);
        y += 23.0f;
    }
}
