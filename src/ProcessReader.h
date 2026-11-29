#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <type_traits>

class ProcessReader {
public:
    ProcessReader() = default;
    ~ProcessReader();

    ProcessReader(const ProcessReader&) = delete;
    ProcessReader& operator=(const ProcessReader&) = delete;

    // Opens the active target process by executable name (prefers foreground UnityWndClass).
    bool open(const std::wstring& processName);

    // If another instance of processName owns the current foreground UnityWndClass window, switches to it.
    bool switchToForegroundIfDifferent(const std::wstring& processName);

    void close();

    bool isOpen() const { return hProcess_ != nullptr; }
    bool isAlive() const;
    DWORD getPid() const { return pid_; }

    // Returns the base address of a module loaded in the target process.
    uintptr_t getModuleBase(const std::wstring& moduleName) const;

    template <typename T>
    bool read(uintptr_t address, T& out) const {
        static_assert(std::is_trivially_copyable_v<T>, "ProcessReader::read requires trivially copyable type");
        if (!hProcess_ || address < 0x10000) return false;
        SIZE_T bytesRead = 0;
        return ReadProcessMemory(hProcess_, reinterpret_cast<LPCVOID>(address), &out, sizeof(T), &bytesRead) != FALSE &&
               bytesRead == sizeof(T);
    }

    template <typename T>
    T readVal(uintptr_t address, const T& fallback = T{}) const {
        T val{};
        if (read<T>(address, val)) return val;
        return fallback;
    }

    bool readBuffer(uintptr_t address, void* buffer, SIZE_T size) const;
    std::string readCStr(uintptr_t address, size_t maxLen = 128) const;
    std::string readMonoString(uintptr_t strObj) const;

    static void log(const std::string& msg);

private:
    bool openPid(DWORD pid);
    static uintptr_t getModuleBaseForPid(DWORD pid, const std::wstring& moduleName);
    static bool processMatchesExeName(DWORD pid, const std::wstring& exeName);
    static DWORD findForegroundUnityPid(const std::wstring& processName);

    HANDLE hProcess_ = nullptr;
    DWORD pid_ = 0;
};
