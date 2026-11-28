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
volatile LONG s_blocked = 0;

GameHook hkPropChange{ "", "NewPlayerObject", "PropChange", 1 };
GameHook hkUpdatePropValue{ "", "PropObject", "UpdatePropValue", 5 };

void* volatile s_localProp = nullptr;

void RestoreVitals(Il2CppObject* prop) {
    if (!prop) return;
    int64_t v;
    if (il2::Get(s_getHPMax, prop, v)) { s_maxHP = v; il2::Set(s_setHP, prop, v); }
    if (il2::Get(s_getShieldMax, prop, v)) { s_maxShield = v; il2::Set(s_setShield, prop, v); }
    if (il2::Get(s_getArmorMax, prop, v)) { s_maxArmor = v; il2::Set(s_setArmor, prop, v); }
}

bool IsProtectedKey(void* ilStr) {
    if (!ilStr) return false;
    auto chars = (wchar_t*)((char*)ilStr + 0x14);
    int len = *(int*)((char*)ilStr + 0x10);
    if (len == 2 && chars[0] == L'H' && chars[1] == L'P') return true;
    if (len == 5 && chars[0] == L'A' && chars[1] == L'r' && chars[2] == L'm' && chars[3] == L'o' && chars[4] == L'r') return true;
    if (len == 6 && chars[0] == L'S' && chars[1] == L'h' && chars[2] == L'i' && chars[3] == L'e' && chars[4] == L'l' && chars[5] == L'd') return true;
    return false;
}

typedef void (*UpdatePropValue_t)(void*, void*, void*, int, bool, bool);

void UpdatePropValueDetour(void* self, void* key, void* value, int p3, bool p4, bool p5) {
    hkUpdatePropValue.Hit();
    if (g_MaxDefense && self == s_localProp && IsProtectedKey(key)) {
        InterlockedIncrement(&s_blocked);
        return;
    }
    hkUpdatePropValue.Orig<UpdatePropValue_t>()(self, key, value, p3, p4, p5);
}

void PropChangeDetour(void* self, void* args) {
    hkPropChange.Hit();
    hkPropChange.Orig<void (*)(void*, void*)>()(self, args);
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

    AddHook(hkPropChange, &PropChangeDetour);
    AddHook(hkUpdatePropValue, &UpdatePropValueDetour);
}

void Godmode::Tick(Il2CppObject* localPlayer) {
    auto prop = GetPlayerProp(localPlayer);
    s_localProp = prop;
    RestoreVitals(prop);
}

void Godmode::LogStatus() {
    ModLog("[GFR Mod] godmode: max hp/shield/armor=%lld/%lld/%lld blocked=%ld\n",
        s_maxHP, s_maxShield, s_maxArmor, s_blocked);
}
