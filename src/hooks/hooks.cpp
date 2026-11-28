#include "hooks.h"
#include "../render/dx11.h"
#include "../features/settings.h"
#include "../features/aimbot.h"
#include <MinHook.h>
#include <cstdio>

extern void ModLog(const char* fmt, ...);

bool InstallHooks() {
    if (MH_Initialize() != MH_OK) {
        ModLog("[GFR Mod] Failed to initialize MinHook\n");
        return false;
    }
    ModLog("[GFR Mod] MinHook initialized (DX11 hook only, game hooks removed)\n");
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
