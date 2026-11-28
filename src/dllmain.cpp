#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <thread>
#include "core/log.h"
#include "il2cpp/il2cpp.h"
#include "game/game.h"
#include "features/features.h"
#include "features/settings.h"
#include "features/esp.h"
#include "hooks/hooks.h"
#include "render/dx11.h"

namespace {
constexpr DWORD kStatusIntervalMs = 5000;
constexpr DWORD kSpeedCheckIntervalMs = 500;

const struct {
    int key;
    bool* flag;
} kToggles[] = {
    { VK_F1, &g_SilentAimEnabled },
    { VK_F2, &g_InfiniteAmmo },
    { VK_F4, &g_NoRecoil },
    { VK_F5, &g_NoSpread },
    { VK_F6, &g_FastBullet },
    { VK_F7, &g_MaxDefense },
    { VK_F11, &g_NoCooldown },
};

bool Pressed(int key) {
    return (GetAsyncKeyState(key) & 1) != 0;
}

void ToggleSpeedBoost() {
    g_SpeedBoost = !g_SpeedBoost;
    auto localPlayer = GetLocalPlayer();
    if (!localPlayer) return;
    if (g_SpeedBoost) {
        g_OriginalSpeed = GetPlayerSpeed(localPlayer);
        g_OriginalJumpHeight = GetJumpHeight(localPlayer);
        SetPlayerSpeed(localPlayer, g_BoostedSpeed);
        SetJumpHeight(localPlayer, g_BoostedJumpHeight);
    } else {
        SetPlayerSpeed(localPlayer, g_OriginalSpeed > 0 ? g_OriginalSpeed : 500);
        SetJumpHeight(localPlayer, g_OriginalJumpHeight > 0 ? g_OriginalJumpHeight : 1.0f);
    }
}

void HandleHotkeys() {
    for (auto& t : kToggles) {
        if (Pressed(t.key)) *t.flag = !*t.flag;
    }
    __try {
        if (Pressed(VK_F3)) ToggleSpeedBoost();
        if (Pressed(VK_MBUTTON)) AutoPickup();
        if (Pressed(VK_F9)) DumpAllMetadata();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void TickFeatures() {
    static DWORD lastSpeedCheck = 0;
    __try {
        auto localPlayer = GetLocalPlayer();

        DWORD now = GetTickCount();
        if (g_SpeedBoost && localPlayer && now - lastSpeedCheck > kSpeedCheckIntervalMs) {
            lastSpeedCheck = now;
            if (GetPlayerSpeed(localPlayer) != g_BoostedSpeed) SetPlayerSpeed(localPlayer, g_BoostedSpeed);
        }

        if (g_MaxDefense && localPlayer) Godmode::Tick(localPlayer);
        Ammo::Tick();
        Cooldown::Tick();
        Aimbot::Tick();

        if (GetAsyncKeyState(VK_MENU) & 0x8000) {
            UpdateViewMatrix();
            UpdateESPObjects();
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void LogStatus() {
    ModLog("[GFR Mod] features: aim=%d ammo=%d god=%d nocd=%d norecoil=%d nospread=%d\n",
        g_SilentAimEnabled, g_InfiniteAmmo, g_MaxDefense, g_NoCooldown, g_NoRecoil, g_NoSpread);
    LogHookStats();
    Aimbot::LogStatus();
    Godmode::LogStatus();
}

void RestoreSpeed() {
    __try {
        auto localPlayer = GetLocalPlayer();
        if (localPlayer && g_OriginalSpeed > 0) {
            SetPlayerSpeed(localPlayer, g_OriginalSpeed);
            SetJumpHeight(localPlayer, g_OriginalJumpHeight > 0 ? g_OriginalJumpHeight : 1.0f);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void Unload(HMODULE hModule, FILE* console) {
    CloseLog();
    if (console) fclose(console);
    FreeConsole();
    FreeLibraryAndExitThread(hModule, 0);
}

void MainThread(HMODULE hModule) {
    AllocConsole();
    FILE* console;
    freopen_s(&console, "CONOUT$", "w", stdout);

    char logPath[MAX_PATH];
    GetModuleFileNameA(hModule, logPath, MAX_PATH);
    char* lastSlash = strrchr(logPath, '\\');
    strcpy(lastSlash ? lastSlash + 1 : logPath, "gfr_mod.log");
    OpenLog(logPath);
    ModLog("[GFR Mod] MainThread started, log=%s\n", logPath);
    Sleep(2000);

    if (!InitIL2CPP() || !InitGame()) {
        ModLog("[GFR Mod] Init failed\n");
        Unload(hModule, console);
        return;
    }

    MarkModThread();
    void* attachedThread = il2cpp_thread_attach(il2cpp_domain_get());

    Aimbot::Init();
    Godmode::Init();
    Cooldown::Init();
    Ammo::Init();
    NoRecoil::Init();

    InstallHooks();
    if (!InstallDX11Hooks()) ModLog("[GFR Mod] DX11 hooks failed, menu and ESP disabled\n");
    ModLog("[GFR Mod] Ready! Press HOME to open menu\n");

    DWORD lastStatus = GetTickCount();
    while (g_Running && !Pressed(VK_END)) {
        HandleHotkeys();
        TickFeatures();

        DWORD now = GetTickCount();
        if (now - lastStatus > kStatusIntervalMs) {
            lastStatus = now;
            LogStatus();
        }
        Sleep(8);
    }

    ModLog("[GFR Mod] Shutting down...\n");
    g_ShuttingDown.store(true, std::memory_order_release);
    g_Running = false;

    if (g_SpeedBoost) RestoreSpeed();
    Sleep(100);
    RemoveHooks();
    Aimbot::ClearTarget();

    if (attachedThread && il2cpp_thread_detach) {
        __try {
            il2cpp_thread_detach(attachedThread);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    ModLog("[GFR Mod] Cleanup complete\n");
    Sleep(200);
    Unload(hModule, console);
}
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        std::thread(MainThread, hModule).detach();
    }
    return TRUE;
}
