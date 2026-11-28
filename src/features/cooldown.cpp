#include "features.h"
#include "settings.h"
#include "../hooks/hooks.h"

namespace {
Il2CppMethod* s_SetNocd = nullptr;
Il2CppMethod* s_GetManager = nullptr;
Il2CppMethod* s_ClearAll = nullptr;
bool s_applied = false;

GameHook hkSkillCDIsZero{ "", "CoolDownManager", "SkillCDIsZero", 1, 0xab2250 };
GameHook hkGetSkillReady{ "", "CoolDownManager", "GetSkillReady", 2, 0xab15a0 };
GameHook hkHeroShiftReady{ "", "CoolDownManager", "HeroShiftReady", 1, 0xab1b80 };
GameHook hkHeroSkillReady{ "", "CoolDownManager", "HeroSkillReady", 0, 0xab1d10 };

bool SkillCDIsZeroDetour(void* self, int skillId) {
    hkSkillCDIsZero.Hit();
    return g_NoCooldown || hkSkillCDIsZero.Orig<bool (*)(void*, int)>()(self, skillId);
}

bool GetSkillReadyDetour(void* self, void* skill, bool* outFlag) {
    hkGetSkillReady.Hit();
    if (!g_NoCooldown) return hkGetSkillReady.Orig<bool (*)(void*, void*, bool*)>()(self, skill, outFlag);
    if (outFlag) *outFlag = false;
    return true;
}

bool HeroShiftReadyDetour(void* self, bool* outFlag) {
    hkHeroShiftReady.Hit();
    if (!g_NoCooldown) return hkHeroShiftReady.Orig<bool (*)(void*, bool*)>()(self, outFlag);
    if (outFlag) *outFlag = false;
    return true;
}

bool HeroSkillReadyDetour(void* self) {
    hkHeroSkillReady.Hit();
    return g_NoCooldown || hkHeroSkillReady.Orig<bool (*)(void*)>()(self);
}
}

void Cooldown::Init() {
    s_SetNocd = il2::Method(il2::Class(g_ImgCSharp, "", "GMStateManager"), "SetNocd", 1);
    auto manager = il2::Class(g_ImgCSharp, "", "CoolDownManager");
    s_GetManager = il2::Method(manager, "get_Get", 0);
    s_ClearAll = il2::Method(manager, "ClearAll", 0);

    AddHook(hkSkillCDIsZero, &SkillCDIsZeroDetour);
    AddHook(hkGetSkillReady, &GetSkillReadyDetour);
    AddHook(hkHeroShiftReady, &HeroShiftReadyDetour);
    AddHook(hkHeroSkillReady, &HeroSkillReadyDetour);
}

void Cooldown::Tick() {
    if (!g_NoCooldown && !s_applied) return;
    il2::Set(s_SetNocd, nullptr, g_NoCooldown);
    s_applied = g_NoCooldown;
    if (!g_NoCooldown) return;

    if (auto manager = il2::Invoke(s_GetManager, nullptr)) il2::Invoke(s_ClearAll, manager);
}
