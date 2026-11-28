#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"

namespace {
void* s_nocdField = nullptr;
Il2CppMethod* s_GetManager = nullptr;
Il2CppMethod* s_ClearAll = nullptr;
bool s_applied = false;
volatile LONG s_addCDBlocked = 0;

GameHook hkAddCD{ "", "CoolDownManager", "AddCD", 10 };

typedef void (*AddCD_t)(void*, int, int, float, float, float, int, int, bool, int, bool);

void AddCDDetour(void* self, int a1, int a2, float a3, float a4, float a5, int a6, int a7, bool a8, int a9, bool a10) {
    hkAddCD.Hit();
    if (g_NoCooldown) {
        InterlockedIncrement(&s_addCDBlocked);
        return;
    }
    hkAddCD.Orig<AddCD_t>()(self, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10);
}
}

void Cooldown::Init() {
    auto gmState = il2::Class(g_ImgCSharp, "", "GMStateManager");
    s_nocdField = il2cpp_class_get_field_from_name(gmState, "nocd");

    auto manager = il2::Class(g_ImgCSharp, "", "CoolDownManager");
    s_GetManager = il2::Method(manager, "get_Get", 0);
    s_ClearAll = il2::Method(manager, "ClearAll", 0);

    AddHook(hkAddCD, &AddCDDetour);
}

void Cooldown::Tick() {
    if (!g_NoCooldown && !s_applied) return;

    if (s_nocdField) {
        bool val = g_NoCooldown;
        il2cpp_field_static_set_value(s_nocdField, &val);
    }

    s_applied = g_NoCooldown;
    if (!g_NoCooldown) return;

    if (auto mgr = il2::Invoke(s_GetManager, nullptr))
        il2::Invoke(s_ClearAll, mgr);
}
