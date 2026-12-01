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
#include "features/logicmods.h"
#include "hooks/hooks.h"
#include "render/dx11.h"

namespace {
constexpr DWORD kSpeedCheckIntervalMs = 500;
constexpr DWORD kSettingsSaveIntervalMs = 1000;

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
    { VK_F8, &g_AlwaysWeakHit },
    { VK_F10, &g_RapidFire },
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
    bool toggled = false;
    for (auto& t : kToggles) {
        if (Pressed(t.key)) { *t.flag = !*t.flag; toggled = true; }
    }
    __try {
        if (Pressed(VK_F3)) { ToggleSpeedBoost(); toggled = true; }
        if (Pressed(VK_MBUTTON)) AutoPickup();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void TickFeatures() {
    static DWORD lastSpeedCheck = 0;
    __try {
        DWORD now = GetTickCount();
        if (g_SpeedBoost && now - lastSpeedCheck > kSpeedCheckIntervalMs) {
            if (auto localPlayer = GetLocalPlayer()) {
                lastSpeedCheck = now;
                if (GetPlayerSpeed(localPlayer) != g_BoostedSpeed) SetPlayerSpeed(localPlayer, g_BoostedSpeed);
            }
        }

        static DWORD lastChooseAll = 0;
        static bool chooseAllWritten = false;
        if (g_ChooseAll && now - lastChooseAll > 500) {
            lastChooseAll = now;
            if (auto localPlayer = GetLocalPlayer()) {
                SetRelicChooseAllCount(localPlayer, 99);
                chooseAllWritten = true;
            }
        } else if (!g_ChooseAll && chooseAllWritten) {
            if (auto localPlayer = GetLocalPlayer()) ClearRelicChooseAllCount(localPlayer, 99);
            chooseAllWritten = false;
        }

        Godmode::Tick();
        Ammo::Tick();
        PickupRange::Tick();
        Aimbot::Tick();
        // Auto Fire is disabled: Rapid Fire covers it, so it is not needed.
        // AutoFire::Tick();
        InfiniteJump::Tick();

        {
            UpdateViewMatrix();
            UpdateESPObjects();
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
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

    char settingsPath[MAX_PATH];
    strcpy_s(settingsPath, logPath);
    char* settingsName = strrchr(settingsPath, '\\');
    strcpy(settingsName ? settingsName + 1 : settingsPath, "gfr_mod.ini");
    LoadSettings(settingsPath);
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
    Ammo::Init();
    NoRecoil::Init();
    HitReport::Init();
    PickupRange::Init();
    InfiniteJump::Init();
    LogicMods::Init();

    InstallHooks();
    if (!InstallDX11Hooks()) ModLog("[GFR Mod] DX11 hooks failed, menu and ESP disabled\n");
    ModLog("[GFR Mod] Ready! Press HOME to open menu\n");

    DWORD lastSettingsSave = GetTickCount();
    while (g_Running && !Pressed(VK_END)) {
        HandleHotkeys();
        TickFeatures();
        DWORD now = GetTickCount();
        if (now - lastSettingsSave >= kSettingsSaveIntervalMs) {
            lastSettingsSave = now;
            SaveSettingsIfChanged();
        }
        Sleep(8);
    }

    SaveSettingsIfChanged();
    g_ShuttingDown.store(true, std::memory_order_release);
    g_Running = false;

    if (g_SpeedBoost) RestoreSpeed();
    // AutoFire::Shutdown();
    WeakLock::Shutdown();
    PickupRange::Shutdown();
    LogicMods::Shutdown();
    Godmode::Shutdown();
    Sleep(100);
    RemoveHooks();
    Aimbot::ClearTarget();

    if (attachedThread && il2cpp_thread_detach) {
        __try {
            il2cpp_thread_detach(attachedThread);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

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
