#pragma once
#include "../game/game.h"

// Init resolves the feature's methods and registers its hooks (call before InstallHooks).
// Tick runs on the mod thread every loop iteration.

namespace Aimbot {
void Init();
void Tick();
void ClearTarget();
void LogStatus();
// Rapid Fire cooldown of the weapon in use as a fraction of its own; 1 while off.
float RapidFireScale();
}

namespace Godmode {
void Init();
void Tick();
void Shutdown();
void LogStatus();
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
