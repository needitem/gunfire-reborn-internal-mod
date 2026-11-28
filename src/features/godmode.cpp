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

GameHook hkSetShield{ "", "PlayerProp", "set_Shield", 1 };
GameHook hkIsIgnoredamage{ "", "NewPlayerObject", "IsIgnoredamage", 0, 0x84ddb0 };
GameHook hkPropChange{ "", "NewPlayerObject", "PropChange", 1 };

void* volatile s_localProp = nullptr;
volatile bool s_restoring = false;

void RestoreVitals(Il2CppObject* prop) {
    if (!prop) return;
    s_restoring = true;
    int64_t v;
    if (il2::Get(s_getHPMax, prop, v)) { s_maxHP = v; il2::Set(s_setHP, prop, v); }
    if (il2::Get(s_getShieldMax, prop, v)) { s_maxShield = v; il2::Set(s_setShield, prop, v); }
    if (il2::Get(s_getArmorMax, prop, v)) { s_maxArmor = v; il2::Set(s_setArmor, prop, v); }
    s_restoring = false;
}

void SetShieldDetour(void* self, int64_t value) {
    bool fromGame = !IsModThread() && !s_restoring;
    if (fromGame) hkSetShield.Hit();
    if (g_MaxDefense && self == s_localProp && value < s_maxShield)
        value = s_maxShield;
    hkSetShield.Orig<void (*)(void*, int64_t)>()(self, value);
}

bool IsIgnoredamageDetour(void* self) {
    hkIsIgnoredamage.Hit();
    if (g_MaxDefense && IsLocalPlayer(self)) return true;
    return hkIsIgnoredamage.Orig<bool (*)(void*)>()(self);
}

void PropChangeDetour(void* self, void* args) {
    hkPropChange.Hit();
    hkPropChange.Orig<void (*)(void*, void*)>()(self, args);
    if (g_MaxDefense && IsLocalPlayer(self)) {
        __try {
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

    AddHook(hkSetShield, &SetShieldDetour);
    AddHook(hkIsIgnoredamage, &IsIgnoredamageDetour);
    AddHook(hkPropChange, &PropChangeDetour);
}

void Godmode::Tick(Il2CppObject* localPlayer) {
    auto prop = GetPlayerProp(localPlayer);
    s_localProp = prop;
    RestoreVitals(prop);
}

void Godmode::LogStatus() {
    ModLog("[GFR Mod] godmode: max hp/shield/armor=%lld/%lld/%lld\n", s_maxHP, s_maxShield, s_maxArmor);
}
