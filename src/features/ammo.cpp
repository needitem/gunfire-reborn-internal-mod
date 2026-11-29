#include <intrin.h>
#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"

namespace {
Il2CppMethod* s_SetNoCostBullet = nullptr;
bool s_ammoApplied = false;

// HeroEquipWeapon is a static class: its fields live in static storage and its methods take no self.
void* s_grenadeAmountField = nullptr;
void* s_grenadeMaxField = nullptr;

// The game clears noCostBullet on every player prop update, so a flag set from the mod loop loses the
// race now and then. Answering the query itself has no such window.
GameHook hkGetNoCost{ "", "GMStateManager", "GetNoCostBullet", 0 };

bool GetNoCostDetour(void* method) {
    hkGetNoCost.Hit();
    if (g_InfiniteAmmo) return true;
    return hkGetNoCost.Orig<bool (*)(void*)>()(method);
}

// Diagnostic: who asks for a reload while Infinite Ammo is on.
GameHook hkOnReloadBullet{ "", "HeroAttackCtrl", "OnReloadBullet", 2 };
GameHook hkReloadBullet{ "", "BulletReloadCompoent", "ReloadBullet", 3 };
volatile LONG s_reloadLogs = 0;
constexpr int kMaxReloadLogs = 40;

void LogReload(const char* what, void* caller, int a, int b) {
    if (!g_InfiniteAmmo || s_reloadLogs >= kMaxReloadLogs) return;
    InterlockedIncrement(&s_reloadLogs);
    uintptr_t base = (uintptr_t)GetModuleHandleA("GameAssembly.dll");
    ModLog("[GFR Mod] reload: %s caller=GameAssembly+0x%llx a=%d b=%d t=%lu\n", what,
        (unsigned long long)((uintptr_t)caller - base), a, b, GetTickCount());
}

bool OnReloadBulletDetour(int weaponId, void* reason, void* method) {
    hkOnReloadBullet.Hit();
    bool result = hkOnReloadBullet.Orig<bool (*)(int, void*, void*)>()(weaponId, reason, method);
    LogReload("OnReloadBullet", _ReturnAddress(), weaponId, result ? 1 : 0);
    return result;
}

bool ReloadBulletDetour(void* self, bool a, int b, bool c, void* method) {
    hkReloadBullet.Hit();
    bool result = hkReloadBullet.Orig<bool (*)(void*, bool, int, bool, void*)>()(self, a, b, c, method);
    LogReload("ReloadBullet", _ReturnAddress(), b, result ? 1 : 0);
    return result;
}
}

void Ammo::Init() {
    auto gm = il2::Class(g_ImgCSharp, "", "GMStateManager");
    s_SetNoCostBullet = il2::Method(gm, "SetNoCostBullet", 1);

    AddHook(hkGetNoCost, &GetNoCostDetour);
    AddHook(hkOnReloadBullet, &OnReloadBulletDetour);
    AddHook(hkReloadBullet, &ReloadBulletDetour);

    if (auto equip = il2::Class(g_ImgCSharp, "", "HeroEquipWeapon")) {
        s_grenadeAmountField = il2cpp_class_get_field_from_name(equip, "m_GrenadeAmount");
        s_grenadeMaxField = il2cpp_class_get_field_from_name(equip, "m_GrenadeMaxAmount");
    }
    ModLog("[GFR Mod] grenade: static fields amount=%p max=%p\n", s_grenadeAmountField, s_grenadeMaxField);
}

void Ammo::Tick() {
    if (g_InfiniteAmmo || s_ammoApplied) {
        il2::Set(s_SetNoCostBullet, nullptr, g_InfiniteAmmo);
        s_ammoApplied = g_InfiniteAmmo;
    }

    if (g_InfiniteGrenade && s_grenadeAmountField && s_grenadeMaxField) {
        int amount = 0, maxAmount = 0;
        il2cpp_field_static_get_value(s_grenadeAmountField, &amount);
        il2cpp_field_static_get_value(s_grenadeMaxField, &maxAmount);
        if (maxAmount > 0 && amount < maxAmount) il2cpp_field_static_set_value(s_grenadeAmountField, &maxAmount);
    }
}
