#include <Windows.h>
#include <cstdio>
#include <cstdarg>
#include <share.h>
#include <thread>
#include "il2cpp/il2cpp.h"
#include "game/game.h"
#include "features/settings.h"
#include "features/aimbot.h"
#include "features/esp.h"
#include "hooks/hooks.h"
#include "render/dx11.h"

static HMODULE g_hModule = nullptr;
static void* g_AttachedThread = nullptr;
static FILE* g_LogFile = nullptr;

void ModLog(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    if (g_LogFile) {
        va_start(args, fmt);
        vfprintf(g_LogFile, fmt, args);
        fflush(g_LogFile);
        va_end(args);
    }
}

void MainThread(HMODULE hModule) {
    g_hModule = hModule;

    AllocConsole();
    FILE* f; freopen_s(&f, "CONOUT$", "w", stdout);

    char logPath[MAX_PATH];
    GetModuleFileNameA(hModule, logPath, MAX_PATH);
    char* lastSlash = strrchr(logPath, '\\');
    if (lastSlash) strcpy(lastSlash + 1, "gfr_mod.log");
    else strcpy(logPath, "gfr_mod.log");
    g_LogFile = _fsopen(logPath, "w", _SH_DENYNO);

    ModLog("[GFR Mod] MainThread started, log=%s\n", logPath);
    Sleep(2000);

    if (!InitIL2CPP()) {
        ModLog("[GFR Mod] Failed to init IL2CPP\n");
        if (g_LogFile) fclose(g_LogFile);
        if (f) fclose(f);
        FreeConsole();
        FreeLibraryAndExitThread(hModule, 0);
        return;
    }

    ModLog("[GFR Mod] IL2CPP initialized OK\n");

    if (!InitGame()) {
        ModLog("[GFR Mod] Failed to init game\n");
        if (g_LogFile) fclose(g_LogFile);
        if (f) fclose(f);
        FreeConsole();
        FreeLibraryAndExitThread(hModule, 0);
        return;
    }
    ModLog("[GFR Mod] Game initialized OK\n");

    auto domain = il2cpp_domain_get();
    if (domain && il2cpp_thread_attach) {
        g_AttachedThread = il2cpp_thread_attach(domain);
    }

    if (!InstallHooks()) {
        ModLog("[GFR Mod] WARNING: Failed to install some hooks, continuing...\n");
    } else {
        ModLog("[GFR Mod] Hooks installed OK\n");
    }
    
    if (!InstallDX11Hooks()) {
        ModLog("[GFR Mod] Warning: DX11 hooks failed, ESP disabled\n");
    } else {
        ModLog("[GFR Mod] DX11 hooks installed OK\n");
    }

    ModLog("[GFR Mod] Ready! Press HOME to open menu\n");

    DWORD lastSpeedCheck = 0;
    DWORD lastDebugLog = GetTickCount();
    int loopCount = 0;

    while (g_Running) {
        loopCount++;
        DWORD now = GetTickCount();
        if (now - lastDebugLog > 5000) {
            ModLog("[GFR Mod] Loop alive: %d iterations, ImGui=%d, Menu=%d\n",
                loopCount, g_ImGuiInitialized ? 1 : 0, g_MenuVisible ? 1 : 0);
            lastDebugLog = now;
            loopCount = 0;
        }
        if (GetAsyncKeyState(VK_END) & 1) break;

        if (GetAsyncKeyState(VK_F1) & 1) g_SilentAimEnabled = !g_SilentAimEnabled;
        
        if (GetAsyncKeyState(VK_F2) & 1) {
            g_InfiniteAmmo = !g_InfiniteAmmo;

        }

        if (GetAsyncKeyState(VK_F3) & 1) {
            g_SpeedBoost = !g_SpeedBoost;
            auto localPlayer = GetLocalPlayer();
            if (localPlayer) {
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
        }

        if (GetAsyncKeyState(VK_F4) & 1) g_NoRecoil = !g_NoRecoil;
        if (GetAsyncKeyState(VK_F5) & 1) g_NoSpread = !g_NoSpread;
        if (GetAsyncKeyState(VK_F6) & 1) g_FastBullet = !g_FastBullet;
        if (GetAsyncKeyState(VK_F7) & 1) g_MaxDefense = !g_MaxDefense;
        if (GetAsyncKeyState(VK_F10) & 1) g_WeaknessHack = !g_WeaknessHack;
        if (GetAsyncKeyState(VK_F11) & 1) g_NoCooldown = !g_NoCooldown;
        if (GetAsyncKeyState(VK_F12) & 1) g_InfiniteGrenades = !g_InfiniteGrenades;

        if (GetAsyncKeyState(VK_MBUTTON) & 1) {
            __try {
                AutoPickup();
            } __except(EXCEPTION_EXECUTE_HANDLER) {
            }
        }

        __try {
            auto localPlayer = GetLocalPlayer();
            static bool playerDbg = false;
            if (!playerDbg && localPlayer) { ModLog("[GFR Mod] LocalPlayer found: %p\n", localPlayer); playerDbg = true; }
            DWORD now = GetTickCount();

            // Speed boost maintenance
            if (g_SpeedBoost && localPlayer && (now - lastSpeedCheck > 500)) {
                lastSpeedCheck = now;
                int curSpeed = GetPlayerSpeed(localPlayer);
                if (curSpeed != g_BoostedSpeed) {
                    SetPlayerSpeed(localPlayer, g_BoostedSpeed);
                }
            }

            // Godmode: freeze HP/Shield/Armor at max every tick
            if (g_MaxDefense && localPlayer) {
                TickGodmode(localPlayer);
            }

            // Keep both normal ammo and perform ammo full while infinite ammo is enabled.
            if (g_InfiniteAmmo && localPlayer) {
                static bool ammoOkLog = false;
                static int ammoNullCount = 0;
                auto itemProp = GetCurrentWeaponItemProp(localPlayer);
                if (itemProp) {
                    if (!ammoOkLog) { ModLog("[GFR Mod] RefillAmmo: itemProp=%p (nulls before: %d)\n", itemProp, ammoNullCount); ammoOkLog = true; }
                    RefillAmmo(itemProp);
                } else {
                    ammoNullCount++;
                    if (ammoNullCount == 1 || ammoNullCount == 100 || ammoNullCount == 1000) {
                        ModLog("[GFR Mod] RefillAmmo: itemProp NULL #%d (localPlayer=%p)\n", ammoNullCount, localPlayer);
                    }
                }
            }

            // Update aimbot target
            if (g_SilentAimEnabled && g_GetMainCameraCom && g_GetTransform) {
                auto camera = il2cpp_runtime_invoke(g_GetMainCameraCom, nullptr, nullptr, nullptr);
                if (camera) {
                    auto camTrans = il2cpp_runtime_invoke(g_GetTransform, camera, nullptr, nullptr);
                    if (camTrans) {
                        auto posObj = il2cpp_runtime_invoke(g_GetPosition, camTrans, nullptr, nullptr);
                        auto fwdObj = il2cpp_runtime_invoke(g_GetForward, camTrans, nullptr, nullptr);
                        if (posObj && fwdObj) {
                            Vector3 camPos = *(Vector3*)il2cpp_object_unbox(posObj);
                            Vector3 camFwd = *(Vector3*)il2cpp_object_unbox(fwdObj);
                            Vector3 aimEnd = {
                                camPos.x + camFwd.x * 1000.0f,
                                camPos.y + camFwd.y * 1000.0f,
                                camPos.z + camFwd.z * 1000.0f
                            };
                            UpdateCachedTarget(&camPos, &aimEnd);
                        }
                    }
                }
            }
            
            // Update ESP
            if (GetAsyncKeyState(VK_MENU) & 0x8000) {
                UpdateViewMatrix();
                UpdateESPObjects();
            }

        } __except(EXCEPTION_EXECUTE_HANDLER) {
        }

        Sleep(8);
    }
    
    ModLog("[GFR Mod] Shutting down...\n");

    // Signal shutdown first
    g_ShuttingDown.store(true, std::memory_order_release);
    g_Running = false;

    // Restore player speed if modified
    if (g_SpeedBoost) {
        __try {
            auto localPlayer = GetLocalPlayer();
            if (localPlayer && g_OriginalSpeed > 0) {
                SetPlayerSpeed(localPlayer, g_OriginalSpeed);
                SetJumpHeight(localPlayer, g_OriginalJumpHeight > 0 ? g_OriginalJumpHeight : 1.0f);
            }
        } __except(EXCEPTION_EXECUTE_HANDLER) {}
    }

    // Wait for any pending operations
    Sleep(100);

    // Remove all hooks (this also cleans up DX11)
    RemoveHooks();

    // Detach from IL2CPP thread
    if (g_AttachedThread && il2cpp_thread_detach) {
        __try {
            il2cpp_thread_detach(g_AttachedThread);
        } __except(EXCEPTION_EXECUTE_HANDLER) {}
        g_AttachedThread = nullptr;
    }

    // Clear all cached pointers
    g_CachedTarget.valid = false;

    ModLog("[GFR Mod] Cleanup complete, exiting...\n");
    Sleep(200);

    if (g_LogFile) fclose(g_LogFile);
    if (f) fclose(f);
    FreeConsole();
    FreeLibraryAndExitThread(hModule, 0);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        std::thread(MainThread, hModule).detach();
    }
    return TRUE;
}
