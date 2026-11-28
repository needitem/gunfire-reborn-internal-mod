#pragma once
#include <Windows.h>

// One game-method hook. Define it once in the feature that owns it and register it with AddHook;
// resolving, installing, removing and call counting all happen in hooks.cpp.
struct GameHook {
    const char* ns;
    const char* klass;
    const char* method;
    int argc;
    uintptr_t nativeRva = 0;

    void* original = nullptr;
    volatile LONG calls = 0;

    // A hook that installs but never counts a call is inlined or unused by the game.
    void Hit() { InterlockedIncrement(&calls); }

    template <class Fn>
    Fn Orig() const { return (Fn)original; }
};

void AddHookRaw(GameHook& hook, void* detour);

template <class Fn>
void AddHook(GameHook& hook, Fn* detour) { AddHookRaw(hook, (void*)detour); }

bool InstallHooks();
void RemoveHooks();
void LogHookStats();

void MarkModThread();
bool IsModThread();
