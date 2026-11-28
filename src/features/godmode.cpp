#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"

namespace {
Il2CppMethod* s_getHPMax = nullptr;
Il2CppMethod* s_setHP = nullptr;
Il2CppMethod* s_getShieldMax = nullptr;
Il2CppMethod* s_setShield = nullptr;
Il2CppMethod* s_getArmorMax = nullptr;
Il2CppMethod* s_setArmor = nullptr;

volatile LONG64 s_maxHP = 0, s_maxShield = 0, s_maxArmor = 0;
volatile LONG s_revives = 0;

int s_stateComOff = 0x138;
int s_isDeadOff = 0x99;

GameHook hkPropChange{ "", "NewPlayerObject", "PropChange", 1 };
GameHook hkDeadView{ "", "NewPlayerObject", "DeadView", 0 };

void RestoreVitals(Il2CppObject* prop) {
    if (!prop) return;
    int64_t v;
    if (il2::Get(s_getHPMax, prop, v)) { s_maxHP = v; il2::Set(s_setHP, prop, v); }
    if (il2::Get(s_getShieldMax, prop, v)) { s_maxShield = v; il2::Set(s_setShield, prop, v); }
    if (il2::Get(s_getArmorMax, prop, v)) { s_maxArmor = v; il2::Set(s_setArmor, prop, v); }
}

void ClearDead(void* playerObj) {
    if (!playerObj) return;
    auto stateCom = *(void**)((char*)playerObj + s_stateComOff);
    if (!stateCom) return;
    auto deadPtr = (bool*)((char*)stateCom + s_isDeadOff);
    if (*deadPtr) {
        *deadPtr = false;
        InterlockedIncrement(&s_revives);
    }
}

void DeadViewDetour(void* self) {
    hkDeadView.Hit();
    if (g_MaxDefense && IsLocalPlayer(self)) {
        ClearDead(self);
        RestoreVitals(GetPlayerProp(self));
        return;
    }
    hkDeadView.Orig<void (*)(void*)>()(self);
}

void PropChangeDetour(void* self, void* args) {
    hkPropChange.Hit();
    hkPropChange.Orig<void (*)(void*, void*)>()(self, args);
    if (g_MaxDefense && IsLocalPlayer(self)) {
        __try {
            ClearDead(self);
            RestoreVitals(GetPlayerProp(self));
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}
}

void Godmode::Init() {
    auto playerProp = il2::Class(g_ImgCSharp, "", "PlayerProp");
    s_getHPMax = il2::Method(playerProp, "get_HPMax", 0);
    s_setHP = il2::Method(playerProp, "set_HP", 1);
    s_getShieldMax = il2::Method(playerProp, "get_ShieldMax", 0);
    s_setShield = il2::Method(playerProp, "set_Shield", 1);
    s_getArmorMax = il2::Method(playerProp, "get_ArmorMax", 0);
    s_setArmor = il2::Method(playerProp, "set_Armor", 1);

    auto npo = il2::Class(g_ImgCSharp, "", "NewPlayerObject");
    s_stateComOff = il2::FieldOffset(npo, "StateCom", s_stateComOff);

    auto ocState = il2::Class(g_ImgCSharp, "", "OCState");
    s_isDeadOff = il2::FieldOffset(ocState, "isDead", s_isDeadOff);

    if (s_stateComOff != 0x138)
        ModLog("[GFR Mod] offset NewPlayerObject.StateCom moved 0x138 -> 0x%x\n", s_stateComOff);
    if (s_isDeadOff != 0x99)
        ModLog("[GFR Mod] offset OCState.isDead moved 0x99 -> 0x%x\n", s_isDeadOff);

    AddHook(hkPropChange, &PropChangeDetour);
    AddHook(hkDeadView, &DeadViewDetour);
}

void Godmode::Tick(Il2CppObject* localPlayer) {
    __try {
        ClearDead(localPlayer);
        RestoreVitals(GetPlayerProp(localPlayer));
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void Godmode::LogStatus() {
    ModLog("[GFR Mod] godmode: max hp/shield/armor=%lld/%lld/%lld revives=%ld deadView=%ld\n",
        s_maxHP, s_maxShield, s_maxArmor, s_revives, hkDeadView.calls);
}
