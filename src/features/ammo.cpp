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
}

void Ammo::Init() {
    auto gm = il2::Class(g_ImgCSharp, "", "GMStateManager");
    s_SetNoCostBullet = il2::Method(gm, "SetNoCostBullet", 1);

    AddHook(hkGetNoCost, &GetNoCostDetour);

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
