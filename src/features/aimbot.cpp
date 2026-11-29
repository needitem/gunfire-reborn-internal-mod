#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"
#include <cmath>
#include <cstring>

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

GameHook hkIsWeakHit{ "SkillBolt", "SkillFunction", "IsWeakHit", 1 };
GameHook hkCalHitInfo{ "SkillBolt", "SkillFunction", "CTCalHitInfo", 3 };
GameHook hkDelegateCalHitInfo{ "SkillBolt", "SkillFunction", "CDelegateTCalHitInfo", 2 };
GameHook hkPartIndex{ "", "Mon_Hit_Part", "GetIndexByPartName", 1 };

constexpr int kWeakPartIndex = 2;
constexpr int kMaxPartNamesLogged = 8;

Il2CppMethod* s_GetPartNameByIndex = nullptr;
void* s_weakPartName = nullptr;
int s_hitPartOff = 0x18;
int s_hitLifeOff = 0x20;
volatile LONG s_forcedWeakHits = 0;
volatile LONG s_naturalWeakHits = 0;
volatile LONG s_partNameCount = 0;
char s_partNames[kMaxPartNamesLogged][24] = {};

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

bool IsWeakPart(void* partName) {
    return hkIsWeakHit.Orig<bool (*)(void*, void*)>()(partName, nullptr);
}

bool IsWeakHitDetour(void* partName, void* method) {
    hkIsWeakHit.Hit();
    return hkIsWeakHit.Orig<bool (*)(void*, void*)>()(partName, method);
}

// Keeps the first few distinct hit part names for the status log.
void RememberPartName(void* partName) {
    if (!partName) return;
    int len = *(int*)((char*)partName + 0x10);
    auto chars = (wchar_t*)((char*)partName + 0x14);
    char name[24] = {};
    for (int i = 0; i < len && i < 23; i++) name[i] = chars[i] < 0x80 ? (char)chars[i] : '?';

    LONG count = s_partNameCount;
    if (count >= kMaxPartNamesLogged) return;
    for (LONG i = 0; i < count; i++)
        if (strcmp(s_partNames[i], name) == 0) return;
    LONG slot = InterlockedIncrement(&s_partNameCount) - 1;
    if (slot < kMaxPartNamesLogged) memcpy(s_partNames[slot], name, sizeof(name));
}

void ForceWeakHit(void* hitInfo) {
    if (!hitInfo || !hkIsWeakHit.original) return;
    void** partName = (void**)((char*)hitInfo + s_hitPartOff);
    RememberPartName(*partName);
    if (!*(bool*)((char*)hitInfo + s_hitLifeOff)) return;
    if (*partName && IsWeakPart(*partName)) { InterlockedIncrement(&s_naturalWeakHits); return; }
    if (!g_AlwaysWeakHit || !s_weakPartName) return;
    *partName = s_weakPartName;
    InterlockedIncrement(&s_forcedWeakHits);
}

// Both builders are static; the extra arguments cover the RaycastHit pointer, the flag and the method.
template <GameHook& H>
void* HitInfoDetour(void* a, void* b, void* c, void* d) {
    H.Hit();
    void* hitInfo = H.Orig<void* (*)(void*, void*, void*, void*)>()(a, b, c, d);
    ForceWeakHit(hitInfo);
    return hitInfo;
}

int PartIndexDetour(void* partName, void* method) {
    hkPartIndex.Hit();
    return hkPartIndex.Orig<int (*)(void*, void*)>()(partName, method);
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
    s_GetWeakTrans = il2::Method(bodyPartClass, "GetWeakTrans", 3);
    ModLog("[GFR Mod] aimbot: GetWeakTrans(3) %s\n", s_GetWeakTrans ? "resolved" : "MISSING");

    AddHook(hkEnableCtrl, &EnableCtrlDetour);
    AddHook(hkEnable, &EnableDetour);
    AddHook(hkIsWeakHit, &IsWeakHitDetour);

    auto hitInfoClass = il2::Class(g_ImgCSharp, "SkillBolt", "CTHitInfo");
    s_hitPartOff = il2::FieldOffset(hitInfoClass, "hitpart", s_hitPartOff);
    s_hitLifeOff = il2::FieldOffset(hitInfoClass, "hitlife", s_hitLifeOff);
    s_GetPartNameByIndex = il2::Method(il2::Class(g_ImgCSharp, "", "Mon_Hit_Part"), "GetPartNameByIndex", 1);
    AddHook(hkCalHitInfo, &HitInfoDetour<hkCalHitInfo>);
    AddHook(hkDelegateCalHitInfo, &HitInfoDetour<hkDelegateCalHitInfo>);
    AddHook(hkPartIndex, &PartIndexDetour);
}

void Aimbot::Tick() {
    if (!s_weakPartName) {
        int index = kWeakPartIndex;
        void* args[] = { &index };
        s_weakPartName = il2::Invoke(s_GetPartNameByIndex, nullptr, args);
    }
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
    ModLog("[GFR Mod] weakhit: enabled=%d weakName=%d forced=%ld natural=%ld\n",
        g_AlwaysWeakHit ? 1 : 0, s_weakPartName ? 1 : 0, s_forcedWeakHits, s_naturalWeakHits);
    LONG names = s_partNameCount < kMaxPartNamesLogged ? s_partNameCount : kMaxPartNamesLogged;
    for (LONG i = 0; i < names; i++) ModLog("[GFR Mod] weakhit: part[%ld]=%s\n", i, s_partNames[i]);
}
