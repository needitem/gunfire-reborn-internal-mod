#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"
#include "../render/dx11.h"
#include <cmath>
#include <cstdio>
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

GameHook hkPartIndex{ "", "Mon_Hit_Part", "GetIndexByPartName", 1 };
// The game's own target search, which the weak-point lock (weaklock.cpp) relies on. Every search goes
// GetLockMonsterInRange -> GetMonstersInRange, which stores its arguments in the manager, ->
// LockMonster(), which walks the monsters and reads two of them: lockPetrochemical (false skips
// petrified monsters) and isIgnoreWudi (true skips invincible ones).
GameHook hkLockMonster{ "", "WarSelectTargetManager", "LockMonster", 0 };
int s_lockPetrifiedOffset = 0xde;
int s_ignoreInvincibleOffset = 0xe1;
// Every weapon type recomputes AttackSkillBase.PerformCD in its own SetMainPerformCD override.
constexpr const char* kShootClasses[] = {
    "ASAllBulletShoot", "ASAutoChargeShoot", "ASAutoFire", "ASAutoShoot", "ASContinueShoot",
    "ASDownLockUpShoot", "ASDownUpShoot", "ASQTE", "ASSingleChargeShoot", "ASSingleSecShoot",
    "ASSingleShoot", "ASSummonSecSkill", "ASTwiceAutoShoot", "ASTwiceSingleShoot", "ASUpShoot",
};
constexpr int kShootClassCount = sizeof(kShootClasses) / sizeof(kShootClasses[0]);
GameHook hkPerformCD[kShootClassCount];

// Weapon classes only: career skills, devices, throwables and dodge keep their own timing.
constexpr const char* kOnDownClasses[] = {
    "ASAllBulletShoot", "ASAutoChargeShoot", "ASAutoFire", "ASAutoShoot", "ASClickAutoShoot", "ASContinueShoot",
    "ASDownLockUpShoot", "ASDownSave", "ASDownUpShoot", "ASFlyswordShoot", "ASQTE", "ASSingleCanBreakShoot",
    "ASSingleChargeShoot", "ASSingleSecOpenSS", "ASSingleSecShoot", "ASSingleShoot", "ASSummonSecSkill",
    "ASSummonShot", "ASTwiceAutoShoot", "ASTwiceSingleShoot", "ASUpShoot",
};
constexpr int kOnDownClassCount = sizeof(kOnDownClasses) / sizeof(kOnDownClasses[0]);
GameHook hkOnDown[kOnDownClassCount];

int s_performCDOffset = 0x34;
constexpr float kUnwritten = -12345.0f;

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
        if (!monster || !IsShootable(monster)) continue;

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
    // Disabled: Silent Aim now uses the game's own weak-point auto lock (weaklock.cpp), which aims the
    // shot before it is fired. Uncomment this and the scan in Aimbot::Tick to redirect the end point of
    // the shot at the scanned target again.
    // if (!g_SilentAimEnabled || !end) return;
    // Vector3 target;
    // if (GetTarget(target)) {
    //     *end = target;
    //     InterlockedIncrement(&s_redirects);
    // } else {
    //     InterlockedIncrement(&s_misses);
    // }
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

// While Silent Aim is on, no search locks onto a monster a shot is wasted on. Invincible monsters
// stay targets when Ignore Invincibility makes them take damage.
void LockMonsterDetour(void* self, void* method) {
    hkLockMonster.Hit();
    auto original = hkLockMonster.Orig<void (*)(void*, void*)>();
    if (!g_SilentAimEnabled || !self) {
        original(self, method);
        return;
    }
    auto petrified = (bool*)self + s_lockPetrifiedOffset;
    auto invincible = (bool*)self + s_ignoreInvincibleOffset;
    bool savedPetrified = *petrified, savedInvincible = *invincible;
    *petrified = false;
    if (!g_IgnoreInvincible) *invincible = true;
    original(self, method);
    *petrified = savedPetrified;
    *invincible = savedInvincible;
}

float BulletSpeed(float speed) {
    return g_FastBullet ? speed * g_BulletSpeedMultiplier : speed;
}

// The sentinel tells an override that recomputed the cooldown from one that left it alone, so a
// cooldown is never divided twice.
void ScalePerformCD(int index, void* self, void* method) {
    GameHook& hook = hkPerformCD[index];
    hook.Hit();
    auto orig = hook.Orig<void (*)(void*, void*)>();
    if (!self) { orig(self, method); return; }
    float* cd = (float*)((char*)self + s_performCDOffset);
    float before = *cd;
    *cd = kUnwritten;
    orig(self, method);
    if (*cd == kUnwritten) { *cd = before; return; }
    float computed = *cd;
    if (computed > 0.0f) *cd = RapidFireCooldown(computed);
}

// Every weapon's OnDown fires only when Time.time - LastAttTime has passed PerformCD. Something rewrites
// PerformCD after SetMainPerformCD, so it is shortened for the duration of the check instead. A derived
// OnDown may call its base, hence the depth guard.
thread_local int t_onDownDepth = 0;
GameHook hkOnDownFunc{ "", "ASBaseShoot", "OnDownFunc", 0 };
int s_onDownDelayOffset = 0x16c;
// Single-shot weapons get OnDown once per click, so holding the button fires one shot. The weapon whose
// OnDown the game last called is remembered and RepeatHeldShot calls it again while the button stays down.
constexpr const char* kClickClasses[] = {
    "ASSingleShoot", "ASSummonShot", "ASSingleSecShoot", "ASSingleSecOpenSS", "ASTwiceSingleShoot",
    "ASDownUpShoot",
};
struct HeldShot {
    void* self;
    void* method;
    int index;
    DWORD lastShot;
};
HeldShot s_held = {};
bool s_repeating = false;

bool IsClickClass(int index) {
    for (const char* name : kClickClasses)
        if (!strcmp(kOnDownClasses[index], name)) return true;
    return false;
}

bool ScaledOnDown(int index, void* self, void* method) {
    GameHook& hook = hkOnDown[index];
    hook.Hit();
    auto orig = hook.Orig<bool (*)(void*, void*)>();
    if (!self || t_onDownDepth > 0 || !g_RapidFire) return orig(self, method);
    if (!s_repeating) {
        if (IsClickClass(index)) s_held = { self, method, index, GetTickCount() };
        else s_held.self = nullptr;
    }
    float* cd = (float*)((char*)self + s_performCDOffset);
    float original = *cd;
    if (original <= 0.0f) return orig(self, method);
    float shortened = RapidFireCooldown(original);
    if (shortened >= original) return orig(self, method);
    *cd = shortened;
    t_onDownDepth++;
    bool result = orig(self, method);
    t_onDownDepth--;
    if (*cd == shortened) *cd = original;
    return result;
}

// While the trigger is held this runs every frame and calls OnDown once Time.time passes OnDownLastTime +
// OnDownDelayTime. OnDown re-arms the delay with the unscaled PerformCD, so the wait is shortened here too.
bool OnDownFuncDetour(void* self, void* method) {
    hkOnDownFunc.Hit();
    auto orig = hkOnDownFunc.Orig<bool (*)(void*, void*)>();
    if (!self || !g_RapidFire) return orig(self, method);
    float* delay = (float*)((char*)self + s_onDownDelayOffset);
    float original = *delay;
    if (original <= 0.0f) return orig(self, method);
    float shortened = RapidFireCooldown(original);
    if (shortened >= original) return orig(self, method);
    *delay = shortened;
    bool result = orig(self, method);
    if (*delay == shortened) *delay = original;
    return result;
}

template <int N>
bool OnDownDetour(void* self, void* method) { return ScaledOnDown(N, self, method); }

template <int N>
void AddOnDownHooks() {
    hkOnDown[N] = GameHook{ "", kOnDownClasses[N], "OnDown", 0 };
    AddHook(hkOnDown[N], &OnDownDetour<N>);
    if constexpr (N + 1 < kOnDownClassCount) AddOnDownHooks<N + 1>();
}

template <int N>
void PerformCDDetour(void* self, void* method) { ScalePerformCD(N, self, method); }

template <int N>
void AddPerformCDHooks() {
    hkPerformCD[N] = GameHook{ "", kShootClasses[N], "SetMainPerformCD", 0 };
    AddHook(hkPerformCD[N], &PerformCDDetour<N>);
    if constexpr (N + 1 < kShootClassCount) AddPerformCDHooks<N + 1>();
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

// AttackSkillBase.Prop (0x40) holds LastAttTime at +0x14; it moves when a shot went out.
float LastAttackTime(void* self) {
    void* prop = *(void**)((char*)self + 0x40);
    return prop ? *(float*)((char*)prop + 0x14) : 0.0f;
}

void Aimbot::RepeatHeldShot() {
    if (!s_held.self) return;
    if (!g_RapidFire || !g_PhysicalFire.load(std::memory_order_relaxed)) {
        s_held.self = nullptr;
        return;
    }
    // A held OnDown alone keeps the weapon in its burst state and nothing comes out, so each shot is a full
    // click: OnUp, then OnDown. A refused OnDown is simply tried again on the next frame.
    DWORD now = GetTickCount();
    if (now - s_held.lastShot < (DWORD)g_FireIntervalMs) return;
    s_repeating = true;
    __try {
        float before = LastAttackTime(s_held.self);
        if (auto up = il2cpp_class_get_method_from_name(*(Il2CppClass**)s_held.self, "OnUp", 0)) {
            // Weapons that also fire on release check the same cooldown there.
            float* cd = (float*)((char*)s_held.self + s_performCDOffset);
            float original = *cd, shortened = RapidFireCooldown(original);
            *cd = shortened;
            ((void (*)(void*, void*))il2::MethodPointer(up))(s_held.self, up);
            if (*cd == shortened) *cd = original;
        }
        ScaledOnDown(s_held.index, s_held.self, s_held.method);
        if (LastAttackTime(s_held.self) != before) s_held.lastShot = now;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        s_held.self = nullptr;
    }
    s_repeating = false;
}


void Aimbot::Init() {
    auto bodyPartClass = il2::Class(g_ImgCSharp, "", "OCBodyPart");
    s_GetWeakTrans = il2::Method(bodyPartClass, "GetWeakTrans", 3);
    if (!s_GetWeakTrans) ModLog("[GFR Mod] aimbot: GetWeakTrans(3) MISSING\n");

    AddHook(hkEnableCtrl, &EnableCtrlDetour);
    AddHook(hkEnable, &EnableDetour);
    AddHook(hkPartIndex, &PartIndexDetour);
    if (auto selector = il2::Class(g_ImgCSharp, "", "WarSelectTargetManager")) {
        s_lockPetrifiedOffset = il2::FieldOffset(selector, "lockPetrochemical", s_lockPetrifiedOffset);
        s_ignoreInvincibleOffset = il2::FieldOffset(selector, "isIgnoreWudi", s_ignoreInvincibleOffset);
        AddHook(hkLockMonster, &LockMonsterDetour);
    }
    s_performCDOffset = il2::FieldOffset(il2::Class(g_ImgCSharp, "", "AttackSkillBase"), "PerformCD", s_performCDOffset);
    AddPerformCDHooks<0>();
    AddOnDownHooks<0>();
    s_onDownDelayOffset = il2::FieldOffset(il2::Class(g_ImgCSharp, "", "ASBaseShoot"), "OnDownDelayTime", s_onDownDelayOffset);
    AddHook(hkOnDownFunc, &OnDownFuncDetour);
}

void Aimbot::Tick() {
    // Disabled together with Redirect: the weak-point auto lock needs no target scan.
    // if (!g_SilentAimEnabled) return;
    // Vector3 camPos, camFwd;
    // if (!GetCameraRay(camPos, camFwd)) return;
    //
    // __try {
    //     Scan(camPos, camFwd);
    // } __except (EXCEPTION_EXECUTE_HANDLER) {
    //     SetTarget(nullptr);
    // }
}

void Aimbot::ClearTarget() {
    SetTarget(nullptr);
}

