#include "features.h"
#include "settings.h"

namespace {
Il2CppMethod* s_SetNoCostBullet = nullptr;
Il2CppMethod* s_SetNocd = nullptr;
bool s_ammoApplied = false;
bool s_cooldownApplied = false;
}

void Ammo::Init() {
    auto gm = il2::Class(g_ImgCSharp, "", "GMStateManager");
    s_SetNoCostBullet = il2::Method(gm, "SetNoCostBullet", 1);
    s_SetNocd = il2::Method(gm, "SetNocd", 1);
}

void Ammo::Tick() {
    if (g_InfiniteAmmo || s_ammoApplied) {
        il2::Set(s_SetNoCostBullet, nullptr, g_InfiniteAmmo);
        s_ammoApplied = g_InfiniteAmmo;
    }
    if (g_NoCooldown || s_cooldownApplied) {
        il2::Set(s_SetNocd, nullptr, g_NoCooldown);
        s_cooldownApplied = g_NoCooldown;
    }
}
