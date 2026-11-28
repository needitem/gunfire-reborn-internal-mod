#include "hooks.h"
#include "../render/dx11.h"
#include "../features/settings.h"
#include "../features/aimbot.h"
#include "../features/norecoil.h"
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

// No cooldown hooks
typedef bool (*SkillCDIsZero_t)(void* thisPtr, int skillId);
static SkillCDIsZero_t g_OriginalSkillCDIsZero = nullptr;
typedef bool (*GetSkillReady_t)(void* thisPtr, void* attackSkill, bool* outBool);
static GetSkillReady_t g_OriginalGetSkillReady = nullptr;
typedef bool (*HeroShiftReady_t)(void* thisPtr, bool* outBool);
static HeroShiftReady_t g_OriginalHeroShiftReady = nullptr;
typedef bool (*HeroSkillReady_t)(void* thisPtr);
static HeroSkillReady_t g_OriginalHeroSkillReady = nullptr;

// PropChange hook (catch-all damage prevention)
typedef void (*PropChange_t)(void* thisPtr, void* args);
static PropChange_t g_OriginalPropChange = nullptr;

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
        if (!logged) { ModLog("[GFR Mod] SkillCDIsZero HOOK -> returning true\n"); logged = true; }
        return true;
    }
    return g_OriginalSkillCDIsZero ? g_OriginalSkillCDIsZero(thisPtr, skillId) : false;
}

static bool HookedGetSkillReady(void* thisPtr, void* attackSkill, bool* outBool) {
    if (g_NoCooldown) {
        if (outBool) *outBool = false;
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] GetSkillReady HOOK -> returning true\n"); logged = true; }
        return true;
    }
    return g_OriginalGetSkillReady ? g_OriginalGetSkillReady(thisPtr, attackSkill, outBool) : false;
}

static bool HookedHeroShiftReady(void* thisPtr, bool* outBool) {
    if (g_NoCooldown) {
        if (outBool) *outBool = false;
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] HeroShiftReady HOOK -> returning true\n"); logged = true; }
        return true;
    }
    return g_OriginalHeroShiftReady ? g_OriginalHeroShiftReady(thisPtr, outBool) : false;
}

static bool HookedHeroSkillReady(void* thisPtr) {
    if (g_NoCooldown) {
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] HeroSkillReady HOOK -> returning true\n"); logged = true; }
        return true;
    }
    return g_OriginalHeroSkillReady ? g_OriginalHeroSkillReady(thisPtr) : false;
}

extern Il2CppMethod* g_GetMaxHP;
extern Il2CppMethod* g_SetHP;
extern Il2CppMethod* g_GetMaxShield;
extern Il2CppMethod* g_SetShield;
extern Il2CppMethod* g_GetMaxArmor;
extern Il2CppMethod* g_SetArmor;

static void HookedPropChange(void* thisPtr, void* args) {
    if (!g_OriginalPropChange) return;
    g_OriginalPropChange(thisPtr, args);

    if (!g_MaxDefense) return;

    // Check if this is the local player by comparing ObjectID with MainCtrl
    __try {
        int objectID = *(int*)((char*)thisPtr + 0x20); // ObjectID offset
        int mainCtrl = 0;
        if (g_MainCtrlField && il2cpp_field_static_get_value)
            il2cpp_field_static_get_value(g_MainCtrlField, &mainCtrl);
        if (mainCtrl == 0 || objectID != mainCtrl) return;

        auto playerProp = *(Il2CppObject**)((char*)thisPtr + OFFSET_PLAYERPROP);
        if (!playerProp || !il2cpp_runtime_invoke) return;

        if (g_GetMaxHP && g_SetHP) {
            auto maxObj = il2cpp_runtime_invoke(g_GetMaxHP, playerProp, nullptr, nullptr);
            if (maxObj) {
                int64_t maxVal = *(int64_t*)il2cpp_object_unbox(maxObj);
                void* a[] = { &maxVal };
                il2cpp_runtime_invoke(g_SetHP, playerProp, a, nullptr);
            }
        }
        if (g_GetMaxShield && g_SetShield) {
            auto maxObj = il2cpp_runtime_invoke(g_GetMaxShield, playerProp, nullptr, nullptr);
            if (maxObj) {
                int64_t maxVal = *(int64_t*)il2cpp_object_unbox(maxObj);
                void* a[] = { &maxVal };
                il2cpp_runtime_invoke(g_SetShield, playerProp, a, nullptr);
            }
        }
        if (g_GetMaxArmor && g_SetArmor) {
            auto maxObj = il2cpp_runtime_invoke(g_GetMaxArmor, playerProp, nullptr, nullptr);
            if (maxObj) {
                int64_t maxVal = *(int64_t*)il2cpp_object_unbox(maxObj);
                void* a[] = { &maxVal };
                il2cpp_runtime_invoke(g_SetArmor, playerProp, a, nullptr);
            }
        }
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] PropChange HOOK: restored HP/Shield/Armor for player %d\n", objectID); logged = true; }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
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
    hookCount += TryHook("GetSkillReady", g_GetSkillReadyAddr, (void*)HookedGetSkillReady, (void**)&g_OriginalGetSkillReady);
    hookCount += TryHook("HeroShiftReady", g_HeroShiftReadyAddr, (void*)HookedHeroShiftReady, (void**)&g_OriginalHeroShiftReady);
    hookCount += TryHook("HeroSkillReady", g_HeroSkillReadyAddr, (void*)HookedHeroSkillReady, (void**)&g_OriginalHeroSkillReady);

    // PropChange (catch-all godmode: restore HP/Shield/Armor after any property update)
    hookCount += TryHook("PropChange", g_PropChangeAddr, (void*)HookedPropChange, (void**)&g_OriginalPropChange);

    // No recoil / no spread
    hookCount += TryHook("CameraCtrl.Recoil", g_CameraCtrlRecoilAddr, (void*)HookedCameraCtrlRecoil, (void**)&g_OriginalCameraCtrlRecoil);
    hookCount += TryHook("Sight_logic.Recoil", g_SightLogicRecoilAddr, (void*)HookedSightLogicRecoil, (void**)&g_OriginalSightLogicRecoil);
    hookCount += TryHook("Sight_logic.BulletRecoil", g_SightLogicBulletRecoilAddr, (void*)HookedSightLogicBulletRecoil, (void**)&g_OriginalSightLogicBulletRecoil);
    hookCount += TryHook("WeaponMotionCtrl.ApplyRecoil", g_WeaponMotionCtrlApplyRecoilAddr, (void*)HookedWeaponMotionCtrlApplyRecoil, (void**)&g_OriginalWeaponMotionCtrlApplyRecoil);
    hookCount += TryHook("Sight_logic.GetCurDis", g_GetCurDisAddr, (void*)HookedGetCurDis, (void**)&g_OriginalGetCurDis);
    hookCount += TryHook("Sight_logic.GetCurBulletTraceRadius", g_GetCurBulletTraceRadiusAddr, (void*)HookedGetCurBulletTraceRadius, (void**)&g_OriginalGetCurBulletTraceRadius);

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
    if (g_GetSkillReadyAddr) MH_RemoveHook(g_GetSkillReadyAddr);
    if (g_HeroShiftReadyAddr) MH_RemoveHook(g_HeroShiftReadyAddr);
    if (g_HeroSkillReadyAddr) MH_RemoveHook(g_HeroSkillReadyAddr);
    if (g_PropChangeAddr) MH_RemoveHook(g_PropChangeAddr);
    if (g_CameraCtrlRecoilAddr) MH_RemoveHook(g_CameraCtrlRecoilAddr);
    if (g_SightLogicRecoilAddr) MH_RemoveHook(g_SightLogicRecoilAddr);
    if (g_SightLogicBulletRecoilAddr) MH_RemoveHook(g_SightLogicBulletRecoilAddr);
    if (g_WeaponMotionCtrlApplyRecoilAddr) MH_RemoveHook(g_WeaponMotionCtrlApplyRecoilAddr);
    if (g_GetCurDisAddr) MH_RemoveHook(g_GetCurDisAddr);
    if (g_GetCurBulletTraceRadiusAddr) MH_RemoveHook(g_GetCurBulletTraceRadiusAddr);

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
