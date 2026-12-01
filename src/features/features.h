#pragma once
#include "../game/game.h"

// Init resolves the feature's methods and registers its hooks (call before InstallHooks).
// Tick runs on the mod thread every loop iteration.

namespace Aimbot {
void Init();
void Tick();
void ClearTarget();
// Main thread, once per frame: keeps a single-shot weapon firing while the button is held.
void RepeatHeldShot();
}

namespace Godmode {
void Init();
void Tick();
void Shutdown();
}

namespace Ammo {
void Init();
void Tick();
}

namespace AutoFire {
void Tick();
void Shutdown();
}

namespace InfiniteJump {
void Init();
void Tick();
}

namespace NoRecoil {
void Init();
}

// Radius inside which contact drops (gold, essence, ammunition) are collected.
namespace PickupRange {
void Init();
void Tick();
void Shutdown();
}

// Adds victims to the hit lists the game sends to the logic: shots through walls and area hits.
namespace HitReport {
void Init();
const char* Status();
}
