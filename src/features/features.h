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
void Tick(Il2CppObject* localPlayer);
void LogStatus();
}

namespace Cooldown {
void Init();
void Tick();
}

namespace Ammo {
void Init();
void Tick();
}

namespace NoRecoil {
void Init();
}
