// Quartz loader — the game library window shown when Quartz.exe starts.
//
// Flow: a short boot animation (crystal + dual spinner), then the library: a light-themed
// showcase with one game card (inset 3D cover art, status/version pills, specs row and an
// ink-black LAUNCH / ATTACH button). Launch starts ModArenaShooter.exe (or attaches immediately
// if it is already running), waits for its window, then fades out into the Quartz overlay.
//
// Same rendering approach as the menu: a frameless per-pixel-alpha layered window painted with
// GDI+ into a DIB section; static chrome is cached, everything else is immediate-mode.

#include "Loader.h"
#include "Shared.h"
#include "Theme.h"
#include "UiKit.h"

#include <windowsx.h>
#include <commdlg.h>
#include <objidl.h>
#include <tlhelp32.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

using namespace quartz;
using namespace quartz::ui;

namespace {

// ---------------------------------------------------------------------------------------------
// Game description
// ---------------------------------------------------------------------------------------------

constexpr int kCoverResourceId = 201; // RCDATA in Quartz.rc
constexpr const wchar_t* kGameExe = L"ModArenaShooter.exe";
constexpr const wchar_t* kGameTitle = L"MOD ARENA SHOOTER";
constexpr const wchar_t* kGameBlurb = L"Third-person arena sandbox with bot waves, five weapons, and parkour.";
constexpr const wchar_t* kGameVersion = L"0.1.0"; // ProjectSettings bundleVersion (override: GameVersion= in Quartz.ini)
constexpr const wchar_t* kIniSection = L"Quartz";

// ---------------------------------------------------------------------------------------------
// Logical (96-DPI) geometry
// ---------------------------------------------------------------------------------------------

constexpr float W = 740.0f;
constexpr float H = 602.0f;
constexpr float M = 26.0f;      // shadow margin around the panel
constexpr float RAD = 16.0f;
constexpr float TOPBAR = 56.0f;
constexpr float FOOTER = 64.0f;
constexpr float CARD_W = 356.0f;
constexpr float CARD_H = 382.0f;
constexpr float CARD_X = (W - CARD_W) * 0.5f;
constexpr float CARD_Y = 138.0f;
constexpr float CARD_R = 16.0f;
constexpr float ART_PAD = 10.0f;
constexpr float ART_H = 178.0f;
constexpr float ART_R = 10.0f;
constexpr float BOOT_TIME = 1.15f; // seconds of boot animation before the library shows

enum class Hit : int { None = 0, Close, Minimize, Card, Primary, Locate, Count };
enum class State { Boot, Idle, Launching, Launched, Closing };

// ---------------------------------------------------------------------------------------------
// Light studio palette (white surfaces + obsidian ink + crystal accent)
// ---------------------------------------------------------------------------------------------

struct LightPalette {
    RGBf accent, accentSoft, accentDeep;
    RGBf ink, inkSoft, muted, dim;
    RGBf canvas, surface, surfaceAlt, chip;
    RGBf border, borderHi;
    RGBf good, warn, danger;
};

LightPalette buildLightPalette(const ThemeDef& t) {
    LightPalette p{};
    p.accent     = t.accent;
    p.accentSoft = mix(t.accent, kWhite, 0.88f);
    p.accentDeep = mix(t.accent, kBlack, 0.16f);
    p.ink        = rgb(17, 18, 23);
    p.inkSoft    = rgb(40, 43, 52);
    p.muted      = rgb(92, 97, 110);
    p.dim        = rgb(138, 144, 158);
    p.canvas     = mix(rgb(245, 246, 250), t.accent, 0.015f);
    p.surface    = rgb(255, 255, 255);
    p.surfaceAlt = rgb(248, 249, 252);
    p.chip       = rgb(241, 243, 248);
    p.border     = rgb(225, 228, 236);
    p.borderHi   = rgb(202, 207, 219);
    p.good       = rgb(22, 163, 74);
    p.warn       = rgb(217, 119, 6);
    p.danger     = rgb(225, 45, 68);
    return p;
}

// ---------------------------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------------------------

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

std::wstring exeDir() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf, n);
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
}

std::wstring dirOf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
}

std::wstring baseName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

bool fileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring fullPath(const std::wstring& p) {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH, buf, nullptr);
    return (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : p;
}

DWORD findProcess(const std::wstring& exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName.c_str()) == 0) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

struct WindowProbe {
    DWORD pid;
    bool found;
};

BOOL CALLBACK probeWindow(HWND hwnd, LPARAM lp) {
    auto* probe = reinterpret_cast<WindowProbe*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == probe->pid && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
        probe->found = true;
        return FALSE;
    }
    return TRUE;
}

bool processHasWindow(DWORD pid) {
    WindowProbe probe{pid, false};
    EnumWindows(probeWindow, reinterpret_cast<LPARAM>(&probe));
    return probe.found;
}

unsigned long long dirSize(const std::wstring& dir, int depth = 0) {
    if (depth > 12) return 0;
    unsigned long long total = 0;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (std::wcscmp(fd.cFileName, L".") == 0 || std::wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (std::wcsstr(fd.cFileName, L"DontShipItWithYourGame")) continue; // Unity debug backup folder
            total += dirSize(dir + fd.cFileName + L"\\", depth + 1);
        } else {
            total += (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return total;
}

std::wstring formatSize(unsigned long long bytes) {
    wchar_t buf[32];
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb >= 1024.0) std::swprintf(buf, 32, L"%.2f GB", mb / 1024.0);
    else std::swprintf(buf, 32, L"%.1f MB", mb);
    return buf;
}

// Copy a decoded image into a plain PARGB bitmap so it no longer depends on its file/stream.
std::unique_ptr<Gdiplus::Bitmap> detachImage(Gdiplus::Bitmap* src) {
    if (!src) return nullptr;
    if (src->GetLastStatus() != Gdiplus::Ok || src->GetWidth() == 0 || src->GetHeight() == 0) {
        delete src;
        return nullptr;
    }
    const INT w = static_cast<INT>(src->GetWidth());
    const INT h = static_cast<INT>(src->GetHeight());
    auto out = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppPARGB);
    {
        Gdiplus::Graphics g(out.get());
        g.DrawImage(src, 0, 0, w, h);
    }
    delete src;
    return out;
}

std::unique_ptr<Gdiplus::Bitmap> loadResourceImage(int id) {
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!res) return nullptr;
    const DWORD size = SizeofResource(mod, res);
    HGLOBAL loaded = LoadResource(mod, res);
    const void* data = loaded ? LockResource(loaded) : nullptr;
    if (!data || size == 0) return nullptr;

    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!mem) return nullptr;
    void* dst = GlobalLock(mem);
    if (!dst) {
        GlobalFree(mem);
        return nullptr;
    }
    std::memcpy(dst, data, size);
    GlobalUnlock(mem);

    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(mem, TRUE, &stream) != S_OK) {
        GlobalFree(mem);
        return nullptr;
    }
    auto img = detachImage(Gdiplus::Bitmap::FromStream(stream));
    stream->Release();
    return img;
}

std::unique_ptr<Gdiplus::Bitmap> loadCoverImage() {
    // A file next to Quartz.exe overrides the built-in art (drop in a real screenshot).
    const std::wstring dir = exeDir();
    for (const wchar_t* name : {L"QuartzCover.png", L"QuartzCover.jpg"}) {
        const std::wstring p = dir + name;
        if (fileExists(p)) {
            if (auto img = detachImage(Gdiplus::Bitmap::FromFile(p.c_str()))) return img;
        }
    }
    return loadResourceImage(kCoverResourceId);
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

// Wide, soft elliptical glow made of many faint stacked ellipses (enough steps to avoid banding).
void ellipseGlow(Gdiplus::Graphics& g, float cx, float cy, float rx, float ry, const RGBf& c, float alpha, int steps = 28) {
    for (int i = 0; i < steps; ++i) {
        const float k = 1.0f - static_cast<float>(i) / static_cast<float>(steps);
        Gdiplus::SolidBrush b(col(c, alpha / static_cast<float>(steps)));
        g.FillEllipse(&b, cx - rx * k, cy - ry * k, rx * 2.0f * k, ry * 2.0f * k);
    }
}

// ---------------------------------------------------------------------------------------------
// Loader window
// ---------------------------------------------------------------------------------------------

class Loader {
public:
    LoaderResult run();

private:
    using G = Gdiplus::Graphics;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT msg, WPARAM wParam, LPARAM lParam);

    // State
    void refreshGame();
    void primaryAction();
    void locateGame();
    void beginClose(LoaderResult r);
    void tick(float dt);

    // Input
    Hit hitTest(float x, float y) const;
    void addHit(const RectF& r, Hit id);
    bool logicalFromScreen(POINT pt, float& x, float& y) const;

    // Rendering
    void createFonts();
    void ensureBuffer(int w, int h);
    void releaseBuffer();
    void renderStatic(int pw, int ph);
    void buildCoverCache();
    void paint();
    void paintTopBar(G& g);
    void paintBoot(G& g, float a);
    void paintLibrary(G& g, float slide);
    void paintCard(G& g, const RectF& card);
    void paintPrimaryButton(G& g, const RectF& r);
    void paintFooter(G& g);
    void windowButton(G& g, const RectF& r, Hit id, bool close);
    void spinner(G& g, float cx, float cy, float r, float w, const RGBf& c, float alpha, float speed);
    Gdiplus::Color C(const RGBf& c, float alpha = 255.0f) const { return col(c, alpha * la_); }
    float& hov(Hit id) { return hover_[static_cast<int>(id)]; }

    int physW() const { return static_cast<int>(std::ceil((W + 2.0f * M) * dpi_)); }
    int physH() const { return static_cast<int>(std::ceil((H + 2.0f * M) * dpi_)); }

    // Window
    HWND hwnd_ = nullptr;
    HICON iconBig_ = nullptr;
    HICON iconSmall_ = nullptr;
    float dpi_ = 1.0f;
    bool done_ = false;
    LoaderResult result_ = LoaderResult::Quit;

    // Game
    std::wstring gamePath_;
    std::wstring gameVersion_ = kGameVersion;
    std::wstring sizeText_;
    bool gameFound_ = false;
    bool running_ = false;
    DWORD runningPid_ = 0;
    HANDLE child_ = nullptr;
    DWORD childPid_ = 0;
    std::wstring error_;

    // Flow / animation
    State state_ = State::Boot;
    float time_ = 0.0f;
    float stateTime_ = 0.0f;
    float alpha_ = 0.0f;
    float la_ = 1.0f; // alpha multiplier for the library layer
    float nextPoll_ = 0.0f;
    float hover_[static_cast<int>(Hit::Count)]{};
    Hit hoverId_ = Hit::None;
    Hit pressId_ = Hit::None;
    bool trackingLeave_ = false;
    LARGE_INTEGER qpcFreq_{};
    LARGE_INTEGER qpcLast_{};
    LightPalette pal_{};
    int theme_ = 0;

    struct HitRegion {
        RectF r;
        Hit id;
    };
    std::vector<HitRegion> hits_;

    // Surfaces
    HDC dc_ = nullptr;
    HBITMAP bmp_ = nullptr;
    HBITMAP oldBmp_ = nullptr;
    void* bits_ = nullptr;
    int bufW_ = 0;
    int bufH_ = 0;
    std::unique_ptr<Gdiplus::Bitmap> static_;
    std::unique_ptr<Gdiplus::Bitmap> coverSrc_;
    std::unique_ptr<Gdiplus::Bitmap> cover_;
    bool staticStale_ = true;

    // Fonts
    std::unique_ptr<Gdiplus::Font> fWord_, fCaps_, fTitle_, fSub_, fBadge_, fCardTitle_, fBody_, fMono_,
        fButton_, fFootTitle_, fRing_, fChip_;
};

// ---------------------------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------------------------

LoaderResult Loader::run() {
    QueryPerformanceFrequency(&qpcFreq_);
    QueryPerformanceCounter(&qpcLast_);

    Settings cfg;
    loadSettings(cfg);
    theme_ = cfg.theme;
    pal_ = buildLightPalette(kThemes[theme_]);

    refreshGame();
    coverSrc_ = loadCoverImage();
    createFonts();

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"QuartzLoaderClass";
    RegisterClassExW(&wc);

    // Centre on the monitor under the cursor.
    POINT cur{};
    GetCursorPos(&cur);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{0, 0, 1920, 1080};
    if (GetMonitorInfoW(MonitorFromPoint(cur, MONITOR_DEFAULTTOPRIMARY), &mi)) work = mi.rcWork;

    dpi_ = static_cast<float>(queryDpi(nullptr)) / 96.0f;
    int pw = physW(), ph = physH();
    int x = work.left + ((work.right - work.left) - pw) / 2;
    int y = work.top + ((work.bottom - work.top) - ph) / 2;

    hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_APPWINDOW, wc.lpszClassName, L"Quartz",
                            WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, x, y, pw, ph, nullptr, nullptr, hInst, this);
    if (!hwnd_) return LoaderResult::Launch; // no window: don't block the overlay

    const float realDpi = static_cast<float>(queryDpi(hwnd_)) / 96.0f;
    if (std::fabs(realDpi - dpi_) > 0.01f) {
        dpi_ = realDpi;
        pw = physW();
        ph = physH();
        x = work.left + ((work.right - work.left) - pw) / 2;
        y = work.top + ((work.bottom - work.top) - ph) / 2;
        SetWindowPos(hwnd_, nullptr, x, y, pw, ph, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    iconBig_ = makeCrystalIcon(GetSystemMetrics(SM_CXICON), pal_.accent);
    iconSmall_ = makeCrystalIcon(GetSystemMetrics(SM_CXSMICON), pal_.accent);
    if (iconBig_) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(iconBig_));
    if (iconSmall_) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(iconSmall_));

    paint(); // first frame (fully transparent) before showing, so nothing flashes
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);

    while (!done_) {
        MsgWaitForMultipleObjectsEx(0, nullptr, 14, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                done_ = true;
                result_ = LoaderResult::Quit;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (done_) break;

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const float dt = std::clamp(static_cast<float>(static_cast<double>(now.QuadPart - qpcLast_.QuadPart) /
                                                       static_cast<double>(qpcFreq_.QuadPart)), 0.0f, 0.1f);
        qpcLast_ = now;
        tick(dt);
        if (!done_ && !IsIconic(hwnd_)) paint();
    }

    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    UnregisterClassW(wc.lpszClassName, hInst);
    releaseBuffer();
    static_.reset();
    cover_.reset();
    coverSrc_.reset();
    if (iconBig_) DestroyIcon(iconBig_);
    if (iconSmall_) DestroyIcon(iconSmall_);
    if (child_) CloseHandle(child_);
    return result_;
}

void Loader::refreshGame() {
    const std::wstring ini = iniPath();
    wchar_t buf[MAX_PATH]{};
    GetPrivateProfileStringW(kIniSection, L"GamePath", L"", buf, MAX_PATH, ini.c_str());
    std::wstring custom = buf;

    std::vector<std::wstring> candidates;
    if (!custom.empty()) candidates.push_back(custom);
    const std::wstring dir = exeDir();
    candidates.push_back(dir + L"Build\\" + kGameExe);
    candidates.push_back(dir + kGameExe);
    candidates.push_back(dir + L"..\\Build\\" + kGameExe);

    gameFound_ = false;
    gamePath_.clear();
    for (const auto& c : candidates) {
        if (fileExists(c)) {
            gamePath_ = fullPath(c);
            gameFound_ = true;
            break;
        }
    }

    wchar_t ver[64]{};
    GetPrivateProfileStringW(kIniSection, L"GameVersion", kGameVersion, ver, 64, ini.c_str());
    gameVersion_ = ver[0] ? ver : kGameVersion;

    sizeText_ = gameFound_ ? formatSize(dirSize(dirOf(gamePath_))) : L"Not installed";
    runningPid_ = findProcess(gameFound_ ? baseName(gamePath_) : kGameExe);
    running_ = runningPid_ != 0;
    cover_.reset();
}

void Loader::beginClose(LoaderResult r) {
    if (state_ == State::Closing) return;
    result_ = r;
    state_ = State::Closing;
    stateTime_ = 0.0f;
}

void Loader::primaryAction() {
    if (state_ != State::Idle) return;
    error_.clear();

    if (!gameFound_) {
        locateGame();
        return;
    }

    runningPid_ = findProcess(baseName(gamePath_));
    running_ = runningPid_ != 0;
    if (running_) { // already up: just attach
        state_ = State::Launched;
        stateTime_ = 0.0f;
        return;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + gamePath_ + L"\"";
    const std::wstring cwd = dirOf(gamePath_);
    if (!CreateProcessW(gamePath_.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) {
        wchar_t msg[96];
        std::swprintf(msg, 96, L"Couldn't start the game (error %lu)", static_cast<unsigned long>(GetLastError()));
        error_ = msg;
        return;
    }
    CloseHandle(pi.hThread);
    if (child_) CloseHandle(child_);
    child_ = pi.hProcess;
    childPid_ = pi.dwProcessId;
    state_ = State::Launching;
    stateTime_ = 0.0f;
}

void Loader::locateGame() {
    wchar_t file[MAX_PATH]{};
    if (gameFound_) std::wcsncpy(file, gamePath_.c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Mod Arena Shooter (ModArenaShooter.exe)\0ModArenaShooter.exe\0Programs (*.exe)\0*.exe\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Locate ModArenaShooter.exe";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        WritePrivateProfileStringW(kIniSection, L"GamePath", file, iniPath().c_str());
        refreshGame();
        error_.clear();
    }
}

void Loader::tick(float dt) {
    time_ += dt;
    stateTime_ += dt;

    if (state_ == State::Closing) {
        alpha_ -= dt / 0.22f;
        if (alpha_ <= 0.0f) {
            alpha_ = 0.0f;
            done_ = true;
        }
    } else {
        alpha_ = (std::min)(1.0f, alpha_ + dt / 0.24f);
    }

    if (state_ == State::Boot && time_ >= BOOT_TIME) {
        state_ = State::Idle;
        stateTime_ = 0.0f;
    }

    if (time_ >= nextPoll_ && state_ != State::Closing) {
        nextPoll_ = time_ + 0.75f;
        runningPid_ = findProcess(gameFound_ ? baseName(gamePath_) : kGameExe);
        running_ = runningPid_ != 0;
    }

    if (state_ == State::Launching) {
        DWORD code = STILL_ACTIVE;
        if (child_ && GetExitCodeProcess(child_, &code) && code != STILL_ACTIVE) {
            wchar_t msg[96];
            std::swprintf(msg, 96, L"The game closed during startup (code %lu)", static_cast<unsigned long>(code));
            error_ = msg;
            state_ = State::Idle;
            stateTime_ = 0.0f;
        } else if (processHasWindow(childPid_) && stateTime_ > 0.6f) {
            state_ = State::Launched;
            stateTime_ = 0.0f;
        } else if (stateTime_ > 30.0f) {
            error_ = L"The game is taking too long to open";
            state_ = State::Idle;
            stateTime_ = 0.0f;
        }
    } else if (state_ == State::Launched && stateTime_ > 0.85f) {
        beginClose(LoaderResult::Launch);
    }

    for (int i = 1; i < static_cast<int>(Hit::Count); ++i) {
        const Hit id = static_cast<Hit>(i);
        bool on = hoverId_ == id;
        if (id == Hit::Card) on = hoverId_ == Hit::Card || hoverId_ == Hit::Primary;
        hover_[i] = approach(hover_[i], on ? 1.0f : 0.0f, 16.0f, dt);
    }
}

// ---------------------------------------------------------------------------------------------
// Window procedure / input
// ---------------------------------------------------------------------------------------------

LRESULT CALLBACK Loader::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    auto* self = reinterpret_cast<Loader*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    return self->handle(msg, wParam, lParam);
}

bool Loader::logicalFromScreen(POINT pt, float& x, float& y) const {
    if (!hwnd_ || !ScreenToClient(hwnd_, &pt)) return false;
    x = static_cast<float>(pt.x) / dpi_ - M;
    y = static_cast<float>(pt.y) / dpi_ - M;
    return true;
}

Hit Loader::hitTest(float x, float y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (hit(it->r, x, y)) return it->id;
    }
    return Hit::None;
}

void Loader::addHit(const RectF& r, Hit id) {
    hits_.push_back({r, id});
}

LRESULT Loader::handle(UINT msg, WPARAM wParam, LPARAM lParam) {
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
                if (x < 0.0f || y < 0.0f || x > W || y > H) return HTTRANSPARENT;
                if (hitTest(x, y) == Hit::None) return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            float x = 0.0f, y = 0.0f;
            logical(x, y);
            hoverId_ = hitTest(x, y);
            if (!trackingLeave_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
                trackingLeave_ = TrackMouseEvent(&tme) != FALSE;
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingLeave_ = false;
            hoverId_ = Hit::None;
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT &&
                (hoverId_ == Hit::Primary || hoverId_ == Hit::Locate || hoverId_ == Hit::Close || hoverId_ == Hit::Minimize)) {
                const bool busy = hoverId_ == Hit::Primary && (state_ == State::Launching || state_ == State::Launched);
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(busy ? 32650 /* IDC_APPSTARTING */ : 32649 /* IDC_HAND */)));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            float x = 0.0f, y = 0.0f;
            logical(x, y);
            pressId_ = hitTest(x, y);
            SetCapture(hwnd_);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (GetCapture() == hwnd_) ReleaseCapture();
            float x = 0.0f, y = 0.0f;
            logical(x, y);
            const Hit up = hitTest(x, y);
            const Hit pressed = pressId_;
            pressId_ = Hit::None;
            if (up != pressed) return 0;
            switch (up) {
                case Hit::Close:    beginClose(LoaderResult::Quit); break;
                case Hit::Minimize: ShowWindow(hwnd_, SW_MINIMIZE); break;
                case Hit::Primary:  primaryAction(); break;
                case Hit::Locate:   if (state_ == State::Idle) locateGame(); break;
                default: break;
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) beginClose(LoaderResult::Quit);
            else if (wParam == VK_RETURN || wParam == VK_SPACE) primaryAction();
            return 0;
        case WM_DPICHANGED: {
            dpi_ = static_cast<float>(HIWORD(wParam)) / 96.0f;
            const RECT* r = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, physW(), physH(), SWP_NOZORDER | SWP_NOACTIVATE);
            staticStale_ = true;
            cover_.reset();
            return 0;
        }
        case WM_CLOSE:
            beginClose(LoaderResult::Quit);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------------------------
// Surfaces & caches
// ---------------------------------------------------------------------------------------------

void Loader::createFonts() {
    fWord_      = makeFont({L"Bahnschrift"}, 16.5f, Gdiplus::FontStyleBold);
    fCaps_      = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 10.0f, Gdiplus::FontStyleRegular);
    fTitle_     = makeFont({L"Bahnschrift", L"Segoe UI"}, 26.0f, Gdiplus::FontStyleBold);
    fSub_       = makeFont({L"Segoe UI"}, 12.5f, Gdiplus::FontStyleRegular);
    fBadge_     = makeFont({L"Cascadia Mono", L"Consolas"}, 10.0f, Gdiplus::FontStyleBold);
    fCardTitle_ = makeFont({L"Bahnschrift", L"Segoe UI"}, 19.5f, Gdiplus::FontStyleBold);
    fBody_      = makeFont({L"Segoe UI"}, 12.0f, Gdiplus::FontStyleRegular);
    fMono_      = makeFont({L"Cascadia Mono", L"Consolas"}, 10.5f, Gdiplus::FontStyleRegular);
    fButton_    = makeFont({L"Bahnschrift SemiBold", L"Bahnschrift", L"Segoe UI Semibold"}, 13.0f, Gdiplus::FontStyleRegular);
    fFootTitle_ = makeFont({L"Bahnschrift", L"Segoe UI"}, 14.0f, Gdiplus::FontStyleBold);
    fRing_      = makeFont({L"Segoe UI Semibold", L"Segoe UI"}, 16.0f, Gdiplus::FontStyleRegular);
    fChip_      = makeFont({L"Bahnschrift SemiBold", L"Segoe UI Semibold"}, 9.5f, Gdiplus::FontStyleRegular);
}

void Loader::ensureBuffer(int w, int h) {
    if (dc_ && bufW_ == w && bufH_ == h) return;
    releaseBuffer();
    HDC screen = GetDC(nullptr);
    dc_ = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    bmp_ = CreateDIBSection(dc_, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0);
    if (!bmp_) {
        DeleteDC(dc_);
        dc_ = nullptr;
        bits_ = nullptr;
        return;
    }
    oldBmp_ = static_cast<HBITMAP>(SelectObject(dc_, bmp_));
    bufW_ = w;
    bufH_ = h;
    staticStale_ = true;
}

void Loader::releaseBuffer() {
    if (dc_) {
        if (oldBmp_) SelectObject(dc_, oldBmp_);
        DeleteDC(dc_);
        dc_ = nullptr;
    }
    if (bmp_) {
        DeleteObject(bmp_);
        bmp_ = nullptr;
    }
    oldBmp_ = nullptr;
    bits_ = nullptr;
    bufW_ = bufH_ = 0;
}

void Loader::renderStatic(int pw, int ph) {
    static_ = std::make_unique<Gdiplus::Bitmap>(pw, ph, PixelFormat32bppPARGB);
    G g(static_.get());
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    g.ScaleTransform(dpi_, dpi_);
    g.TranslateTransform(M, M);

    const RectF panel(0.0f, 0.0f, W, H);

    // Soft airy ambient shadow around the white frame
    for (int i = 9; i >= 1; --i) {
        const float d = static_cast<float>(i) * 1.5f;
        RectF sr = inflate(panel, d);
        sr.Y += 4.0f;
        fillRound(g, sr, RAD + d, col(kBlack, 4.2f));
    }

    GraphicsPath pp;
    roundRect(pp, panel, RAD);
    Gdiplus::SolidBrush bg(col(pal_.canvas));
    g.FillPath(&bg, &pp);

    g.SetClip(&pp);

    // Subtle luminous white center & whisper-soft neutral/accent corner wash
    ellipseGlow(g, W * 0.5f, H * 0.48f, 380.0f, 270.0f, kWhite, 210.0f, 28);
    ellipseGlow(g, 40.0f, 36.0f, 280.0f, 200.0f, pal_.accent, 7.0f, 14);
    ellipseGlow(g, W - 30.0f, H - 36.0f, 270.0f, 190.0f, pal_.accent, 6.0f, 14);

    // Architectural micro dot-grid across the main stage
    {
        const float step = 22.0f;
        for (float gy = TOPBAR + 18.0f; gy < H - FOOTER - 12.0f; gy += step) {
            for (float gx = 20.0f; gx < W - 16.0f; gx += step) {
                const float dx = (gx - W * 0.5f) / (W * 0.5f);
                const float dy = (gy - H * 0.5f) / (H * 0.5f);
                const float fade = clamp01(1.0f - (dx * dx * 0.65f + dy * dy * 0.65f));
                if (fade > 0.05f) {
                    Gdiplus::SolidBrush db(col(pal_.ink, 20.0f * fade));
                    g.FillEllipse(&db, gx - 0.75f, gy - 0.75f, 1.5f, 1.5f);
                }
            }
        }
    }

    // Crisp white top bar and footer bar
    Gdiplus::SolidBrush topFill(col(pal_.surface, 245.0f));
    g.FillRectangle(&topFill, 0.0f, 0.0f, W, TOPBAR);
    Gdiplus::SolidBrush footFill(col(pal_.surface, 248.0f));
    g.FillRectangle(&footFill, 0.0f, H - FOOTER, W, FOOTER);

    g.ResetClip();

    // Crisp dividers + outer hairline border
    Gdiplus::Pen edge(col(pal_.border), 1.0f);
    g.DrawLine(&edge, 0.0f, TOPBAR, W, TOPBAR);
    g.DrawLine(&edge, 0.0f, H - FOOTER, W, H - FOOTER);
    strokeRound(g, panel, RAD, col(pal_.borderHi), 1.0f);

    // Top-left logo + V2 badge
    drawCrystalMark(g, RectF(20.0f, 13.0f, 26.0f, 29.0f), pal_.accent, 255.0f);
    text(g, spaced(L"QUARTZ").c_str(), fWord_.get(), col(pal_.ink), RectF(54.0f, 0.0f, 118.0f, TOPBAR));

    const RectF vPill(154.0f, 18.0f, 32.0f, 20.0f);
    fillRound(g, vPill, 5.0f, col(pal_.ink));
    text(g, L"V2", fChip_.get(), col(kWhite), vPill, kCenter, kCenter);

    Gdiplus::Pen sep(col(pal_.borderHi), 1.0f);
    g.DrawLine(&sep, 200.0f, 19.0f, 200.0f, TOPBAR - 19.0f);

    staticStale_ = false;
}

void Loader::buildCoverCache() {
    const float artW = CARD_W - ART_PAD * 2.0f;
    const int cw = (std::max)(1, static_cast<int>(std::lround(artW * dpi_)));
    const int ch = (std::max)(1, static_cast<int>(std::lround(ART_H * dpi_)));
    cover_ = std::make_unique<Gdiplus::Bitmap>(cw, ch, PixelFormat32bppPARGB);
    G g(cover_.get());
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    const float fw = static_cast<float>(cw);
    const float fh = static_cast<float>(ch);

    if (coverSrc_) {
        const float iw = static_cast<float>(coverSrc_->GetWidth());
        const float ih = static_cast<float>(coverSrc_->GetHeight());
        const float s = (std::max)(fw / iw, fh / ih);
        const float dw = iw * s, dh = ih * s;
        // Crop slightly toward the upper-middle so operator, jump pad & bots frame cleanly.
        g.DrawImage(coverSrc_.get(), RectF((fw - dw) * 0.5f, (fh - dh) * 0.25f, dw, dh));
    } else {
        const RGBf base = rgb(20, 22, 28);
        Gdiplus::LinearGradientBrush sky(RectF(0.0f, -1.0f, fw, fh + 2.0f), col(mix(base, pal_.accent, 0.14f)), col(base),
                                         Gdiplus::LinearGradientModeVertical);
        g.FillRectangle(&sky, 0.0f, 0.0f, fw, fh);
        ellipseGlow(g, fw * 0.5f, fh * 0.55f, fw * 0.45f, fh * 0.35f, pal_.accent, 90.0f);
        drawCrystalMark(g, RectF(fw * 0.36f, fh * 0.18f, fw * 0.28f, fh * 0.64f), pal_.accent, 235.0f);
    }

    // Subtle top vignette for floating badge legibility
    {
        const float y1 = fh * 0.32f;
        Gdiplus::LinearGradientBrush top(RectF(0.0f, -1.0f, fw, y1 + 2.0f), col(kBlack, 105.0f), col(kBlack, 0.0f),
                                         Gdiplus::LinearGradientModeVertical);
        g.FillRectangle(&top, 0.0f, 0.0f, fw, y1);
    }
    // Subtle bottom edge vignette
    {
        const float y0 = fh * 0.70f;
        Gdiplus::LinearGradientBrush bot(RectF(0.0f, y0 - 1.0f, fw, fh - y0 + 2.0f), col(kBlack, 0.0f), col(kBlack, 95.0f),
                                         Gdiplus::LinearGradientModeVertical);
        g.FillRectangle(&bot, 0.0f, y0, fw, fh - y0);
    }
}

// ---------------------------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------------------------

void Loader::paint() {
    if (!hwnd_) return;
    const int pw = physW(), ph = physH();
    ensureBuffer(pw, ph);
    if (!dc_ || !bits_) return;
    if (staticStale_ || !static_) renderStatic(pw, ph);
    if (!cover_) buildCoverCache();

    hits_.clear();
    {
        Gdiplus::Bitmap surface(pw, ph, pw * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits_));
        G g(&surface);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.DrawImage(static_.get(), 0, 0, pw, ph);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
        g.ScaleTransform(dpi_, dpi_);
        g.TranslateTransform(M, M);

        paintTopBar(g);

        const float bootA = 1.0f - smooth((time_ - (BOOT_TIME - 0.28f)) / 0.28f);
        if (bootA > 0.01f) paintBoot(g, bootA);

        const float libIn = smooth((time_ - (BOOT_TIME - 0.12f)) / 0.45f);
        if (libIn > 0.01f) {
            la_ = libIn;
            paintLibrary(g, (1.0f - easeOutCubic(libIn)) * 16.0f);
            paintFooter(g);
            la_ = 1.0f;
        }
        g.Flush(Gdiplus::FlushIntentionSync);
    }

    POINT src{0, 0};
    SIZE sz{pw, ph};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, clampByte(easeOutCubic(alpha_) * 255.0f), AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, nullptr, &sz, dc_, &src, 0, &blend, ULW_ALPHA);
}

void Loader::windowButton(G& g, const RectF& r, Hit id, bool close) {
    addHit(r, id);
    const float hv = hov(id);
    if (hv > 0.01f) {
        const RGBf bg = close ? pal_.danger : pal_.chip;
        fillRound(g, r, 7.0f, col(bg, (close ? 240.0f : 255.0f) * hv));
    }
    const RGBf stroke = close ? mix(pal_.muted, kWhite, hv) : mix(pal_.muted, pal_.ink, hv);
    Gdiplus::Pen p(col(stroke), 1.5f);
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
}

void Loader::spinner(G& g, float cx, float cy, float r, float w, const RGBf& c, float alpha, float speed) {
    Gdiplus::Pen track(col(c, alpha * 0.16f), w);
    g.DrawEllipse(&track, cx - r, cy - r, r * 2.0f, r * 2.0f);
    Gdiplus::Pen arc(col(c, alpha), w);
    arc.SetStartCap(Gdiplus::LineCapRound);
    arc.SetEndCap(Gdiplus::LineCapRound);
    const float start = std::fmod(time_ * 360.0f * speed, 360.0f);
    const float sweep = 70.0f + 50.0f * (0.5f + 0.5f * std::sin(time_ * 4.0f));
    g.DrawArc(&arc, cx - r, cy - r, r * 2.0f, r * 2.0f, start, sweep);
}

void Loader::paintTopBar(G& g) {
    RGBf sc = pal_.good;
    const wchar_t* label = L"READY";
    bool pulse = false;
    if (state_ == State::Boot) {
        sc = pal_.warn;
        label = L"INITIALIZING";
        pulse = true;
    } else if (state_ == State::Launching) {
        sc = pal_.warn;
        label = L"STARTING GAME";
        pulse = true;
    } else if (state_ == State::Launched || state_ == State::Closing) {
        sc = pal_.good;
        label = L"ATTACHING";
        pulse = true;
    } else if (running_) {
        label = L"GAME DETECTED";
    } else if (!gameFound_) {
        sc = pal_.warn;
        label = L"LOCATE GAME";
    }

    const std::wstring sl = spaced(label);
    const float tw = textWidth(g, sl.c_str(), fCaps_.get());
    const RectF pill(214.0f, 15.0f, tw + 34.0f, 26.0f);
    fillRound(g, pill, 13.0f, col(pal_.surfaceAlt));
    strokeRound(g, pill, 13.0f, col(pal_.border));

    const float dx = pill.X + 14.0f;
    const float dy = pill.Y + pill.Height * 0.5f;
    const float breathe = pulse ? 0.5f + 0.5f * std::sin(time_ * 6.0f) : 0.5f + 0.5f * std::sin(time_ * 2.0f);
    Gdiplus::SolidBrush halo(col(sc, 55.0f * breathe));
    g.FillEllipse(&halo, dx - 6.5f, dy - 6.5f, 13.0f, 13.0f);
    Gdiplus::SolidBrush dot(col(sc));
    g.FillEllipse(&dot, dx - 3.2f, dy - 3.2f, 6.4f, 6.4f);
    text(g, sl.c_str(), fCaps_.get(), col(pal_.inkSoft), RectF(pill.X + 24.0f, pill.Y, tw + 6.0f, pill.Height));

    windowButton(g, RectF(W - 82.0f, 14.0f, 30.0f, 28.0f), Hit::Minimize, false);
    windowButton(g, RectF(W - 46.0f, 14.0f, 30.0f, 28.0f), Hit::Close, true);
}

void Loader::paintBoot(G& g, float a) {
    const float cx = W * 0.5f;
    const float cy = (TOPBAR + (H - FOOTER)) * 0.5f - 16.0f;
    const float pop = easeOutCubic(time_ / 0.45f);
    const float s = 0.86f + 0.14f * pop;

    ellipseGlow(g, cx, cy, 110.0f * s, 100.0f * s, pal_.accent, 34.0f * a * pop);

    // Crisp white center medallion
    const float mr = 46.0f * s;
    Gdiplus::SolidBrush medBg(col(pal_.surface, 255.0f * a));
    g.FillEllipse(&medBg, cx - mr, cy - mr, mr * 2.0f, mr * 2.0f);
    Gdiplus::Pen medEdge(col(pal_.border, 255.0f * a), 1.0f);
    g.DrawEllipse(&medEdge, cx - mr, cy - mr, mr * 2.0f, mr * 2.0f);

    spinner(g, cx, cy, 54.0f * s, 2.6f, pal_.accent, 255.0f * a * pop, 1.1f);
    drawCrystalMark(g, RectF(cx - 22.0f * s, cy - 27.0f * s, 44.0f * s, 49.0f * s), pal_.accent, 255.0f * a * pop);

    // Progress bar + label
    const float bw = 186.0f;
    const RectF track(cx - bw * 0.5f, cy + 84.0f, bw, 4.0f);
    fillRound(g, track, 2.0f, col(pal_.border, 255.0f * a));
    const float p = easeOutCubic(time_ / (BOOT_TIME - 0.1f));
    const RectF bar(track.X, track.Y, (std::max)(4.0f, bw * p), 4.0f);
    fillRound(g, bar, 2.0f, col(pal_.ink, 255.0f * a));

    const int dots = static_cast<int>(time_ * 3.0f) % 4;
    std::wstring lbl = spaced(L"LOADING LIBRARY");
    for (int i = 0; i < 3; ++i) lbl += (i < dots) ? L" ." : L"  ";
    text(g, lbl.c_str(), fCaps_.get(), col(pal_.muted, 255.0f * a), RectF(cx - 150.0f, cy + 96.0f, 300.0f, 22.0f), kCenter, kCenter);
}

void Loader::paintLibrary(G& g, float slide) {
    // Heading
    text(g, L"Your Library", fTitle_.get(), C(pal_.ink), RectF(0.0f, 68.0f + slide * 0.4f, W, 34.0f), kCenter, kCenter);
    if (!error_.empty()) {
        const float tw = textWidth(g, error_.c_str(), fSub_.get());
        const RectF ep(W * 0.5f - tw * 0.5f - 14.0f, 104.0f + slide * 0.4f, tw + 28.0f, 24.0f);
        fillRound(g, ep, 12.0f, C(mix(pal_.danger, kWhite, 0.90f)));
        strokeRound(g, ep, 12.0f, C(mix(pal_.danger, kWhite, 0.65f)));
        text(g, error_.c_str(), fSub_.get(), C(pal_.danger), ep, kCenter, kCenter);
    } else {
        const wchar_t* sub = !gameFound_ ? L"1 supported game  \u00B7  Executable not located"
                             : (running_ ? L"1 game detected  \u00B7  Ready to attach Quartz"
                                         : L"1 game available  \u00B7  Launch with Quartz overlay");
        text(g, sub, fSub_.get(), C(pal_.muted), RectF(0.0f, 104.0f + slide * 0.4f, W, 22.0f), kCenter, kCenter);
    }

    const float lift = hov(Hit::Card) * 3.0f;
    const RectF card(CARD_X, CARD_Y + slide - lift, CARD_W, CARD_H);
    paintCard(g, card);
}

void Loader::paintCard(G& g, const RectF& card) {
    const float hv = hov(Hit::Card);
    const bool interactive = la_ > 0.6f;
    if (interactive) addHit(card, Hit::Card);

    // Crisp, tight light-mode elevation shadow + subtle accent glow on hover
    for (int i = 5; i >= 1; --i) {
        const float d = static_cast<float>(i) * 2.0f;
        RectF sr = inflate(card, d);
        sr.Y += 4.5f + hv * 2.5f;
        fillRound(g, sr, CARD_R + d, C(kBlack, 4.2f + hv * 2.0f));
    }
    if (hv > 0.01f) {
        ellipseGlow(g, card.X + card.Width * 0.5f, card.Y + card.Height - 6.0f, card.Width * 0.48f, 28.0f,
                    pal_.accent, 18.0f * hv * la_, 16);
    }

    // Pure white card shell
    GraphicsPath cp;
    roundRect(cp, card, CARD_R);
    Gdiplus::SolidBrush cbg(C(pal_.surface));
    g.FillPath(&cbg, &cp);

    // Inset dark cover artwork frame at top of card
    const RectF artRect(card.X + ART_PAD, card.Y + ART_PAD, card.Width - ART_PAD * 2.0f, ART_H);
    GraphicsPath ap;
    roundRect(ap, artRect, ART_R);
    {
        Gdiplus::SolidBrush artBg(C(rgb(18, 20, 26)));
        g.FillPath(&artBg, &ap);
    }
    if (cover_) {
        Gdiplus::GraphicsState st = g.Save();
        g.SetClip(&ap, Gdiplus::CombineModeIntersect);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        const float iw = static_cast<float>(cover_->GetWidth());
        const float ih = static_cast<float>(cover_->GetHeight());
        // Subtle zoom on hover
        const float zoom = hv * 4.0f;
        const RectF zoomed = inflate(artRect, zoom);
        if (la_ >= 0.999f) {
            g.DrawImage(cover_.get(), zoomed);
        } else {
            Gdiplus::ColorMatrix cm = {{{1, 0, 0, 0, 0}, {0, 1, 0, 0, 0}, {0, 0, 1, 0, 0}, {0, 0, 0, la_, 0}, {0, 0, 0, 0, 1}}};
            Gdiplus::ImageAttributes ia;
            ia.SetColorMatrix(&cm);
            g.DrawImage(cover_.get(), zoomed, 0.0f, 0.0f, iw, ih, Gdiplus::UnitPixel, &ia);
        }
        g.Restore(st);
    }
    strokeRound(g, artRect, ART_R, C(kBlack, 35.0f), 1.0f);

    // Floating pills inside artwork top corners
    const float badgePad = 10.0f;
    {
        std::wstring v = L"v" + gameVersion_;
        const float tw = textWidth(g, v.c_str(), fBadge_.get());
        const RectF pill(artRect.X + badgePad, artRect.Y + badgePad, tw + 16.0f, 22.0f);
        fillRound(g, pill, 6.0f, C(rgb(16, 17, 22), 205.0f));
        strokeRound(g, pill, 6.0f, C(kWhite, 38.0f));
        text(g, v.c_str(), fBadge_.get(), C(kWhite), pill, kCenter, kCenter);
    }
    {
        RGBf dc = pal_.accent;
        const wchar_t* st = L"AVAILABLE";
        if (!gameFound_) {
            dc = pal_.warn;
            st = L"MISSING";
        } else if (state_ == State::Launching) {
            dc = pal_.warn;
            st = L"STARTING";
        } else if (running_ || state_ == State::Launched || state_ == State::Closing) {
            dc = rgb(74, 222, 128);
            st = L"RUNNING";
        }
        const float tw = textWidth(g, st, fBadge_.get());
        const float w = tw + 30.0f;
        const RectF pill(artRect.X + artRect.Width - badgePad - w, artRect.Y + badgePad, w, 22.0f);
        fillRound(g, pill, 6.0f, C(rgb(16, 17, 22), 205.0f));
        strokeRound(g, pill, 6.0f, C(kWhite, 38.0f));
        const float dx = pill.X + 12.0f, dy = pill.Y + pill.Height * 0.5f;
        Gdiplus::SolidBrush halo(C(dc, 75.0f * (0.5f + 0.5f * std::sin(time_ * 3.0f))));
        g.FillEllipse(&halo, dx - 5.0f, dy - 5.0f, 10.0f, 10.0f);
        Gdiplus::SolidBrush dot(C(dc));
        g.FillEllipse(&dot, dx - 2.8f, dy - 2.8f, 5.6f, 5.6f);
        text(g, st, fBadge_.get(), C(kWhite), RectF(pill.X + 20.0f, pill.Y, tw + 4.0f, pill.Height), kNear, kCenter);
    }

    // Card outer border (sharpens toward ink + accent on hover)
    strokeRound(g, card, CARD_R, C(mix(pal_.border, mix(pal_.ink, pal_.accent, 0.35f), hv * 0.7f)), 1.0f);

    // Card body content (white background, crisp ink typography)
    const float x = card.X + 18.0f;
    const float w = card.Width - 36.0f;
    const float bodyTop = artRect.Y + artRect.Height + 14.0f;

    // Title + UNITY 6 tag pill
    const RectF tagPill(x + w - 58.0f, bodyTop + 2.0f, 58.0f, 20.0f);
    fillRound(g, tagPill, 5.0f, C(pal_.chip));
    strokeRound(g, tagPill, 5.0f, C(pal_.border));
    text(g, L"UNITY 6", fChip_.get(), C(pal_.inkSoft), tagPill, kCenter, kCenter);

    text(g, kGameTitle, fCardTitle_.get(), C(pal_.ink), RectF(x - 1.0f, bodyTop, w - 66.0f, 26.0f), kNear, kCenter, true);

    // Description
    {
        Gdiplus::StringFormat sf;
        sf.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
        Gdiplus::SolidBrush b(C(pal_.muted));
        g.DrawString(kGameBlurb, -1, fBody_.get(), RectF(x, bodyTop + 30.0f, w, 34.0f), &sf, &b);
    }

    // Metadata chips strip
    const float metaY = bodyTop + 72.0f;
    {
        auto drawChip = [&](float cx, const std::wstring& txt, const RGBf& bg, const RGBf& fg) -> float {
            const float cw = textWidth(g, txt.c_str(), fMono_.get()) + 16.0f;
            const RectF r(cx, metaY, cw, 22.0f);
            fillRound(g, r, 6.0f, C(bg));
            text(g, txt.c_str(), fMono_.get(), C(fg), r, kCenter, kCenter);
            return cw + 6.0f;
        };
        float cx = x;
        cx += drawChip(cx, sizeText_, pal_.chip, pal_.inkSoft);
        cx += drawChip(cx, L"Win64", pal_.chip, pal_.muted);
        if (running_ && runningPid_ != 0) {
            wchar_t pbuf[32];
            std::swprintf(pbuf, 32, L"PID %lu", static_cast<unsigned long>(runningPid_));
            drawChip(cx, pbuf, mix(pal_.good, kWhite, 0.88f), pal_.good);
        } else {
            drawChip(cx, L"External ESP", pal_.chip, pal_.muted);
        }
    }

    // Primary button at bottom of card
    const RectF btn(x, card.Y + card.Height - 18.0f - 44.0f, w, 44.0f);
    paintPrimaryButton(g, btn);
    if (interactive) addHit(btn, Hit::Primary);
}

void Loader::paintPrimaryButton(G& g, const RectF& r) {
    const float hv = hov(Hit::Primary);
    const bool pressed = pressId_ == Hit::Primary && hoverId_ == Hit::Primary;
    const bool busy = state_ == State::Launching;
    const bool done = state_ == State::Launched || (state_ == State::Closing && result_ == LoaderResult::Launch);

    // Obsidian black button in light theme, shifting slightly warmer/lighter on hover, emerald when launched
    RGBf top = mix(rgb(26, 28, 36), mix(rgb(36, 39, 50), pal_.accentDeep, 0.28f), hv);
    RGBf bot = mix(rgb(12, 13, 18), mix(rgb(22, 24, 32), pal_.accentDeep, 0.18f), hv);
    if (done) {
        top = mix(pal_.good, kWhite, 0.08f);
        bot = mix(pal_.good, kBlack, 0.16f);
    }
    if (pressed) {
        top = mix(top, kBlack, 0.18f);
        bot = mix(bot, kBlack, 0.18f);
    }

    const RectF btnRect = pressed ? RectF(r.X, r.Y + 1.0f, r.Width, r.Height) : r;
    const RGBf glowC = done ? pal_.good : mix(pal_.ink, pal_.accent, hv * 0.65f);

    // Subtle elevation shadow
    for (int i = 4; i >= 1; --i) {
        const float d = static_cast<float>(i) * 1.8f;
        RectF gr = inflate(btnRect, d);
        gr.Y += 3.0f;
        fillRound(g, gr, 10.0f + d, C(glowC, 8.0f + 8.0f * hv));
    }

    GraphicsPath bp;
    roundRect(bp, btnRect, 10.0f);
    Gdiplus::LinearGradientBrush fill(RectF(btnRect.X, btnRect.Y - 1.0f, btnRect.Width, btnRect.Height + 2.0f),
                                      C(top), C(bot), Gdiplus::LinearGradientModeVertical);
    g.FillPath(&fill, &bp);

    // Subtle crisp inner highlight + hover accent ring
    {
        Gdiplus::GraphicsState st = g.Save();
        g.SetClip(&bp, Gdiplus::CombineModeIntersect);
        Gdiplus::Pen hl(C(kWhite, 36.0f), 1.0f);
        g.DrawLine(&hl, btnRect.X + 10.0f, btnRect.Y + 0.5f, btnRect.X + btnRect.Width - 10.0f, btnRect.Y + 0.5f);
        g.Restore(st);
    }
    if (!done && hv > 0.02f) {
        strokeRound(g, btnRect, 10.0f, C(pal_.accent, 140.0f * hv), 1.2f);
    }

    // Content: icon + spaced caps
    const wchar_t* label = L"LAUNCH";
    if (!gameFound_) label = L"LOCATE GAME";
    else if (busy) label = L"STARTING";
    else if (done) label = L"LAUNCHED";
    else if (running_) label = L"ATTACH";
    const std::wstring sl = spaced(label);
    const float tw = textWidth(g, sl.c_str(), fButton_.get());
    const float iconW = 12.0f, gap = 12.0f;
    const float total = iconW + gap + tw;
    const float ix = btnRect.X + (btnRect.Width - total) * 0.5f;
    const float cy = btnRect.Y + btnRect.Height * 0.5f;
    const RGBf ink = kWhite;
    const RGBf iconCol = (!done && !busy && gameFound_) ? mix(kWhite, pal_.accent, 0.35f + 0.35f * hv) : kWhite;

    if (busy) {
        spinner(g, ix + iconW * 0.5f, cy, 6.0f, 2.0f, ink, 255.0f * la_, 1.4f);
    } else if (done) {
        Gdiplus::Pen p(C(ink), 2.2f);
        p.SetStartCap(Gdiplus::LineCapRound);
        p.SetEndCap(Gdiplus::LineCapRound);
        p.SetLineJoin(Gdiplus::LineJoinRound);
        PointF pts[3] = {PointF(ix, cy), PointF(ix + 4.0f, cy + 4.0f), PointF(ix + 12.0f, cy - 5.0f)};
        g.DrawLines(&p, pts, 3);
    } else if (!gameFound_) {
        Gdiplus::Pen p(C(ink), 1.6f);
        p.SetLineJoin(Gdiplus::LineJoinRound);
        GraphicsPath fp;
        fp.AddLine(ix, cy - 5.0f, ix + 4.5f, cy - 5.0f);
        fp.AddLine(ix + 4.5f, cy - 5.0f, ix + 6.0f, cy - 3.0f);
        fp.AddLine(ix + 6.0f, cy - 3.0f, ix + 12.0f, cy - 3.0f);
        fp.AddLine(ix + 12.0f, cy - 3.0f, ix + 12.0f, cy + 5.0f);
        fp.AddLine(ix + 12.0f, cy + 5.0f, ix, cy + 5.0f);
        fp.CloseFigure();
        g.DrawPath(&p, &fp);
    } else {
        const float nx = ix + 1.5f + hv * 1.5f;
        PointF tri[3] = {PointF(nx, cy - 5.5f), PointF(nx + 9.5f, cy), PointF(nx, cy + 5.5f)};
        Gdiplus::SolidBrush b(C(iconCol));
        g.FillPolygon(&b, tri, 3);
    }
    text(g, sl.c_str(), fButton_.get(), C(ink), RectF(ix + iconW + gap, btnRect.Y, tw + 8.0f, btnRect.Height), kNear, kCenter);
}

void Loader::paintFooter(G& g) {
    const float y0 = H - FOOTER;
    const float cx = 42.0f, cy = y0 + FOOTER * 0.5f, r = 16.5f;

    // License ring
    Gdiplus::Pen track(C(pal_.border), 2.8f);
    g.DrawEllipse(&track, cx - r, cy - r, r * 2.0f, r * 2.0f);
    Gdiplus::Pen ring(C(pal_.accent), 2.8f);
    ring.SetStartCap(Gdiplus::LineCapRound);
    ring.SetEndCap(Gdiplus::LineCapRound);
    const float sweep = 360.0f * easeOutCubic(la_);
    if (sweep > 1.0f) g.DrawArc(&ring, cx - r, cy - r, r * 2.0f, r * 2.0f, -90.0f, (std::min)(sweep, 359.9f));
    text(g, L"\u221E", fRing_.get(), C(pal_.ink), RectF(cx - r, cy - r - 1.0f, r * 2.0f, r * 2.0f), kCenter, kCenter);

    text(g, L"Lifetime", fFootTitle_.get(), C(pal_.ink), RectF(70.0f, cy - 17.0f, 160.0f, 18.0f), kNear, kCenter);
    text(g, L"Developer license  \u00B7  Quartz v2", fMono_.get(), C(pal_.muted), RectF(70.0f, cy + 2.0f, 250.0f, 16.0f), kNear, kCenter);

    // Unified clickable path + folder pill on the right
    std::wstring where;
    if (gameFound_) {
        const std::wstring dir = dirOf(gamePath_);
        const std::wstring parent = dir.empty() ? std::wstring() : baseName(dir.substr(0, dir.size() - 1));
        where = parent.empty() ? baseName(gamePath_) : parent + L"\\" + baseName(gamePath_);
    } else {
        where = std::wstring(kGameExe) + L" not found";
    }
    const float hv = hov(Hit::Locate);
    const wchar_t* label = hv > 0.05f ? L"Change game executable..." : where.c_str();
    const float lw = std::clamp(textWidth(g, label, fMono_.get()), 130.0f, 250.0f);
    const float pillW = lw + 44.0f;
    const RectF lb(W - 22.0f - pillW, cy - 18.0f, pillW, 36.0f);

    fillRound(g, lb, 9.0f, C(mix(pal_.surfaceAlt, pal_.chip, hv)));
    strokeRound(g, lb, 9.0f, C(mix(pal_.border, pal_.inkSoft, hv * 0.55f)));

    // Folder icon
    {
        const float ix = lb.X + 12.0f, iy = lb.Y + lb.Height * 0.5f;
        const RGBf ic = gameFound_ ? mix(pal_.inkSoft, pal_.accent, hv) : pal_.warn;
        Gdiplus::Pen p(C(ic), 1.5f);
        p.SetLineJoin(Gdiplus::LineJoinRound);
        GraphicsPath fp;
        fp.AddLine(ix, iy - 4.5f, ix + 4.0f, iy - 4.5f);
        fp.AddLine(ix + 4.0f, iy - 4.5f, ix + 5.5f, iy - 2.5f);
        fp.AddLine(ix + 5.5f, iy - 2.5f, ix + 13.0f, iy - 2.5f);
        fp.AddLine(ix + 13.0f, iy - 2.5f, ix + 13.0f, iy + 5.5f);
        fp.AddLine(ix + 13.0f, iy + 5.5f, ix, iy + 5.5f);
        fp.CloseFigure();
        g.DrawPath(&p, &fp);
    }

    const RGBf textCol = gameFound_ ? mix(pal_.muted, pal_.ink, hv) : pal_.warn;
    text(g, label, fMono_.get(), C(textCol), RectF(lb.X + 32.0f, lb.Y, lb.Width - 42.0f, lb.Height), kNear, kCenter, true);
    if (la_ > 0.6f) addHit(lb, Hit::Locate);
}

} // namespace

namespace quartz {

LoaderResult runLoader() {
    Loader loader;
    return loader.run();
}

} // namespace quartz
