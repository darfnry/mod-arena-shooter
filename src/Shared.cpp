#include "Shared.h"
#include "Theme.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace quartz {

namespace {
const wchar_t* kSection = L"Quartz";

float readFloat(const wchar_t* key, float def, const wchar_t* file) {
    wchar_t buf[64]{};
    wchar_t defBuf[64]{};
    std::swprintf(defBuf, 64, L"%.4f", def);
    GetPrivateProfileStringW(kSection, key, defBuf, buf, 64, file);
    wchar_t* end = nullptr;
    const float v = std::wcstof(buf, &end);
    return (end == buf || !std::isfinite(v)) ? def : v;
}

int readInt(const wchar_t* key, int def, const wchar_t* file) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(kSection, key, L"", buf, 64, file);
    wchar_t* end = nullptr;
    const long v = std::wcstol(buf, &end, 10);
    return (end == buf) ? def : static_cast<int>(v);
}
} // namespace

std::wstring iniPath() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf, n);
    const size_t slash = path.find_last_of(L"\\/");
    path = (slash == std::wstring::npos) ? std::wstring() : path.substr(0, slash + 1);
    return path + L"Quartz.ini";
}

void loadSettings(Settings& s) {
    const std::wstring ini = iniPath();
    const wchar_t* f = ini.c_str();
    const Settings d{};
    s.overlayEnabled = GetPrivateProfileIntW(kSection, L"Overlay", d.overlayEnabled, f) != 0;
    for (int i = 0; i < TgCount; ++i) {
        s.toggles[i] = GetPrivateProfileIntW(kSection, kToggleKeys[i], d.toggles[i], f) != 0;
    }
    s.filter = static_cast<EntityFilterMode>(std::clamp<int>(static_cast<int>(GetPrivateProfileIntW(kSection, L"Filter", 0, f)), 0, 2));
    for (int i = 0; i < SlCount; ++i) {
        s.sliders[i] = std::clamp(readFloat(kSliders[i].key, kSliders[i].def, f), kSliders[i].min, kSliders[i].max);
    }
    for (int i = 0; i < KbCount; ++i) {
        s.keys[i] = std::clamp<int>(static_cast<int>(GetPrivateProfileIntW(kSection, kKeybindKeys[i], d.keys[i], f)), 0, 255);
    }
    if (s.keys[KbMenu] == 0 && s.keys[KbMenuAlt] == 0) s.keys[KbMenu] = VK_INSERT; // never lock the user out
    // "Accent" replaced the old "Theme" key when the white appearance and Mono accent arrived.
    s.theme = std::clamp<int>(static_cast<int>(GetPrivateProfileIntW(kSection, L"Accent", d.theme, f)), 0, kThemeCount - 1);
    s.light = GetPrivateProfileIntW(kSection, L"Light", d.light ? 1 : 0, f) != 0;
    s.aimBone = std::clamp<int>(static_cast<int>(GetPrivateProfileIntW(kSection, L"AimBone", d.aimBone, f)), 0, kAimBoneCount - 1);
    s.panelX = readInt(L"PanelX", INT_MIN, f);
    s.panelY = readInt(L"PanelY", INT_MIN, f);
}

void saveSettings(const Settings& s) {
    const std::wstring ini = iniPath();
    const wchar_t* f = ini.c_str();
    auto putInt = [&](const wchar_t* key, int v) {
        wchar_t buf[32];
        std::swprintf(buf, 32, L"%d", v);
        WritePrivateProfileStringW(kSection, key, buf, f);
    };
    auto putFloat = [&](const wchar_t* key, float v) {
        wchar_t buf[32];
        std::swprintf(buf, 32, L"%.3f", v);
        WritePrivateProfileStringW(kSection, key, buf, f);
    };
    putInt(L"Overlay", s.overlayEnabled ? 1 : 0);
    for (int i = 0; i < TgCount; ++i) putInt(kToggleKeys[i], s.toggles[i] ? 1 : 0);
    putInt(L"Filter", static_cast<int>(s.filter));
    for (int i = 0; i < SlCount; ++i) putFloat(kSliders[i].key, s.sliders[i]);
    for (int i = 0; i < KbCount; ++i) putInt(kKeybindKeys[i], s.keys[i]);
    putInt(L"Accent", s.theme);
    putInt(L"Light", s.light ? 1 : 0);
    putInt(L"AimBone", s.aimBone);
    putInt(L"PanelX", s.panelX);
    putInt(L"PanelY", s.panelY);
}

std::wstring keyName(int vk) {
    switch (vk) {
        case 0:            return L"None";
        case VK_LBUTTON:   return L"Mouse 1";
        case VK_RBUTTON:   return L"Mouse 2";
        case VK_MBUTTON:   return L"Mouse 3";
        case VK_XBUTTON1:  return L"Mouse 4";
        case VK_XBUTTON2:  return L"Mouse 5";
        case VK_INSERT:    return L"Insert";
        case VK_DELETE:    return L"Delete";
        case VK_HOME:      return L"Home";
        case VK_END:       return L"End";
        case VK_PRIOR:     return L"Page Up";
        case VK_NEXT:      return L"Page Down";
        case VK_LEFT:      return L"Left";
        case VK_RIGHT:     return L"Right";
        case VK_UP:        return L"Up";
        case VK_DOWN:      return L"Down";
        case VK_SPACE:     return L"Space";
        case VK_TAB:       return L"Tab";
        case VK_RETURN:    return L"Enter";
        case VK_BACK:      return L"Backspace";
        case VK_CAPITAL:   return L"Caps Lock";
        case VK_SHIFT:     return L"Shift";
        case VK_LSHIFT:    return L"Left Shift";
        case VK_RSHIFT:    return L"Right Shift";
        case VK_CONTROL:   return L"Ctrl";
        case VK_LCONTROL:  return L"Left Ctrl";
        case VK_RCONTROL:  return L"Right Ctrl";
        case VK_MENU:      return L"Alt";
        case VK_LMENU:     return L"Left Alt";
        case VK_RMENU:     return L"Right Alt";
        case VK_PAUSE:     return L"Pause";
        case VK_SCROLL:    return L"Scroll Lock";
        case VK_NUMLOCK:   return L"Num Lock";
        case VK_SNAPSHOT:  return L"Print Screen";
        case VK_OEM_3:     return L"`";
        default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F24) {
        wchar_t b[8];
        std::swprintf(b, 8, L"F%d", vk - VK_F1 + 1);
        return b;
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        wchar_t b[16];
        std::swprintf(b, 16, L"Num %d", vk - VK_NUMPAD0);
        return b;
    }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    const UINT sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    wchar_t name[64]{};
    if (sc && GetKeyNameTextW(static_cast<LONG>(sc << 16), name, 64) > 0) return name;
    wchar_t b[16];
    std::swprintf(b, 16, L"Key 0x%02X", vk);
    return b;
}

} // namespace quartz
