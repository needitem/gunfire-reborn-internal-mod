#include "logicmods.h"
#include "settings.h"
#include "../core/log.h"
#include "../game/game.h"
#include "../il2cpp/il2cpp.h"
#include <cstdio>
#include <cstring>
#include <vector>

// The SMG inscription "bullets seek the weak point" is one call: WarSelectTargetManager.SetAutoLock(on,
// angle, "Monster_Weakness", perform). It lists the weapon's perform id in skillIds, and from then on
// CArgBase.GetAimTargetPosition returns the nearest weak point inside the cone. This makes the same
// call for every weapon. Some bullets ask GetSceneCenterPosition (or, for one ray, GetCameraDirPos)
// instead, which knows nothing of the lock; their call is repointed at GetAimTargetPosition.
namespace WeakLock {
namespace {
constexpr wchar_t kLockPart[] = L"Monster_Weakness";
constexpr int kLockPartLength = _countof(kLockPart) - 1;
constexpr int kStaticFields = 0xB8;
constexpr int kDictEntries = 0x18;
constexpr int kDictCount = 0x20;
constexpr int kArrayData = 0x20;
constexpr int kListItems = 0x10;
constexpr int kListSize = 0x18;
constexpr int kMaxCount = 4096;
constexpr int kBodyMax = 4096;
constexpr int kCallLength = 5;
constexpr DWORD kPassMs = 500;

struct ManagedString {
    void* klass;
    void* monitor;
    int length;
    wchar_t chars[kLockPartLength + 1];
};

// Bullet classes whose InitSuccess asks GetSceneCenterPosition, by weapon. A weapon is repointed only
// when every one of its classes was found.
struct SceneShot {
    const char* weapon;
    const char* classes[3];
};
const SceneShot kSceneShots[] = {
    { "Rainbow Arch", { "Cartoon909901" } },
    { "Dragon Chaser", { "Cartoon989301" } },
    { "Devil's Shooter", { "Cartoon919805" } },
    { "Divider", { "Cartoon920101" } },
    { "Brick", { "Cartoon921500" } },
    { "Cheongran", { "Cartoon930400", "Cartoon930401", "Cartoon930402" } },
    { "Rainbow", { "Cartoon949501" } },
    { "Twin Caliber", { "Cartoon950201", "Cartoon950202" } },
    { "Golden Bow", { "Cartoon950500" } },
    { "Strike Wing", { "Cartoon951000" } },
    { "Arc", { "Cartoon959403" } },
    { "Shard Jade", { "Cartoon979501" } },
    { "Flowing Light", { "Cartoon969802" } },
    { "Crane Spell", { "Cartoon979403" } },
};
constexpr char kCameraShot[] = "Cartoon940604";
// The 17 bytes that load the arguments before the camera call, as shipped and as rewritten to load
// GetAimTargetPosition's arguments instead.
const uint8_t kCameraArgs[] = { 0x0f, 0x57, 0xdb, 0x48, 0x89, 0x74, 0x24, 0x20, 0x0f, 0x28, 0xd0, 0x48, 0x8b, 0xd3, 0x0f, 0x57, 0xf6 };
const uint8_t kAimArgs[] = { 0x4c, 0x8b, 0xc7, 0x48, 0x89, 0x74, 0x24, 0x20, 0x45, 0x31, 0xc9, 0x48, 0x8b, 0xd3, 0x0f, 0x57, 0xf6 };

Il2CppClass* s_managerClass = nullptr;
Il2CppMethod* s_setAutoLock = nullptr;
void* s_performField = nullptr;
int s_skillIdsOffset = -1;
int s_searchAngleOffset = -1;
int s_lockPartOffset = -1;
bool s_resolved = false;
bool s_usable = false;

ManagedString* s_tag = nullptr;
void* s_savedTag = nullptr;
std::vector<int> s_added;
uint8_t* s_aim = nullptr;
uint8_t* s_scene = nullptr;
uint8_t* s_camera = nullptr;
std::vector<uint8_t*> s_sites;
uint8_t* s_cameraSite = nullptr;
int s_missedWeapons = 0;
DWORD s_lastPass = 0;
char s_status[96] = "off";

void WriteCode(uint8_t* at, const void* bytes, size_t size) {
    if (!memcmp(at, bytes, size)) return;
    DWORD old = 0;
    if (!VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(at, bytes, size);
    VirtualProtect(at, size, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, size);
}

void PointCall(uint8_t* site, uint8_t* target) {
    int32_t relative = (int32_t)(target - (site + kCallLength));
    WriteCode(site + 1, &relative, sizeof(relative));
}

void CallsIn(uint8_t* body, uint8_t* a, uint8_t* b, std::vector<uint8_t*>& out) {
    static const uint8_t kPadding[] = { 0xCC, 0xCC, 0xCC, 0xCC };
    for (int i = 0; i + kCallLength <= kBodyMax; i++) {
        if (!memcmp(body + i, kPadding, sizeof(kPadding))) break;
        if (body[i] != 0xE8) continue;
        int32_t relative;
        memcpy(&relative, body + i + 1, sizeof(relative));
        uint8_t* target = body + i + kCallLength + relative;
        if (target == a || target == b) out.push_back(body + i);
    }
}

void ShotCalls(const char* shot, uint8_t* a, uint8_t* b, std::vector<uint8_t*>& out) {
    auto klass = il2cpp_class_from_name(g_ImgCSharp, "SkillBolt", shot);
    auto init = klass ? il2cpp_class_get_method_from_name(klass, "InitSuccess", 1) : nullptr;
    auto body = (uint8_t*)il2::MethodPointer(init);
    if (body) CallsIn(body, a, b, out);
}

void FindSites() {
    s_aim = (uint8_t*)il2::Resolve(g_ImgCSharp, "SkillBolt", "CArgBase", "GetAimTargetPosition", 3);
    s_scene = (uint8_t*)il2::Resolve(g_ImgCSharp, "SkillBolt", "CArgBase", "GetSceneCenterPosition", 3);
    s_camera = (uint8_t*)il2::Resolve(g_ImgCSharp, "SkillBolt", "CArgBase", "GetCameraDirPos", 3);
    s_missedWeapons = _countof(kSceneShots) + 1;
    if (!s_aim || !s_scene) return;
    s_missedWeapons = 0;
    for (const SceneShot& weapon : kSceneShots) {
        std::vector<uint8_t*> calls;
        bool complete = true;
        for (const char* shot : weapon.classes) {
            if (!shot) continue;
            size_t before = calls.size();
            ShotCalls(shot, s_scene, s_aim, calls);
            complete = complete && calls.size() > before;
        }
        if (complete) s_sites.insert(s_sites.end(), calls.begin(), calls.end());
        else s_missedWeapons++;
    }
    std::vector<uint8_t*> camera;
    if (s_camera) ShotCalls(kCameraShot, s_camera, s_aim, camera);
    if (camera.size() == 1) {
        const uint8_t* arguments = camera[0] - sizeof(kCameraArgs);
        if (!memcmp(arguments, kCameraArgs, sizeof(kCameraArgs)) || !memcmp(arguments, kAimArgs, sizeof(kAimArgs))) s_cameraSite = camera[0];
    }
    if (!s_cameraSite) s_missedWeapons++;
}

void PointCamera(const uint8_t* arguments, uint8_t* target) {
    if (!s_cameraSite || !target) return;
    uint8_t code[sizeof(kCameraArgs) + kCallLength];
    memcpy(code, arguments, sizeof(kCameraArgs));
    code[sizeof(kCameraArgs)] = 0xE8;
    int32_t relative = (int32_t)(target - (s_cameraSite + kCallLength));
    memcpy(code + sizeof(kCameraArgs) + 1, &relative, sizeof(relative));
    WriteCode(s_cameraSite - sizeof(kCameraArgs), code, sizeof(code));
}

int FieldOffsetOrMissing(Il2CppClass* klass, const char* name) {
    auto field = il2cpp_class_get_field_from_name(klass, name);
    return field ? il2cpp_field_get_offset(field) : -1;
}

void Resolve() {
    s_resolved = true;
    s_managerClass = il2::Class(g_ImgCSharp, "", "WarSelectTargetManager");
    auto skill = il2::Class(g_ImgCSharp, "SkillBolt", "SkillManager");
    if (!s_managerClass || !skill) return;
    s_setAutoLock = il2::Method(s_managerClass, "SetAutoLock", 4);
    s_performField = il2cpp_class_get_field_from_name(skill, "m_WeaponPerformDict");
    s_skillIdsOffset = FieldOffsetOrMissing(s_managerClass, "skillIds");
    s_searchAngleOffset = FieldOffsetOrMissing(s_managerClass, "m_SearchAngle");
    s_lockPartOffset = FieldOffsetOrMissing(s_managerClass, "m_LockPart");
    s_usable = s_setAutoLock && s_performField && s_skillIdsOffset >= 0 && s_searchAngleOffset >= 0 && s_lockPartOffset >= 0;
    if (!s_usable) {
        ModLog("[WeakLock] game structure changed, auto lock disabled\n");
        return;
    }
    FindSites();
}

char* Manager() {
    void** statics = *(void***)((char*)s_managerClass + kStaticFields);
    return statics ? (char*)*statics : nullptr;
}

// Values of a Dictionary<int, V>; V is a reference when entries are 24 bytes and an int when 16.
template <class V>
void DictionaryValues(void* dictionary, std::vector<V>& out) {
    if (!dictionary) return;
    char* entries = *(char**)((char*)dictionary + kDictEntries);
    int count = *(int*)((char*)dictionary + kDictCount);
    if (!entries || count <= 0 || count >= kMaxCount) return;
    size_t size = sizeof(V) == sizeof(void*) ? 24 : 16;
    size_t valueAt = sizeof(V) == sizeof(void*) ? 16 : 12;
    for (int i = 0; i < count; i++) {
        char* entry = entries + kArrayData + i * size;
        if (*(int*)entry < 0) continue;
        out.push_back(*(V*)(entry + valueAt));
    }
}

void Performs(std::vector<int>& out) {
    void* outer = nullptr;
    il2cpp_field_static_get_value(s_performField, &outer);
    std::vector<void*> inner;
    DictionaryValues(outer, inner);
    for (void* dictionary : inner) DictionaryValues(dictionary, out);
}

bool Listed(char* manager, int perform) {
    char* list = *(char**)(manager + s_skillIdsOffset);
    char* items = list ? *(char**)(list + kListItems) : nullptr;
    int count = list ? *(int*)(list + kListSize) : 0;
    if (!items || count <= 0 || count >= kMaxCount) return false;
    for (int i = 0; i < count; i++) {
        if (*(int*)(items + kArrayData + i * 4) == perform) return true;
    }
    return false;
}

// A System.String built by hand in a page that is never freed: the manager keeps pointing at it, and
// the collector ignores pointers outside its own heap.
void* Tag(char* manager) {
    if (s_tag) return s_tag;
    s_savedTag = *(void**)(manager + s_lockPartOffset);
    void* klass = s_savedTag ? *(void**)s_savedTag : nullptr;
    if (!klass) {
        auto empty = il2cpp_string_new("");
        klass = empty ? *(void**)empty : nullptr;
    }
    if (!klass) return nullptr;
    auto tag = (ManagedString*)VirtualAlloc(nullptr, sizeof(ManagedString), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!tag) return nullptr;
    tag->klass = klass;
    tag->monitor = nullptr;
    tag->length = kLockPartLength;
    memcpy(tag->chars, kLockPart, sizeof(kLockPart));
    s_tag = tag;
    return tag;
}

bool SetAutoLock(char* manager, bool on, float angle, void* tag, int perform) {
    void* arguments[] = { &on, &angle, tag, &perform };
    void* exception = nullptr;
    il2cpp_runtime_invoke(s_setAutoLock, manager, arguments, &exception);
    return exception == nullptr;
}

void Apply() {
    char* manager = Manager();
    std::vector<int> performs;
    if (manager) Performs(performs);
    void* tag = manager && !performs.empty() ? Tag(manager) : nullptr;
    if (!tag) {
        strcpy_s(s_status, "waiting for a run");
        return;
    }
    float wanted = (float)g_AimLockAngle;
    for (int perform : performs) {
        if (!Listed(manager, perform) && !SetAutoLock(manager, true, wanted, tag, perform)) continue;
        bool known = false;
        for (int added : s_added) known = known || added == perform;
        if (!known) s_added.push_back(perform);
    }
    // The game ends its own lock by blanking the shared angle and tag, so both are checked every pass.
    float* angle = (float*)(manager + s_searchAngleOffset);
    if (*angle != wanted) *angle = wanted;
    void** lockPart = (void**)(manager + s_lockPartOffset);
    if (*lockPart != tag) *lockPart = tag;
    for (uint8_t* site : s_sites) PointCall(site, s_aim);
    PointCamera(kAimArgs, s_aim);
    if (s_missedWeapons) snprintf(s_status, sizeof(s_status), "applied (%d weapons keep their own aim)", s_missedWeapons);
    else strcpy_s(s_status, "applied");
}

void Restore() {
    char* manager = Manager();
    if (manager) {
        for (int perform : s_added) SetAutoLock(manager, false, 0.0f, s_savedTag, perform);
    }
    for (uint8_t* site : s_sites) PointCall(site, s_scene);
    PointCamera(kCameraArgs, s_camera);
    s_added.clear();
    strcpy_s(s_status, "off");
}

void Pass() {
    if (!s_resolved) Resolve();
    if (!s_usable) {
        strcpy_s(s_status, "unavailable (game update?)");
        return;
    }
    if (g_SilentAimEnabled) Apply();
    else if (!s_added.empty()) Restore();
}

void Guarded(void (*work)()) {
    __try {
        work();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
}

void Tick() {
    if (g_ShuttingDown.load(std::memory_order_acquire)) return;
    DWORD now = GetTickCount();
    if (now - s_lastPass < kPassMs) return;
    s_lastPass = now;
    Guarded(Pass);
}

void Shutdown() {
    if (s_usable && !s_added.empty()) Guarded(Restore);
}

const char* Status() {
    return s_status;
}
}
