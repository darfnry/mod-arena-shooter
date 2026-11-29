#pragma once

// State shared between the overlay thread (memory reads + ESP drawing + hotkeys) and the
// menu thread (Quartz control panel). Settings and telemetry are guarded by one mutex;
// each side copies what it needs once per frame so neither ever blocks the other for long.

#include "MonoHelper.h"

#include <windows.h>
#include <atomic>
#include <climits>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

enum class EntityFilterMode {
    Hostiles = 0, // Enemy Bots + Training Dummies
    BotsOnly = 1, // Live Enemy Bots only
    All      = 2  // Bots + Dummies + Hazard Barrels
};

namespace quartz {

enum ToggleId : int {
    TgBoxes = 0,
    TgCornerBoxes,
    TgNames,
    TgDistance,
    TgHpBars,
    TgSkeleton,
    TgPartBoxes,
    TgHeadMarker,
    TgSnaplines,
    TgDistanceFade,
    TgAutoHide,
    TgHud,
    TgRadar,
    TgRadarBots,
    TgRadarDummies,
    TgRadarProps,
    TgAimEnable,
    TgAimIgnoreKnocked,
    TgAimIgnoreCivilians,
    TgAimVisibleOnly,
    TgAimIgnoreClan,
    TgAimShowFov,
    TgCount
};

enum SliderId : int {
    SlMaxDistance = 0,
    SlGlow,
    SlThickness,
    SlTextSize,
    SlRadarRange,
    SlRadarSize,
    SlRadarAlpha,
    SlAimSmooth,
    SlAimFov,
    SlAimPredict,
    SlCount
};

enum KeybindId : int {
    KbMenu = 0,
    KbMenuAlt,
    KbOverlay,
    KbSnaplines,
    KbFilter,
    KbHpBars,
    KbUnload,
    KbAimHold,
    KbAimHold2,
    KbCount
};

// Hitbox choices for the aim assist (index stored in Settings::aimBone).
constexpr int kAimBoneCount = 7; // 0 Head, 1 Chest, 2 L arm, 3 R arm, 4 L leg, 5 R leg, 6 Nearest

struct SliderSpec {
    const wchar_t* key;
    float min;
    float max;
    float step;
    float def;
};

inline const SliderSpec kSliders[SlCount] = {
    {L"MaxDistance", 10.0f, 300.0f, 5.0f,  300.0f},
    {L"Glow",        0.0f,  1.0f,   0.05f, 0.30f},
    {L"Thickness",   1.0f,  3.0f,   0.25f, 1.5f},
    {L"TextSize",    0.8f,  1.5f,   0.05f, 1.0f},
    {L"RadarRange",  20.0f, 250.0f, 5.0f,  80.0f},
    {L"RadarSize",   120.0f, 320.0f, 10.0f, 200.0f},
    {L"RadarAlpha",  0.3f,  1.0f,   0.05f, 0.85f},
    {L"AimSmooth",   1.0f,  30.0f,  0.5f,  8.0f},   // higher = slower / softer glide
    {L"AimFov",      0.0f,  30.0f,  0.5f,  6.0f},   // circular FOV radius in degrees
    {L"AimPredict",  0.0f,  500.0f, 5.0f,  0.0f},   // velocity lead time in milliseconds
};

inline const wchar_t* const kToggleKeys[TgCount] = {
    L"Boxes", L"CornerBoxes", L"Names", L"Distance", L"HpBars", L"Skeleton", L"PartBoxes",
    L"HeadMarker", L"Snaplines", L"DistanceFade", L"AutoHide", L"Hud", L"Radar",
    L"RadarBots", L"RadarDummies", L"RadarProps",
    L"AimEnable", L"AimIgnoreKnocked", L"AimIgnoreCivilians", L"AimVisibleOnly",
    L"AimIgnoreClan", L"AimShowFov"};

inline const wchar_t* const kKeybindKeys[KbCount] = {
    L"KeyMenu", L"KeyMenuAlt", L"KeyOverlay", L"KeySnaplines", L"KeyFilter", L"KeyHpBars", L"KeyUnload",
    L"KeyAimHold", L"KeyAimHold2"};

struct Settings {
    bool overlayEnabled = true;
    bool toggles[TgCount] = {
        true,  // Boxes
        true,  // CornerBoxes
        true,  // Names
        true,  // Distance
        true,  // HpBars
        true,  // Skeleton
        false, // PartBoxes
        false, // HeadMarker
        false, // Snaplines
        true,  // DistanceFade
        true,  // AutoHide
        true,  // Hud
        true,  // Radar
        true,  // RadarBots
        true,  // RadarDummies
        false, // RadarProps
        false, // AimEnable
        true,  // AimIgnoreKnocked
        false, // AimIgnoreCivilians
        false, // AimVisibleOnly
        false, // AimIgnoreClan
        true   // AimShowFov
    };
    EntityFilterMode filter = EntityFilterMode::Hostiles;
    float sliders[SlCount]{};
    int keys[KbCount] = {VK_INSERT, 0, VK_F1, VK_F2, VK_F3, VK_F4, VK_END, VK_RBUTTON, 0};
    int theme = 0;     // accent index into kThemes (0 = Mono)
    bool light = true; // appearance: white (default) or black
    int aimBone = 0; // hitbox index, see kAimBoneCount
    int panelX = INT_MIN; // INT_MIN = not placed yet (center on the game)
    int panelY = INT_MIN;

    Settings() {
        for (int i = 0; i < SlCount; ++i) sliders[i] = kSliders[i].def;
    }
};

struct RadarBlip {
    float right = 0.0f;   // meters, camera-relative
    float forward = 0.0f; // meters, camera-relative
    uint8_t type = 0;     // 0 bot, 1 dummy, 2 prop
};

constexpr int kFpsHistory = 96;

struct Telemetry {
    bool connected = false;
    DWORD pid = 0;
    float fps = 0.0f;
    CameraData cam{};
    int bots = 0;
    int dummies = 0;
    int props = 0;
    int total = 0;
    int viewW = 0;
    int viewH = 0;
    int focus = 0; // 0 waiting, 1 no window, 2 in game, 3 tabbed out
    float fpsHistory[kFpsHistory]{};
    int fpsHead = 0;
    int fpsCount = 0;
    std::vector<RadarBlip> blips;
};

struct SharedState {
    std::mutex mx;
    Settings settings;          // guarded by mx
    unsigned settingsVersion = 1;
    Telemetry telem;            // guarded by mx

    std::atomic<bool> quit{false};
    std::atomic<bool> panelWanted{true};
    std::atomic<bool> suppressHotkeys{false};
    std::atomic<HWND> panelHwnd{nullptr};
    std::atomic<HWND> gameHwnd{nullptr};
};

std::wstring iniPath();
void loadSettings(Settings& s);
void saveSettings(const Settings& s);
std::wstring keyName(int vk);

// Custom messages posted from the overlay thread to the menu thread.
constexpr UINT WM_QUARTZ_TOGGLE = WM_APP + 41;
constexpr UINT WM_QUARTZ_EXIT   = WM_APP + 42;

} // namespace quartz
