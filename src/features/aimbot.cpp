#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"
#include <cmath>
#include <cstdio>

namespace {
constexpr float kMaxAimAngleDeg = 60.0f;
constexpr int kMaxMonstersScanned = 15;

struct Target {
    Vector3 pos;
    bool valid;
};
Target s_target = {};

struct ScanStats {
    int monsters, noBodyPart, noWeakPoint, outOfFov, occluded;
    int weakFound, noWeakBone;
    bool hasTarget;
};
ScanStats s_stats = {};
volatile LONG s_redirects = 0;
volatile LONG s_misses = 0;

Il2CppMethod* s_GetWeakTrans = nullptr;

Il2CppMethod* s_ListGetCount = nullptr;
Il2CppMethod* s_ListGetItem = nullptr;

GameHook hkEnableCtrl{ "SkillBolt", "RayCastCartoon", "EnableCtrl", 16 };
GameHook hkEnable{ "SkillBolt", "RayCastCartoon", "Enable", 14 };

GameHook hkPartIndex{ "", "Mon_Hit_Part", "GetIndexByPartName", 1 };
GameHook hkSetPerformCD{ "", "ASBaseShoot", "SetPerformCD", 0 };

constexpr int kPerformCDOffset = 0x34;

// GO_ENUM.MONSTER_PART values; 0 means the name matched no part.
constexpr int kPartWeakness = 2;
constexpr int kMaxPartIndex = 32;
// Untagged, limbs, body, stomach and guns. Shields, barriers, explosive and attached parts keep their own rules.
constexpr unsigned kOrdinaryPartMask =
    (1u << 1) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7) |
    (1u << 10) | (1u << 11) | (1u << 12) | (1u << 14) | (1u << 15);

volatile LONG s_forcedWeakHits = 0;
volatile LONG s_partSeen[kMaxPartIndex] = {};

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

// The weak point fields on OCBodyPart are lazy caches, so ask the game to resolve them.
// A monster with no weak point bone gets its root transform back; that is not a weak point.
void* GetWeakTransform(void* monster, void* bodyPart, ScanStats& stats) {
    bool mainPlayerPath = false, requireActive = false, useOverride = false;
    void* args[] = { &mainPlayerPath, &requireActive, &useOverride };
    void* trans = il2::Invoke(s_GetWeakTrans, bodyPart, args);
    if (!trans) { stats.noWeakPoint++; return nullptr; }
    if (trans == *(void**)((char*)monster + g_Off.gameTrans)) { stats.noWeakBone++; return nullptr; }
    stats.weakFound++;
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
        void* aimTrans = GetWeakTransform(monster, bodyPart, stats);
        if (!aimTrans) continue;
        if (!GetTransformPosition(aimTrans, pos)) { stats.noWeakPoint++; continue; }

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

// Runs when hits are packed for the server, so it covers every weapon type.
int PartIndexDetour(void* partName, void* method) {
    hkPartIndex.Hit();
    int part = hkPartIndex.Orig<int (*)(void*, void*)>()(partName, method);
    if (part >= 0 && part < kMaxPartIndex) InterlockedIncrement(&s_partSeen[part]);
    if (!g_AlwaysWeakHit || part <= 0 || part >= kMaxPartIndex) return part;
    if (!(kOrdinaryPartMask & (1u << part))) return part;
    InterlockedIncrement(&s_forcedWeakHits);
    return kPartWeakness;
}

float BulletSpeed(float speed) {
    return g_FastBullet ? speed * g_BulletSpeedMultiplier : speed;
}

void SetPerformCDDetour(void* self, void* method) {
    hkSetPerformCD.Hit();
    hkSetPerformCD.Orig<void (*)(void*, void*)>()(self, method);
    if (g_RapidFire && self) {
        __try {
            *(float*)((char*)self + kPerformCDOffset) = 0.01f;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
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
    s_GetWeakTrans = il2::Method(bodyPartClass, "GetWeakTrans", 3);
    ModLog("[GFR Mod] aimbot: GetWeakTrans(3) %s\n", s_GetWeakTrans ? "resolved" : "MISSING");

    AddHook(hkEnableCtrl, &EnableCtrlDetour);
    AddHook(hkEnable, &EnableDetour);
    AddHook(hkPartIndex, &PartIndexDetour);
    AddHook(hkSetPerformCD, &SetPerformCDDetour);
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
    ModLog("[GFR Mod] aimbot: monsters=%d weakFound=%d noWeakBone=%d noWeak=%d outFov=%d target=%d | redirects=%ld misses=%ld\n",
        s_stats.monsters, s_stats.weakFound, s_stats.noWeakBone, s_stats.noWeakPoint, s_stats.outOfFov,
        s_stats.hasTarget ? 1 : 0, s_redirects, s_misses);
    char parts[256] = {};
    int len = 0;
    for (int i = 0; i < kMaxPartIndex && len < (int)sizeof(parts) - 16; i++)
        if (s_partSeen[i]) len += snprintf(parts + len, sizeof(parts) - len, " %d:%ld", i, s_partSeen[i]);
    ModLog("[GFR Mod] weakhit: enabled=%d forced=%ld | part index hits:%s\n",
        g_AlwaysWeakHit ? 1 : 0, s_forcedWeakHits, parts);
}
