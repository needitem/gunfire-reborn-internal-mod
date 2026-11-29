#pragma once
#include "../game/game.h"

// Init resolves the feature's methods and registers its hooks (call before InstallHooks).
// Tick runs on the mod thread every loop iteration.

namespace Aimbot {
void Init();
void Tick();
void ClearTarget();
void LogStatus();
// Main thread, once per frame: keeps a single-shot weapon firing while the button is held.
void RepeatHeldShot();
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
