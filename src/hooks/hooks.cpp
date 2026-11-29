#include "hooks.h"
#include "../core/log.h"
#include "../features/settings.h"
#include "../game/game.h"
#include "../render/dx11.h"
#include <MinHook.h>
#include <cstdio>
#include <vector>

namespace {
struct Entry {
    GameHook* hook;
    void* detour;
};
std::vector<Entry> s_hooks;
DWORD s_modThreadId = 0;
}

void AddHookRaw(GameHook& hook, void* detour) {
    s_hooks.push_back({ &hook, detour });
}

void MarkModThread() { s_modThreadId = GetCurrentThreadId(); }
bool IsModThread() { return GetCurrentThreadId() == s_modThreadId; }

bool InstallHooks() {
    if (MH_Initialize() != MH_OK) {
        ModLog("[GFR Mod] Failed to initialize MinHook\n");
        return false;
    }

    int installed = 0;
    for (auto& e : s_hooks) {
        auto& h = *e.hook;
        void* target = nullptr;
        if (h.nativeRva != 0) {
            auto base = (uintptr_t)GetModuleHandleA("GameAssembly.dll");
            target = (void*)(base + h.nativeRva);
        } else {
            target = il2::Resolve(g_ImgCSharp, h.ns, h.klass, h.method, h.argc);
        }
        if (!target) continue;
        MH_STATUS st = MH_CreateHook(target, e.detour, &h.original);
        if (st != MH_OK) {
            ModLog("[GFR Mod] hook FAILED %s.%s (MinHook %d)\n", h.klass, h.method, (int)st);
            continue;
        }
        installed++;
    }

    MH_STATUS st = MH_EnableHook(MH_ALL_HOOKS);
    if (st != MH_OK) ModLog("[GFR Mod] MH_EnableHook returned %d\n", (int)st);

    g_HooksInstalled.store(true, std::memory_order_release);
    ModLog("[GFR Mod] %d/%zu game hooks installed\n", installed, s_hooks.size());
    return installed == (int)s_hooks.size();
}

void RemoveHooks() {
    g_ShuttingDown.store(true, std::memory_order_release);
    g_HooksInstalled.store(false, std::memory_order_release);
    Sleep(100);

    MH_DisableHook(MH_ALL_HOOKS);
    Sleep(50);
    CleanupDX11();
    Sleep(50);
    MH_Uninitialize();

}

