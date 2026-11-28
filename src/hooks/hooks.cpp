#include "hooks.h"
#include "../render/dx11.h"
#include "../features/settings.h"
#include "../features/aimbot.h"
#include "../game/game.h"
#include <MinHook.h>
#include <cstdio>

extern void ModLog(const char* fmt, ...);

// Godmode hook types and originals
typedef bool (*IsIgnoredamage_t)(void* thisPtr);
typedef void (*SetHP_t)(void* thisPtr, int64_t value);
typedef void (*SetShield_t)(void* thisPtr, int64_t value);
typedef void (*SetArmor_t)(void* thisPtr, int64_t value);
static IsIgnoredamage_t g_OriginalIsIgnoredamage = nullptr;
static SetHP_t g_OriginalSetHP = nullptr;
static SetShield_t g_OriginalSetShield = nullptr;
static SetArmor_t g_OriginalSetArmor = nullptr;

// No cooldown hook
typedef bool (*SkillCDIsZero_t)(void* thisPtr, int skillId);
static SkillCDIsZero_t g_OriginalSkillCDIsZero = nullptr;

static bool HookedIsIgnoredamage(void* thisPtr) {
    if (g_MaxDefense) {
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] IsIgnoredamage HOOK -> returning true (godmode)\n"); logged = true; }
        return true;
    }
    return g_OriginalIsIgnoredamage ? g_OriginalIsIgnoredamage(thisPtr) : false;
}

static void HookedSetHP(void* thisPtr, int64_t value) {
    if (g_MaxDefense && g_OriginalSetHP) {
        static int64_t lastMaxHP = 0;
        if (value > lastMaxHP) lastMaxHP = value;
        if (value < lastMaxHP && lastMaxHP > 0) {
            static bool logged = false;
            if (!logged) { ModLog("[GFR Mod] set_HP HOOK: blocked %lld -> keeping %lld\n", value, lastMaxHP); logged = true; }
            g_OriginalSetHP(thisPtr, lastMaxHP);
            return;
        }
    }
    if (g_OriginalSetHP) g_OriginalSetHP(thisPtr, value);
}

static void HookedSetShield(void* thisPtr, int64_t value) {
    if (g_MaxDefense && g_OriginalSetShield) {
        static int64_t lastMaxShield = 0;
        if (value > lastMaxShield) lastMaxShield = value;
        if (value < lastMaxShield && lastMaxShield > 0) {
            static bool logged = false;
            if (!logged) { ModLog("[GFR Mod] set_Shield HOOK: blocked %lld -> keeping %lld\n", value, lastMaxShield); logged = true; }
            g_OriginalSetShield(thisPtr, lastMaxShield);
            return;
        }
    }
    if (g_OriginalSetShield) g_OriginalSetShield(thisPtr, value);
}

static void HookedSetArmor(void* thisPtr, int64_t value) {
    if (g_MaxDefense && g_OriginalSetArmor) {
        static int64_t lastMaxArmor = 0;
        if (value > lastMaxArmor) lastMaxArmor = value;
        if (value < lastMaxArmor && lastMaxArmor > 0) {
            static bool logged = false;
            if (!logged) { ModLog("[GFR Mod] set_Armor HOOK: blocked %lld -> keeping %lld\n", value, lastMaxArmor); logged = true; }
            g_OriginalSetArmor(thisPtr, lastMaxArmor);
            return;
        }
    }
    if (g_OriginalSetArmor) g_OriginalSetArmor(thisPtr, value);
}

static bool HookedSkillCDIsZero(void* thisPtr, int skillId) {
    if (g_NoCooldown) {
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] SkillCDIsZero HOOK -> returning true (no cooldown)\n"); logged = true; }
        return true;
    }
    return g_OriginalSkillCDIsZero ? g_OriginalSkillCDIsZero(thisPtr, skillId) : false;
}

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

    // Aimbot
    hookCount += TryHook("EnableCtrl", g_EnableCtrlAddr, (void*)HookedEnableCtrl, (void**)&g_OriginalEnableCtrl);
    hookCount += TryHook("Enable", g_EnableAddr, (void*)HookedEnable, (void**)&g_OriginalEnable);

    // Godmode
    hookCount += TryHook("IsIgnoredamage", g_IsIgnoredamageAddr, (void*)HookedIsIgnoredamage, (void**)&g_OriginalIsIgnoredamage);
    hookCount += TryHook("set_HP", g_SetHPAddr, (void*)HookedSetHP, (void**)&g_OriginalSetHP);
    hookCount += TryHook("set_Shield", g_SetShieldAddr, (void*)HookedSetShield, (void**)&g_OriginalSetShield);
    hookCount += TryHook("set_Armor", g_SetArmorAddr, (void*)HookedSetArmor, (void**)&g_OriginalSetArmor);

    // No cooldown
    hookCount += TryHook("SkillCDIsZero", g_SkillCDIsZeroAddr, (void*)HookedSkillCDIsZero, (void**)&g_OriginalSkillCDIsZero);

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
    if (g_IsIgnoredamageAddr) MH_RemoveHook(g_IsIgnoredamageAddr);
    if (g_SetHPAddr) MH_RemoveHook(g_SetHPAddr);
    if (g_SetShieldAddr) MH_RemoveHook(g_SetShieldAddr);
    if (g_SetArmorAddr) MH_RemoveHook(g_SetArmorAddr);
    if (g_SkillCDIsZeroAddr) MH_RemoveHook(g_SkillCDIsZeroAddr);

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
