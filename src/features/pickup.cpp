#include "features.h"
#include "settings.h"
#include "../hooks/hooks.h"

// Gold, essence, ammunition and the other drops that are collected on contact are collected inside
// one radius the client keeps: AutoDropTrigger.SetAutoPickRange(ratio), a static method, stores the
// ratio and publishes base radius x ratio. The game calls it when an effect changes the range. The
// hook multiplies what the game asks for, and Tick applies a changed setting at once. The logic does
// not check the distance of a pickup (cl_drop :: ValidPick), so this also works as a guest.
//
// Maintenance after a game update: found by name, AutoDropTrigger.SetAutoPickRange with 1 argument.
namespace {
constexpr DWORD kReapplyMs = 2000;

GameHook hkSetRange{ "", "AutoDropTrigger", "SetAutoPickRange", 1 };
using SetRange = void (*)(float ratio, void* method);

// The last ratio the game itself asked for; 1 until it asks.
float s_stockRatio = 1.0f;
float s_applied = 1.0f;
DWORD s_appliedAt = 0;

void SetRangeDetour(float ratio, void* method) {
    hkSetRange.Hit();
    s_stockRatio = ratio;
    s_applied = g_PickupRangeMultiplier;
    hkSetRange.Orig<SetRange>()(ratio * s_applied, method);
}

void Apply(float multiplier) {
    auto original = hkSetRange.Orig<SetRange>();
    if (!original) return;
    __try {
        original(s_stockRatio * multiplier, nullptr);
        s_applied = multiplier;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
}

void PickupRange::Init() {
    AddHook(hkSetRange, &SetRangeDetour);
}

// The base radius is only known once a run has created its trigger, so a wanted multiplier is put
// back every couple of seconds rather than once.
void PickupRange::Tick() {
    float wanted = g_PickupRangeMultiplier;
    DWORD now = GetTickCount();
    bool changed = wanted != s_applied;
    if (!changed && (wanted == 1.0f || now - s_appliedAt < kReapplyMs)) return;
    s_appliedAt = now;
    Apply(wanted);
}

void PickupRange::Shutdown() {
    if (s_applied != 1.0f) Apply(1.0f);
}
