#include "features.h"
#include "settings.h"
#include "../hooks/hooks.h"

namespace {
GameHook hkCameraRecoil{ "", "CameraCtrl", "Recoil", 0 };
GameHook hkSightRecoil{ "", "Sight_logic", "Recoil", 0 };
GameHook hkBulletRecoil{ "", "Sight_logic", "BulletRecoil", 0 };
GameHook hkMotionRecoil{ "", "WeaponMotionCtrl", "ApplyRecoil", 0 };
GameHook hkCurDis{ "", "Sight_logic", "GetCurDis", 0 };
GameHook hkTraceRadius{ "", "Sight_logic", "GetCurBulletTraceRadius", 0 };

template <GameHook& H>
void RecoilDetour(void* self) {
    H.Hit();
    if (!g_NoRecoil) H.Orig<void (*)(void*)>()(self);
}

template <GameHook& H>
float SpreadDetour(void* self) {
    H.Hit();
    return g_NoSpread ? 0.0f : H.Orig<float (*)(void*)>()(self);
}
}

void NoRecoil::Init() {
    AddHook(hkCameraRecoil, &RecoilDetour<hkCameraRecoil>);
    AddHook(hkSightRecoil, &RecoilDetour<hkSightRecoil>);
    AddHook(hkBulletRecoil, &RecoilDetour<hkBulletRecoil>);
    AddHook(hkMotionRecoil, &RecoilDetour<hkMotionRecoil>);
    AddHook(hkCurDis, &SpreadDetour<hkCurDis>);
    AddHook(hkTraceRadius, &SpreadDetour<hkTraceRadius>);
}
