#include "hooks.h"
#include "../il2cpp/il2cpp.h"
#include "../game/game.h"
#include "../features/settings.h"
#include "../features/aimbot.h"
#include "../features/norecoil.h"
#include "../features/weakness_hack.h"
#include "../render/dx11.h"
#include <MinHook.h>
#include <cstdio>

extern void ModLog(const char* fmt, ...);

static int TryHook(const char* name, void* target, void* hook, void** original) {
    if (!target) {
        ModLog("[GFR Mod] Hook SKIP (null): %s\n", name);
        return 0;
    }
    MH_STATUS st = MH_CreateHook(target, hook, original);
    if (st == MH_OK) {
        ModLog("[GFR Mod] Hook OK: %s @ %p\n", name, target);
        return 1;
    }
    ModLog("[GFR Mod] Hook FAIL: %s @ %p (MH status %d)\n", name, target, (int)st);
    return 0;
}

bool InstallHooks() {
    if (MH_Initialize() != MH_OK) {
        ModLog("[GFR Mod] Failed to initialize MinHook\n");
        return false;
    }

    int hookCount = 0;

    // Aimbot
    hookCount += TryHook("EnableCtrl", g_EnableCtrlAddr, (void*)HookedEnableCtrl, (void**)&g_OriginalEnableCtrl);
    hookCount += TryHook("Enable", g_EnableAddr, (void*)HookedEnable, (void**)&g_OriginalEnable);

    // NoRecoil
    hookCount += TryHook("CameraCtrl::Recoil", g_CameraCtrlRecoilAddr, (void*)HookedCameraCtrlRecoil, (void**)&g_OriginalCameraCtrlRecoil);
    hookCount += TryHook("WeaponMotionCtrl::ApplyRecoil", g_WeaponMotionCtrlApplyRecoilAddr, (void*)HookedWeaponMotionCtrlApplyRecoil, (void**)&g_OriginalWeaponMotionCtrlApplyRecoil);

    // NoSpread
    hookCount += TryHook("SightData::get_CurPosDis", g_GetCurDisAddr, (void*)HookedGetCurDis, (void**)&g_OriginalGetCurDis);
    hookCount += TryHook("SightData::get_BulletTrackRadius", g_GetCurBulletTraceRadiusAddr, (void*)HookedGetCurBulletTraceRadius, (void**)&g_OriginalGetCurBulletTraceRadius);

    // Infinite ammo
    hookCount += TryHook("get_CurBullet", g_GetCurBulletAddr, (void*)HookedGetCurBullet, (void**)&g_OriginalGetCurBullet);
    hookCount += TryHook("GetNoCostBullet", g_GetNoCostBulletAddr, (void*)HookedGetNoCostBullet, (void**)&g_OriginalGetNoCostBullet);
    hookCount += TryHook("set_CurBullet", g_SetCurBulletAddr, (void*)HookedSetCurBullet, (void**)&g_OriginalSetCurBullet);
    hookCount += TryHook("set_ClientCurBullet", g_SetClientCurBulletAddr, (void*)HookedSetClientCurBullet, (void**)&g_OriginalSetClientCurBullet);
    hookCount += TryHook("set_CurPFBullet", g_SetCurPFBulletAddr, (void*)HookedSetCurPFBullet, (void**)&g_OriginalSetCurPFBullet);
    hookCount += TryHook("OnReloadBullet", g_OnReloadBulletAddr, (void*)HookedOnReloadBullet, (void**)&g_OriginalOnReloadBullet);

    // No Cooldown
    hookCount += TryHook("returnNocd", g_ReturnNocdAddr, (void*)HookedReturnNocd, (void**)&g_OriginalReturnNocd);

    // Infinite Grenades
    hookCount += TryHook("TriggerThrowSkill", g_TriggerThrowSkillAddr, (void*)HookedTriggerThrowSkill, (void**)&g_OriginalTriggerThrowSkill);

    // Godmode
    hookCount += TryHook("set_HP", g_SetHPAddr, (void*)HookedSetHP, (void**)&g_OriginalSetHP);
    hookCount += TryHook("set_Shield", g_SetShieldAddr, (void*)HookedSetShield, (void**)&g_OriginalSetShield);
    hookCount += TryHook("set_Armor", g_SetArmorAddr, (void*)HookedSetArmor, (void**)&g_OriginalSetArmor);

    // Anti-cheat bypass
    hookCount += TryHook("get_IsReport", g_GetIsReportAddr, (void*)HookedGetIsReport, (void**)&g_OriginalGetIsReport);
    hookCount += TryHook("EPInit", g_EPInitAddr, (void*)HookedEPInit, (void**)&g_OriginalEPInit);
    hookCount += TryHook("EPLoginIn", g_EPLoginInAddr, (void*)HookedEPLoginIn, (void**)&g_OriginalEPLoginIn);
    hookCount += TryHook("EPOnServerLogin", g_EPOnServerLoginAddr, (void*)HookedEPOnServerLogin, (void**)&g_OriginalEPOnServerLogin);
    hookCount += TryHook("EPAddScanRule", g_EPAddScanRuleAddr, (void*)HookedEPAddScanRule, (void**)&g_OriginalEPAddScanRule);

    // Weakness hit hack
    hookCount += TryHook("CartoonData::SetSkilllRay", g_CartoonDataSetSkilllRayAddr, (void*)HookedCartoonDataSetSkilllRay, (void**)&g_OriginalCartoonDataSetSkilllRay);
    hookCount += TryHook("CartoonData::PacketSkillRay", g_CartoonDataPacketSkillRayAddr, (void*)HookedCartoonDataPacketSkillRay, (void**)&g_OriginalCartoonDataPacketSkillRay);
    hookCount += TryHook("SClientHitInfo::.ctor", g_SClientHitInfoCtorAddr, (void*)HookedSClientHitInfoCtor, (void**)&g_OriginalSClientHitInfoCtor);

    ModLog("[GFR Mod] Created %d MinHook hooks, enabling all...\n", hookCount);
    MH_STATUS enableSt = MH_EnableHook(MH_ALL_HOOKS);
    if (enableSt != MH_OK) {
        ModLog("[GFR Mod] WARNING: MH_EnableHook returned %d\n", (int)enableSt);
    }

    g_HooksInstalled.store(true, std::memory_order_release);
    ModLog("[GFR Mod] All %d hooks enabled OK\n", hookCount);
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

    if (g_EnableAddr) MH_RemoveHook(g_EnableAddr);
    if (g_EnableCtrlAddr) MH_RemoveHook(g_EnableCtrlAddr);
    if (g_CameraCtrlRecoilAddr) MH_RemoveHook(g_CameraCtrlRecoilAddr);
    if (g_WeaponMotionCtrlApplyRecoilAddr) MH_RemoveHook(g_WeaponMotionCtrlApplyRecoilAddr);
    if (g_GetCurDisAddr) MH_RemoveHook(g_GetCurDisAddr);
    if (g_GetCurBulletTraceRadiusAddr) MH_RemoveHook(g_GetCurBulletTraceRadiusAddr);
    if (g_GetCurBulletAddr) MH_RemoveHook(g_GetCurBulletAddr);
    if (g_GetNoCostBulletAddr) MH_RemoveHook(g_GetNoCostBulletAddr);
    if (g_SetCurBulletAddr) MH_RemoveHook(g_SetCurBulletAddr);
    if (g_SetClientCurBulletAddr) MH_RemoveHook(g_SetClientCurBulletAddr);
    if (g_SetCurPFBulletAddr) MH_RemoveHook(g_SetCurPFBulletAddr);
    if (g_OnReloadBulletAddr) MH_RemoveHook(g_OnReloadBulletAddr);
    if (g_ReturnNocdAddr) MH_RemoveHook(g_ReturnNocdAddr);
    if (g_TriggerThrowSkillAddr) MH_RemoveHook(g_TriggerThrowSkillAddr);
    if (g_SetHPAddr) MH_RemoveHook(g_SetHPAddr);
    if (g_SetShieldAddr) MH_RemoveHook(g_SetShieldAddr);
    if (g_SetArmorAddr) MH_RemoveHook(g_SetArmorAddr);
    if (g_GetIsReportAddr) MH_RemoveHook(g_GetIsReportAddr);
    if (g_EPInitAddr) MH_RemoveHook(g_EPInitAddr);
    if (g_EPLoginInAddr) MH_RemoveHook(g_EPLoginInAddr);
    if (g_EPOnServerLoginAddr) MH_RemoveHook(g_EPOnServerLoginAddr);
    if (g_EPAddScanRuleAddr) MH_RemoveHook(g_EPAddScanRuleAddr);
    if (g_CartoonDataSetSkilllRayAddr) MH_RemoveHook(g_CartoonDataSetSkilllRayAddr);
    if (g_CartoonDataPacketSkillRayAddr) MH_RemoveHook(g_CartoonDataPacketSkillRayAddr);
    if (g_SClientHitInfoCtorAddr) MH_RemoveHook(g_SClientHitInfoCtorAddr);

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
