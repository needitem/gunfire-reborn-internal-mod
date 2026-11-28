#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"

namespace {
// HP / Shield / Armor: each has a max getter, a setter, and a hook that clamps the setter.
struct Vital {
    const char* label;
    const char* getMaxName;
    const char* setName;
    GameHook hook;
    Il2CppMethod* getMax = nullptr;
    Il2CppMethod* set = nullptr;
    volatile LONG64 max = 0;
    volatile LONG blocked = 0;
};

Vital s_vitals[] = {
    { "hp", "get_HPMax", "set_HP", { "", "PlayerProp", "set_HP", 1 } },
    { "shield", "get_ShieldMax", "set_Shield", { "", "PlayerProp", "set_Shield", 1 } },
    { "armor", "get_ArmorMax", "set_Armor", { "", "PlayerProp", "set_Armor", 1 } },
};

GameHook hkIsIgnoredamage{ "", "NewPlayerObject", "IsIgnoredamage", 0 };
GameHook hkPropChange{ "", "NewPlayerObject", "PropChange", 1 };

void* volatile s_localProp = nullptr;
volatile bool s_restoring = false;

void RestoreVitals(Il2CppObject* prop) {
    if (!prop) return;
    for (auto& v : s_vitals) {
        int64_t max = 0;
        if (!il2::Get(v.getMax, prop, max)) continue;
        v.max = max;
        il2::Set(v.set, prop, max);
    }
}

template <int I>
void SetVitalDetour(void* self, int64_t value) {
    auto& v = s_vitals[I];
    // Our own restore calls land here too; count only the game's calls.
    bool fromGame = !IsModThread() && !s_restoring;
    if (fromGame) v.hook.Hit();
    if (g_MaxDefense && self == s_localProp && value < v.max) {
        if (fromGame) InterlockedIncrement(&v.blocked);
        value = v.max;
    }
    v.hook.Orig<void (*)(void*, int64_t)>()(self, value);
}

bool IsIgnoredamageDetour(void* self) {
    hkIsIgnoredamage.Hit();
    if (g_MaxDefense && IsLocalPlayer(self)) return true;
    return hkIsIgnoredamage.Orig<bool (*)(void*)>()(self);
}

void RestoreAfterPropChange(void* playerObject) {
    __try {
        s_restoring = true;
        RestoreVitals(GetPlayerProp(playerObject));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    s_restoring = false;
}

// Server-driven property updates arrive here, including the ones whose setters got inlined.
void PropChangeDetour(void* self, void* args) {
    hkPropChange.Hit();
    hkPropChange.Orig<void (*)(void*, void*)>()(self, args);
    if (g_MaxDefense && IsLocalPlayer(self)) RestoreAfterPropChange(self);
}
}

void Godmode::Init() {
    auto playerProp = il2::Class(g_ImgCSharp, "", "PlayerProp");
    for (auto& v : s_vitals) {
        v.getMax = il2::Method(playerProp, v.getMaxName, 0);
        v.set = il2::Method(playerProp, v.setName, 1);
    }
    AddHook(s_vitals[0].hook, &SetVitalDetour<0>);
    AddHook(s_vitals[1].hook, &SetVitalDetour<1>);
    AddHook(s_vitals[2].hook, &SetVitalDetour<2>);
    AddHook(hkIsIgnoredamage, &IsIgnoredamageDetour);
    AddHook(hkPropChange, &PropChangeDetour);
}

void Godmode::Tick(Il2CppObject* localPlayer) {
    auto prop = GetPlayerProp(localPlayer);
    s_localProp = prop;
    RestoreVitals(prop);
}

void Godmode::LogStatus() {
    ModLog("[GFR Mod] godmode: max hp/shield/armor=%lld/%lld/%lld blocked=%ld/%ld/%ld\n",
        s_vitals[0].max, s_vitals[1].max, s_vitals[2].max,
        s_vitals[0].blocked, s_vitals[1].blocked, s_vitals[2].blocked);
}
