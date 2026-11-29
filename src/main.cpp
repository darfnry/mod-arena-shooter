#include "Loader.h"
#include "MathUtils.h"
#include "MonoHelper.h"
#include "Overlay.h"
#include "ProcessReader.h"

#include <windows.h>
#include <gdiplus.h>
#include <mmsystem.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

struct TimerResolutionGuard {
    bool enabled = false;
    TimerResolutionGuard() {
        enabled = (timeBeginPeriod(1) == TIMERR_NOERROR);
    }
    ~TimerResolutionGuard() {
        if (enabled) timeEndPeriod(1);
    }
};

void enableDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        auto rawProc = reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        auto setDpiCtx = reinterpret_cast<SetDpiCtxFn>(rawProc);
        if (setDpiCtx) {
            if (setDpiCtx(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
                return;
            }
        }
    }
    SetProcessDPIAware();
}

int runVerifyMode() {
    ProcessReader proc;
    if (!proc.open(L"ModArenaShooter.exe")) {
        std::cerr << "[VERIFY] FAIL: Could not open ModArenaShooter.exe with Mono loaded.\n";
        return 1;
    }
    std::cout << "[VERIFY] Opened ModArenaShooter.exe PID=" << proc.getPid() << "\n";

    MonoHelper mono(proc);
    if (!mono.initialize()) {
        std::cerr << "[VERIFY] FAIL: MonoHelper::initialize() failed.\n";
        return 2;
    }
    std::cout << "[VERIFY] MonoHelper initialized successfully.\n";

    std::vector<EntityData> entities;
    CameraData cam{};
    math::Vec3 playerPos{};
    if (!mono.updateSnapshot(entities, cam, playerPos)) {
        std::cerr << "[VERIFY] FAIL: MonoHelper::updateSnapshot() failed.\n";
        return 3;
    }

    std::cout << "[VERIFY] Entities read: " << entities.size() << "\n";
    if (cam.valid) {
        std::printf(
            "[VERIFY] Camera valid: pos=(%.2f, %.2f, %.2f) yaw=%.2f pitch=%.2f fov=%.2f aspect=%.3f\n",
            cam.position.x, cam.position.y, cam.position.z,
            cam.yaw, cam.pitch, cam.fov, cam.aspect);
    } else {
        std::cout << "[VERIFY] WARNING: Camera not resolved.\n";
    }

    constexpr float kTestW = 1920.0f;
    constexpr float kTestH = 1080.0f;
    int projectedCount = 0;

    for (size_t i = 0; i < entities.size(); ++i) {
        const auto& e = entities[i];
        math::Vec2 foot2d{}, head2d{};
        float clipW = 0.0f;
        bool inFront = cam.valid && math::WorldToScreen(e.headPos, cam.viewProj, kTestW, kTestH, head2d, clipW);
        if (inFront) {
            math::WorldToScreen(e.footPos, cam.viewProj, kTestW, kTestH, foot2d, clipW);
            ++projectedCount;
        }
        std::printf(
            "  [%2zu] %-22s type=%-6s parts=%s hp=%5.1f/%-5.1f dist=%5.1fm foot=(%6.2f,%5.2f,%6.2f) head=(%6.2f,%5.2f,%6.2f) screen=%s(%.1f,%.1f w=%.2f)\n",
            i,
            e.name.c_str(),
            e.isPlayer ? "PLAYER" : (e.isTrainingDummy ? "DUMMY" : (e.isHazardProp ? "PROP" : "BOT")),
            e.skeleton.hasBodyParts ? "6/6" : "0/6",
            e.health, e.maxHealth, e.distance,
            e.footPos.x, e.footPos.y, e.footPos.z,
            e.headPos.x, e.headPos.y, e.headPos.z,
            inFront ? "IN " : "OUT",
            head2d.x, head2d.y, clipW);
        if (e.skeleton.hasBodyParts) {
            const auto& p = e.skeleton.parts;
            std::printf(
                "       parts: Head(%.2f,%.2f,%.2f) Torso(%.2f,%.2f,%.2f) LArm(%.2f,%.2f,%.2f) RArm(%.2f,%.2f,%.2f) LLeg(%.2f,%.2f,%.2f) RLeg(%.2f,%.2f,%.2f)\n",
                p[PART_HEAD].center.x, p[PART_HEAD].center.y, p[PART_HEAD].center.z,
                p[PART_TORSO].center.x, p[PART_TORSO].center.y, p[PART_TORSO].center.z,
                p[PART_LEFT_ARM].center.x, p[PART_LEFT_ARM].center.y, p[PART_LEFT_ARM].center.z,
                p[PART_RIGHT_ARM].center.x, p[PART_RIGHT_ARM].center.y, p[PART_RIGHT_ARM].center.z,
                p[PART_LEFT_LEG].center.x, p[PART_LEFT_LEG].center.y, p[PART_LEFT_LEG].center.z,
                p[PART_RIGHT_LEG].center.x, p[PART_RIGHT_LEG].center.y, p[PART_RIGHT_LEG].center.z);
        }
    }

    if (entities.empty() || !cam.valid) {
        std::cerr << "[VERIFY] FAIL: Missing entity list or camera data.\n";
        return 4;
    }

    std::cout << "[VERIFY] PASS: Projected " << projectedCount << " entities in front of camera.\n";
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    enableDpiAwareness();

    bool showLoader = true;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--no-loader") == 0) showLoader = false;
        if (std::strcmp(argv[i], "--verify") == 0) {
            if (GetStdHandle(STD_OUTPUT_HANDLE) == nullptr) {
                if (AttachConsole(ATTACH_PARENT_PROCESS)) {
                    (void)std::freopen("CONOUT$", "w", stdout);
                    (void)std::freopen("CONOUT$", "w", stderr);
                }
            }
            return runVerifyMode();
        }
    }

    if (showLoader) {
        // Game library / launcher window. Blocks until the user launches the game or closes it.
        ULONG_PTR gdipToken = 0;
        Gdiplus::GdiplusStartupInput gin;
        if (Gdiplus::GdiplusStartup(&gdipToken, &gin, nullptr) == Gdiplus::Ok) {
            const quartz::LoaderResult r = quartz::runLoader();
            Gdiplus::GdiplusShutdown(gdipToken);
            if (r == quartz::LoaderResult::Quit) return 0;
        }
    }

    TimerResolutionGuard timerGuard;

    OverlayWindow overlay;
    if (!overlay.create()) {
        return 1;
    }

    ProcessReader proc;
    MonoHelper mono(proc);
    std::vector<EntityData> entities;
    CameraData cam{};
    math::Vec3 playerPos{};

    using clock = std::chrono::steady_clock;
    auto lastFpsTime = clock::now();
    auto lastRetryTime = clock::now() - std::chrono::seconds(5);
    auto lastSwitchTime = clock::now() - std::chrono::seconds(5);
    int frames = 0;
    float fps = 0.0f;

    while (overlay.pollEvents()) {
        const auto now = clock::now();

        if (!proc.isOpen() || !proc.isAlive()) {
            mono.reset();
            entities.clear();
            cam = CameraData{};
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastRetryTime).count() >= 500) {
                lastRetryTime = now;
                if (proc.open(L"ModArenaShooter.exe")) {
                    mono.initialize();
                }
            }
        } else {
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastSwitchTime).count() >= 400) {
                lastSwitchTime = now;
                if (proc.switchToForegroundIfDifferent(L"ModArenaShooter.exe")) {
                    mono.reset();
                    entities.clear();
                    cam = CameraData{};
                    mono.initialize();
                }
            }
            if (!mono.isInitialized()) {
                if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastRetryTime).count() >= 400) {
                    lastRetryTime = now;
                    mono.initialize();
                }
            }
        }

        if (proc.isOpen() && mono.isInitialized()) {
            if (!mono.updateSnapshot(entities, cam, playerPos)) {
                entities.clear();
            }
        }

        overlay.syncToGameWindow(proc.getPid());
        overlay.render(proc.isOpen() && mono.isInitialized(), proc.getPid(), fps, cam, entities);

        ++frames;
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFpsTime).count();
        if (elapsedMs >= 500) {
            fps = static_cast<float>(frames) * 1000.0f / static_cast<float>(elapsedMs);
            frames = 0;
            lastFpsTime = now;
        }

        if (overlay.isActivelyRendering()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }

    return 0;
}
