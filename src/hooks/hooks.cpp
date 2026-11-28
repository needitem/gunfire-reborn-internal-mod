#include "hooks.h"
#include "../render/dx11.h"
#include "../features/settings.h"
#include "../features/aimbot.h"
#include "../game/game.h"
#include <MinHook.h>
#include <cstdio>

extern void ModLog(const char* fmt, ...);

static int TryHook(const char* name, void* target, void* detour, void** original) {
    if (!target) {
        ModLog("[GFR Mod] Hook %s: target is NULL, skipping\n", name);
        return 0;
    }
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st != MH_OK) {
        ModLog("[GFR Mod] Hook %s: MH_CreateHook failed (%d)\n", name, (int)st);
        return 0;
    }
    ModLog("[GFR Mod] Hook %s: OK at %p\n", name, target);
    return 1;
}

bool InstallHooks() {
    if (MH_Initialize() != MH_OK) {
        ModLog("[GFR Mod] Failed to initialize MinHook\n");
        return false;
    }
    ModLog("[GFR Mod] MinHook initialized\n");

    int hookCount = 0;

    // Aimbot: hook bullet creation to redirect toward weakness points
    hookCount += TryHook("EnableCtrl", g_EnableCtrlAddr, (void*)HookedEnableCtrl, (void**)&g_OriginalEnableCtrl);
    hookCount += TryHook("Enable", g_EnableAddr, (void*)HookedEnable, (void**)&g_OriginalEnable);

    MH_STATUS enableSt = MH_EnableHook(MH_ALL_HOOKS);
    if (enableSt != MH_OK) {
        ModLog("[GFR Mod] WARNING: MH_EnableHook returned %d\n", (int)enableSt);
    }

    g_HooksInstalled.store(true, std::memory_order_release);
    ModLog("[GFR Mod] %d game hooks enabled\n", hookCount);
    return true;
}

void RemoveHooks() {
    ModLog("[GFR Mod] Starting hook removal...\n");

    g_ShuttingDown.store(true, std::memory_order_release);
    g_HooksInstalled.store(false, std::memory_order_release);
    Sleep(100);

    MH_DisableHook(MH_ALL_HOOKS);
    Sleep(50);

    CleanupDX11();

    if (g_PresentAddr) MH_RemoveHook(g_PresentAddr);
    if (g_EnableCtrlAddr) MH_RemoveHook(g_EnableCtrlAddr);
    if (g_EnableAddr) MH_RemoveHook(g_EnableAddr);

    Sleep(50);
    MH_Uninitialize();

    AcquireSRWLockExclusive(&g_TargetLock);
    g_CachedTarget.valid = false;
    g_CachedTarget.x = 0;
    g_CachedTarget.y = 0;
    g_CachedTarget.z = 0;
    ReleaseSRWLockExclusive(&g_TargetLock);

    ModLog("[GFR Mod] Hooks removed safely\n");
}
