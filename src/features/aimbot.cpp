#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"
#include <cmath>

namespace {
constexpr float kMaxAimAngleDeg = 60.0f;
constexpr int kMaxMonstersScanned = 15;

struct Target {
    Vector3 pos;
    bool valid;
};
Target s_target = {};

constexpr float kFallbackHeightOffset = 1.2f;

struct ScanStats {
    int monsters, noBodyPart, noWeakPoint, outOfFov, occluded;
    int weakHit, fallbackHit;
    bool hasTarget;
};
ScanStats s_stats = {};
volatile LONG s_redirects = 0;
volatile LONG s_misses = 0;

int s_headWeakOff = 0x50;
int s_selfWeakOff = 0x40;
int s_headCenterOff = 0x60;

Il2CppMethod* s_ListGetCount = nullptr;
Il2CppMethod* s_ListGetItem = nullptr;

GameHook hkEnableCtrl{ "SkillBolt", "RayCastCartoon", "EnableCtrl", 16 };
GameHook hkEnable{ "SkillBolt", "RayCastCartoon", "Enable", 14 };

typedef void (*EnableCtrl_t)(void*, void*, Vector3*, Vector3*, Vector3*, int, float, float, int, void*, float, void*, float, float, float, int, int);
typedef void (*Enable_t)(void*, void*, Vector3*, Vector3*, Vector3*, int, float, float, int, void*, float, void*, float, float, float);

void SetTarget(const Vector3* pos) {
    AcquireSRWLockExclusive(&g_TargetLock);
    s_target.valid = pos != nullptr;
    if (pos) s_target.pos = *pos;
    ReleaseSRWLockExclusive(&g_TargetLock);
}

bool GetTarget(Vector3& out) {
    if (g_ShuttingDown.load(std::memory_order_acquire)) return false;
    AcquireSRWLockShared(&g_TargetLock);
    bool valid = s_target.valid;
    if (valid) out = s_target.pos;
    ReleaseSRWLockShared(&g_TargetLock);
    return valid;
}

void* GetAimTransform(void* bodyPart) {
    void* trans = *(void**)((char*)bodyPart + s_headWeakOff);
    if (trans) return trans;
    trans = *(void**)((char*)bodyPart + s_selfWeakOff);
    if (trans) return trans;
    trans = *(void**)((char*)bodyPart + s_headCenterOff);
    return trans;
}

void Scan(const Vector3& camPos, const Vector3& camFwd) {
    ScanStats stats = {};
    Vector3 best = {};
    float bestAngle = kMaxAimAngleDeg;

    auto monsters = GetMonsters();
    if (monsters && !s_ListGetCount) {
        auto listClass = *(Il2CppClass**)monsters;
        s_ListGetCount = il2::Method(listClass, "get_Count", 0);
        s_ListGetItem = il2::Method(listClass, "get_Item", 1);
    }

    int count = 0;
    if (monsters) il2::Get(s_ListGetCount, monsters, count);
    stats.monsters = count;
    if (count > kMaxMonstersScanned) count = kMaxMonstersScanned;

    for (int i = 0; i < count; i++) {
        void* args[] = { &i };
        auto monster = il2::Invoke(s_ListGetItem, monsters, args);
        if (!monster) continue;

        auto bodyPart = *(void**)((char*)monster + g_Off.bodyPartCom);
        if (!bodyPart) { stats.noBodyPart++; continue; }

        Vector3 pos;
        void* aimTrans = GetAimTransform(bodyPart);
        bool usedFallback = false;
        if (!aimTrans) {
            auto gameTrans = *(void**)((char*)monster + g_Off.gameTrans);
            aimTrans = gameTrans;
            usedFallback = true;
        }
        if (!GetTransformPosition(aimTrans, pos)) { stats.noWeakPoint++; continue; }
        if (usedFallback) {
            pos.y += kFallbackHeightOffset;
            stats.fallbackHit++;
        } else {
            stats.weakHit++;
        }

        Vector3 to = { pos.x - camPos.x, pos.y - camPos.y, pos.z - camPos.z };
        float dist = sqrtf(to.x * to.x + to.y * to.y + to.z * to.z);
        if (dist < 0.5f) continue;

        float dot = (camFwd.x * to.x + camFwd.y * to.y + camFwd.z * to.z) / dist;
        float angle = acosf(fmaxf(-1.0f, fminf(1.0f, dot))) * 57.2958f;
        if (angle >= kMaxAimAngleDeg) { stats.outOfFov++; continue; }
        if (angle >= bestAngle) continue;

        bestAngle = angle;
        best = pos;
        stats.hasTarget = true;
    }

    SetTarget(stats.hasTarget ? &best : nullptr);
    s_stats = stats;
}

void Redirect(Vector3* end) {
    if (!g_SilentAimEnabled || !end) return;
    Vector3 target;
    if (GetTarget(target)) {
        *end = target;
        InterlockedIncrement(&s_redirects);
    } else {
        InterlockedIncrement(&s_misses);
    }
}

float BulletSpeed(float speed) {
    return g_FastBullet ? speed * g_BulletSpeedMultiplier : speed;
}

void EnableCtrlDetour(void* self, void* skill, Vector3* start, Vector3* showStart, Vector3* end,
    int pierce, float distance, float speed, int targetType, void* effect, float liveTime,
    void* trailEffect, float effectLiveTime, float radius, float flyOverDis, int passId, int extCheck) {
    hkEnableCtrl.Hit();
    Redirect(end);
    hkEnableCtrl.Orig<EnableCtrl_t>()(self, skill, start, showStart, end, pierce, distance, BulletSpeed(speed),
        targetType, effect, liveTime, trailEffect, effectLiveTime, radius, flyOverDis, passId, extCheck);
}

void EnableDetour(void* self, void* skill, Vector3* start, Vector3* checkStart, Vector3* end,
    int pierce, float distance, float speed, int targetType, void* effect, float liveTime,
    void* trailEffect, float effectLiveTime, float radius, float flyOverDis) {
    hkEnable.Hit();
    Redirect(end);
    hkEnable.Orig<Enable_t>()(self, skill, start, checkStart, end, pierce, distance, BulletSpeed(speed),
        targetType, effect, liveTime, trailEffect, effectLiveTime, radius, flyOverDis);
}
}

void Aimbot::Init() {
    auto bodyPartClass = il2::Class(g_ImgCSharp, "", "OCBodyPart");
    if (bodyPartClass) {
        s_selfWeakOff = il2::FieldOffset(bodyPartClass, "selfWeak", s_selfWeakOff);
        s_headWeakOff = il2::FieldOffset(bodyPartClass, "headWeak", s_headWeakOff);
        s_headCenterOff = il2::FieldOffset(bodyPartClass, "headCenter", s_headCenterOff);
        ModLog("[GFR Mod] OCBodyPart offsets: selfWeak=0x%x headWeak=0x%x headCenter=0x%x\n",
            s_selfWeakOff, s_headWeakOff, s_headCenterOff);
    }

    AddHook(hkEnableCtrl, &EnableCtrlDetour);
    AddHook(hkEnable, &EnableDetour);
}

void Aimbot::Tick() {
    if (!g_SilentAimEnabled) return;
    Vector3 camPos, camFwd;
    if (!GetCameraRay(camPos, camFwd)) return;

    __try {
        Scan(camPos, camFwd);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        SetTarget(nullptr);
    }
}

void Aimbot::ClearTarget() {
    SetTarget(nullptr);
}

void Aimbot::LogStatus() {
    ModLog("[GFR Mod] aimbot: monsters=%d weak=%d fallback=%d noWeak=%d outFov=%d target=%d | redirects=%ld misses=%ld\n",
        s_stats.monsters, s_stats.weakHit, s_stats.fallbackHit, s_stats.noWeakPoint, s_stats.outOfFov,
        s_stats.hasTarget ? 1 : 0, s_redirects, s_misses);
}
