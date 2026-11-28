#include "features.h"
#include "settings.h"

namespace {
Il2CppMethod* s_SetNoCostBullet = nullptr;
bool s_applied = false;
}

void Ammo::Init() {
    s_SetNoCostBullet = il2::Method(il2::Class(g_ImgCSharp, "", "GMStateManager"), "SetNoCostBullet", 1);
}

void Ammo::Tick() {
    if (!g_InfiniteAmmo && !s_applied) return;
    il2::Set(s_SetNoCostBullet, nullptr, g_InfiniteAmmo);
    s_applied = g_InfiniteAmmo;
}
