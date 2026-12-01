#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"
#include <cmath>
#include <cstdio>

// Hits are decided on this machine: every bullet (a "cartoon") records what it struck with
// CCartoonBase.SetSkillRayHit(hitpos, normal, victim id, part name), and the list goes to the logic
// with the next skill trigger. The logic takes the list as it is (its position checks are empty
// functions in the shipped build) and only refuses victims that are dead, on the shooter's side or
// already hit by the same bullet. So a victim is added by recording one more hit:
//   Shoot Through Walls: when a bullet records terrain (victim 0), the monster nearest to the
//                        crosshair is recorded first. Terrain ends the list in the logic, so the
//                        monster has to come before it.
//   Area Hit:            when a bullet records a monster, every monster within the radius of that
//                        point is recorded too. This widens explosions and makes one shot hit a group.
// Dead, petrified and invincible monsters are never added (IsShootable in game.cpp).
// The logic stops reading a list once the bullet's pierce count is used up, one per monster; the
// pierce cost is zeroed in logicmods.cpp (SyncPierce) when this machine runs the logic.
//
// Maintenance after a game update: the hook is found by name (SkillBolt.CCartoonBase.SetSkillRayHit,
// 4 arguments). "0 recorded" in the menu while shooting means the method was renamed, or a weapon
// records through SetSkillSpecialRayHit instead. The part name comes from
// Mon_Hit_Part.GetPartNameByIndex(MONSTER_PART_UNTAGGED = 1). In the logic the receiving side is
// cl_perform\cartoon\crt_*.pyc :: HitTargetClient (fn.py <dir> crt_raycast "^HitTargetClient$").
namespace {
constexpr int kPartUntagged = 1;
constexpr int kMaxMonsters = 64;
constexpr int kMaxAdded = 32;
constexpr DWORD kSameShotMs = 100;
constexpr DWORD kSnapshotMs = 100;
constexpr float kBodyHeight = 1.0f;
constexpr float kRadToDeg = 57.2958f;

GameHook hkSetRayHit{ "SkillBolt", "CCartoonBase", "SetSkillRayHit", 4 };
using SetRayHit = void (*)(void* self, Vector3* hitpos, Vector3* normal, int victim, void* part, void* method);

Il2CppMethod* s_partName = nullptr;
Il2CppMethod* s_listCount = nullptr;
Il2CppMethod* s_listItem = nullptr;
void* s_bodyPart = nullptr;
bool s_inside = false;
volatile LONG s_added = 0;
char s_status[96] = "";

struct Monster {
    int id;
    Vector3 pos;
};

// What one bullet already recorded, so an explosion that reports ten monsters does not add the
// same neighbours ten times.
struct Shot {
    void* bullet;
    DWORD at;
    int ids[kMaxMonsters];
    int count;
};
Shot s_shot = {};

bool Recorded(int id) {
    for (int i = 0; i < s_shot.count; i++) {
        if (s_shot.ids[i] == id) return true;
    }
    return false;
}

void Remember(int id) {
    if (s_shot.count < kMaxMonsters && !Recorded(id)) s_shot.ids[s_shot.count++] = id;
}

// The list is read at most every kSnapshotMs: a fast weapon records many hits a frame, and each
// monster costs a few calls into the game.
Monster s_snapshot[kMaxMonsters];
int s_snapshotCount = 0;
DWORD s_snapshotAt = 0;

int ReadMonsters(Monster* out) {
    auto list = GetMonsters();
    if (!list) return 0;
    if (!s_listCount) {
        auto listClass = *(Il2CppClass**)list;
        s_listCount = il2::Method(listClass, "get_Count", 0);
        s_listItem = il2::Method(listClass, "get_Item", 1);
    }
    int total = 0, count = 0;
    il2::Get(s_listCount, list, total);
    for (int i = 0; i < total && count < kMaxMonsters; i++) {
        void* args[] = { &i };
        auto monster = il2::Invoke(s_listItem, list, args);
        if (!monster || !IsShootable(monster)) continue;
        void* transform = *(void**)((char*)monster + g_Off.gameTrans);
        Monster found = { *(int*)((char*)monster + g_Off.objectId), {} };
        if (!transform || found.id <= 0 || !GetTransformPosition(transform, found.pos)) continue;
        found.pos.y += kBodyHeight;
        out[count++] = found;
    }
    return count;
}

const Monster* Monsters(int& count) {
    DWORD now = GetTickCount();
    if (now - s_snapshotAt >= kSnapshotMs) {
        s_snapshotCount = ReadMonsters(s_snapshot);
        s_snapshotAt = now;
    }
    count = s_snapshotCount;
    return s_snapshot;
}

float Distance(const Vector3& a, const Vector3& b) {
    float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return sqrtf(x * x + y * y + z * z);
}

void* BodyPart(void* fallback) {
    if (!s_bodyPart && s_partName) {
        int index = kPartUntagged;
        void* args[] = { &index };
        s_bodyPart = il2::Invoke(s_partName, nullptr, args);
    }
    return s_bodyPart ? s_bodyPart : fallback;
}

int AddAround(SetRayHit original, void* self, const Vector3& center, float radius, Vector3* normal, void* part, void* method,
              const Monster* monsters, int count, int room) {
    int added = 0;
    for (int i = 0; i < count && added < room; i++) {
        if (Recorded(monsters[i].id) || Distance(monsters[i].pos, center) > radius) continue;
        Vector3 at = monsters[i].pos;
        Remember(monsters[i].id);
        original(self, &at, normal, monsters[i].id, part, method);
        added++;
    }
    return added;
}

void Extend(SetRayHit original, void* self, Vector3* hitpos, Vector3* normal, int victim, void* part, void* method) {
    DWORD now = GetTickCount();
    if (s_shot.bullet != self || now - s_shot.at > kSameShotMs) s_shot.count = 0;
    s_shot.bullet = self;
    s_shot.at = now;

    int count = 0;
    const Monster* monsters = Monsters(count);
    void* body = BodyPart(part);
    float radius = g_AreaHitRadius;
    int added = 0;

    if (victim == 0) {
        Vector3 camera, forward;
        int best = -1;
        float bestAngle = g_WallHitAngle;
        if (g_HitThroughWalls && body && GetCameraRay(camera, forward)) {
            for (int i = 0; i < count; i++) {
                if (Recorded(monsters[i].id)) continue;
                Vector3 to = { monsters[i].pos.x - camera.x, monsters[i].pos.y - camera.y, monsters[i].pos.z - camera.z };
                float distance = Distance(monsters[i].pos, camera);
                if (distance < 0.5f) continue;
                float dot = (forward.x * to.x + forward.y * to.y + forward.z * to.z) / distance;
                float angle = acosf(fmaxf(-1.0f, fminf(1.0f, dot))) * kRadToDeg;
                if (angle < bestAngle) {
                    bestAngle = angle;
                    best = i;
                }
            }
        }
        if (best >= 0) {
            Vector3 at = monsters[best].pos;
            Remember(monsters[best].id);
            original(self, &at, normal, monsters[best].id, body, method);
            added = 1;
            if (radius > 0.0f) added += AddAround(original, self, at, radius, normal, body, method, monsters, count, kMaxAdded - added);
        }
        original(self, hitpos, normal, victim, part, method);
    } else {
        bool isMonster = false;
        for (int i = 0; i < count; i++) isMonster = isMonster || monsters[i].id == victim;
        Remember(victim);
        original(self, hitpos, normal, victim, part, method);
        if (isMonster && radius > 0.0f && body) added = AddAround(original, self, *hitpos, radius, normal, body, method, monsters, count, kMaxAdded);
    }
    if (added) InterlockedExchangeAdd(&s_added, added);
}

void SetRayHitDetour(void* self, Vector3* hitpos, Vector3* normal, int victim, void* part, void* method) {
    hkSetRayHit.Hit();
    auto original = hkSetRayHit.Orig<SetRayHit>();
    bool wanted = (g_HitThroughWalls || g_AreaHitRadius > 0.0f) && !g_ShuttingDown.load(std::memory_order_acquire);
    if (!wanted || s_inside || !hitpos) {
        original(self, hitpos, normal, victim, part, method);
        return;
    }
    // The game's own hit is recorded inside Extend; a fault there can cost that one hit and nothing else.
    s_inside = true;
    __try {
        Extend(original, self, hitpos, normal, victim, part, method);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    s_inside = false;
}
}

void HitReport::Init() {
    if (auto parts = il2::Class(g_ImgCSharp, "", "Mon_Hit_Part")) s_partName = il2::Method(parts, "GetPartNameByIndex", 1);
    AddHook(hkSetRayHit, &SetRayHitDetour);
}

const char* HitReport::Status() {
    _snprintf_s(s_status, sizeof(s_status), _TRUNCATE, "%ld hits recorded by the game, %ld added", hkSetRayHit.calls, s_added);
    return s_status;
}
