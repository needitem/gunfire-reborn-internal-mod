#pragma once
#include "../game/game.h"

// Init resolves the feature's methods and registers its hooks (call before InstallHooks).
// Tick runs on the mod thread every loop iteration.

namespace Aimbot {
void Init();
void Tick();
void ClearTarget();
void LogStatus();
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

// Works from its own main-thread hook, so it has no Tick.
namespace RelicUpgrade {
void Init();
}

namespace NoRecoil {
void Init();
}
