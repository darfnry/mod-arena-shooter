#include "ProcessReader.h"

#include <tlhelp32.h>
#include <iostream>
#include <vector>

ProcessReader::~ProcessReader() {
    close();
}

void ProcessReader::close() {
    if (hProcess_) {
        CloseHandle(hProcess_);
        hProcess_ = nullptr;
    }
    pid_ = 0;
}

bool ProcessReader::isAlive() const {
    if (!hProcess_) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(hProcess_, &code)) return false;
    return code == STILL_ACTIVE;
}

bool ProcessReader::processMatchesExeName(DWORD pid, const std::wstring& exeName) {
    if (!pid) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;

    wchar_t path[MAX_PATH]{};
    DWORD len = MAX_PATH;
    bool match = false;
    if (QueryFullProcessImageNameW(hProc, 0, path, &len)) {
        const wchar_t* slash = wcsrchr(path, L'\\');
        const wchar_t* file = slash ? (slash + 1) : path;
        match = (_wcsicmp(file, exeName.c_str()) == 0);
    }
    CloseHandle(hProc);
    return match;
}

DWORD ProcessReader::findForegroundUnityPid(const std::wstring& processName) {
    HWND fg = GetForegroundWindow();
    if (!fg) return 0;

    wchar_t cls[64]{};
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"UnityWndClass") != 0) return 0;

    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    if (fgPid && processMatchesExeName(fgPid, processName)) {
        return fgPid;
    }
    return 0;
}

bool ProcessReader::openPid(DWORD pid) {
    if (!pid || getModuleBaseForPid(pid, L"mono-2.0-bdwgc.dll") == 0) {
        return false;
    }
    HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!h) return false;

    close();
    hProcess_ = h;
    pid_ = pid;
    return true;
}

bool ProcessReader::open(const std::wstring& processName) {
    close();

    DWORD fgPid = findForegroundUnityPid(processName);
    DWORD firstUnityPid = 0;
    if (HWND unityWnd = FindWindowW(L"UnityWndClass", nullptr)) {
        DWORD wPid = 0;
        GetWindowThreadProcessId(unityWnd, &wPid);
        if (processMatchesExeName(wPid, processName)) {
            firstUnityPid = wPid;
        }
    }

    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) {
        log("CreateToolhelp32Snapshot failed");
        return false;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    std::vector<DWORD> candidates;
    if (Process32FirstW(hSnap, &pe)) {
        do {
            if (_wcsicmp(processName.c_str(), pe.szExeFile) == 0) {
                candidates.push_back(pe.th32ProcessID);
            }
        } while (Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);

    if (candidates.empty()) {
        return false;
    }

    auto tryAdd = [](std::vector<DWORD>& dst, DWORD id) {
        if (!id) return;
        for (DWORD existing : dst) {
            if (existing == id) return;
        }
        dst.push_back(id);
    };

    std::vector<DWORD> ordered;
    tryAdd(ordered, fgPid);
    tryAdd(ordered, firstUnityPid);
    for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
        tryAdd(ordered, *it);
    }

    for (DWORD candidatePid : ordered) {
        if (openPid(candidatePid)) {
            return true;
        }
    }

    log("Found candidate process(es), but failed to open with Mono loaded");
    return false;
}

bool ProcessReader::switchToForegroundIfDifferent(const std::wstring& processName) {
    DWORD fgPid = findForegroundUnityPid(processName);
    if (!fgPid || fgPid == pid_) return false;
    return openPid(fgPid);
}

uintptr_t ProcessReader::getModuleBaseForPid(DWORD pid, const std::wstring& moduleName) {
    if (!pid) return 0;
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (hSnap == INVALID_HANDLE_VALUE) return 0;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    uintptr_t base = 0;
    if (Module32FirstW(hSnap, &me)) {
        do {
            if (_wcsicmp(moduleName.c_str(), me.szModule) == 0) {
                base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                break;
            }
        } while (Module32NextW(hSnap, &me));
    }
    CloseHandle(hSnap);
    return base;
}

uintptr_t ProcessReader::getModuleBase(const std::wstring& moduleName) const {
    return getModuleBaseForPid(pid_, moduleName);
}

bool ProcessReader::readBuffer(uintptr_t address, void* buffer, SIZE_T size) const {
    if (!hProcess_ || address < 0x10000 || !buffer || size == 0) return false;
    SIZE_T bytesRead = 0;
    return ReadProcessMemory(hProcess_, reinterpret_cast<LPCVOID>(address), buffer, size, &bytesRead) != FALSE &&
           bytesRead == size;
}

std::string ProcessReader::readCStr(uintptr_t address, size_t maxLen) const {
    if (!hProcess_ || address < 0x10000 || maxLen == 0) return {};
    std::vector<char> buf(maxLen, '\0');
    SIZE_T bytesRead = 0;
    if (!ReadProcessMemory(hProcess_, reinterpret_cast<LPCVOID>(address), buf.data(), maxLen, &bytesRead) || bytesRead == 0) {
        return {};
    }
    size_t len = 0;
    while (len < bytesRead && buf[len] != '\0') {
        ++len;
    }
    return std::string(buf.data(), len);
}

std::string ProcessReader::readMonoString(uintptr_t strObj) const {
    if (!hProcess_ || strObj < 0x10000) return {};
    int32_t len = 0;
    if (!read<int32_t>(strObj + 0x10, len) || len <= 0 || len > 128) {
        return {};
    }
    std::vector<wchar_t> wbuf(static_cast<size_t>(len));
    if (!readBuffer(strObj + 0x14, wbuf.data(), static_cast<SIZE_T>(len) * sizeof(wchar_t))) {
        return {};
    }
    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), len, nullptr, 0, nullptr, nullptr);
    if (utf8Len <= 0) return {};
    std::string out(static_cast<size_t>(utf8Len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), len, &out[0], utf8Len, nullptr, nullptr);
    return out;
}

void ProcessReader::log(const std::string& msg) {
    std::cerr << "[ProcessReader] " << msg << std::endl;
}
