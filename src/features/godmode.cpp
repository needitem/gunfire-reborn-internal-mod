#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"
#include "logicmods.h"
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <vector>
#include <winternl.h>

// The authoritative hero state lives in m1logic4.dll, which embeds CPython 3.6: the hero is a Python
// object whose attribute dict holds m_ID, m_HP and m_Shield. PlayerProp on the il2cpp side is only a
// replica, so damage is blocked where the dict stores a smaller value over m_HP / m_Shield.
//
// Maintenance after a game update (how to dump and read the logic is described at the top of
// logicmods.cpp). This file works at two machine-code sites inside m1logic4.dll and on attribute
// names the logic reads there:
//   - kLookupSite / kStoreSite below are byte patterns in the interpreter's dict code. They belong to
//     CPython, not to the game, and only move if the DLL is rebuilt with other compiler settings.
//     The log line "pattern matched N times, expected 1" means one has to be found again: open
//     m1logic4.dll in a disassembler, PyDict_GetItem (the call through dk_lookup, "call [rax+10h]")
//     and insertdict (the store of the new value over the old one).
//   - Health guard: attribute names m_HP, m_Shield, m_Armor on the hero (cl_warrior).
//   - Currency fill: m_WarCash, m_TotalGainWarCash, m_WarGSCash.
//   - Magazine refill: m_CurBullet (cl_item\component\combullet :: BulletModify).
//   - Rapid fire: m_AttPerform, and the dicts m_ColdTime / m_CacheColdTime = {perform id: frame}
//     (cl_container\performcon).
//   - Inscriptions: cl_item\component\cominscription :: ResetInscription reads m_InscriptionNum,
//     then ChooseInscription / GetRestTypeNum / GetProp; the module global MAX_INSCRIPTION_NUM (6)
//     is the real ceiling; the table reached as InscriptionTypeProb and the run value
//     "ExclusiveInscription" in the war manager's m_Data. Check with
//       fn.py <dir> cominscription "ResetInscription|ChooseInscription|GetRestTypeNum|GetProp"
//       heapcode.py <dir> glob MAX_INSCRIPTION_NUM INSCRIPTION_TYPE_GEMINI INSCRIPTION_TYPE_EXCLUSIVE
//   - Scroll level on pickup: the lookups AddRelic ... m_Level ... m_MaxLevel ... GS2CAddRelic in
//     that order (cl_container\reliccon, cl_reward :: RewardRelic). Merchant stock is handled in
//     logicmods.cpp instead.
// A name that the logic no longer reads simply never fires; the feature then does nothing.
namespace {
// PyDict_GetItem right at its dk_lookup call: rdx = key, r9 = &value_addr.
constexpr char kLookupSite[] = "FF 50 10 48 85 C0 78 ? 48 8B ? 24 ? 48 8B 00 48 83 C4 ? ? ? ? C3";
// insertdict replacing an existing value: rax = value slot, rsi = new value.
constexpr char kStoreSite[] = "48 8B 08 48 89 30 48 8B 05 ? ? ? ? 48 FF C0 48 89 05 ? ? ? ? 48";
constexpr size_t kSiteLen = 6;
constexpr size_t kAttrWindow = 0x800;
constexpr int kUnicodeData = 0x30;
constexpr int kObType = 0x8;
constexpr int kObSize = 0x10;
constexpr int kLongDigit = 0x18;
constexpr DWORD kInstallRetryMs = 2000;
constexpr DWORD kPollMs = 100;
constexpr int kGrenadeSlots = 2;
constexpr int kMaxAttrs = kAttrWindow / sizeof(void*);
constexpr int kMaxOutside = 128;
constexpr int kNameLen = 40;
constexpr int kKeyCache = 4096;
constexpr int kMaxGrenadeKeys = 128;

// The slots the store stub protects from decreasing; a null entry never matches. Layout is read by
// the stub: hp +0x0, shield +0x8, blocked +0x10, warcash +0x18, totalwarcash +0x20, gscash +0x28,
// grenade +0x30 / +0x38.
struct Slots {
    void** hp;
    void** shield;
    volatile LONG blocked;
    int _pad;
    void** warcash;
    void** totalwarcash;
    void** gscash;
    void** grenade[kGrenadeSlots];
};
static_assert(offsetof(Slots, grenade) == 0x30, "store stub reads grenade slots at +0x30");
Slots s_slots = {};

struct Found {
    void** hp;
    void** shield;
    void** warcash;
    void** totalwarcash;
    void** gscash;
};
Found s_found = {};

// Hero attributes seen by the lookup hook. The grenade counter's name is only known at runtime, so
// every int attribute is tracked; only grenade-named ones are logged.
struct Attr {
    void** slot;
    char name[kNameLen];
    enum { Unseen, Object, Int } state;
    long long last;
    int changes;
};
Attr s_heroAttrs[kMaxAttrs] = {};
Attr s_outside[kMaxOutside] = {};
volatile LONG s_outsideCount = 0;
Attr* s_grenadeAttr[kGrenadeSlots] = {};
void* s_plainKeys[kKeyCache] = {};
void* s_grenadeKeys[kMaxGrenadeKeys] = {};
int s_grenadeKeyCount = 0;
void* s_longType = nullptr;
void* s_strType = nullptr;
constexpr int kTypeName = 0x18;
DWORD s_lastPoll = 0;

void** s_heroDict = nullptr;
volatile LONG s_heroId = 0;
int s_heroIdOff = 0xac;
volatile DWORD s_lastUpdate = 0;
constexpr DWORD kRunIdleMs = 3000;

struct SavedArgs {
    void*** valueAddr;
    void* key;
};
SavedArgs s_saved = {};

enum class State { Pending, Installed, Failed };
State s_state = State::Pending;
DWORD s_lastAttempt = 0;

GameHook hkUpdate{ "", "Sight_logic", "Update", 0 };

void Publish() {
    bool on = g_MaxDefense;
    s_slots.hp = on ? s_found.hp : nullptr;
    s_slots.shield = on ? s_found.shield : nullptr;
}

void ForgetHero() {
    s_heroDict = nullptr;
    s_found = {};
    Publish();
    for (auto& slot : s_slots.grenade) slot = nullptr;
    for (auto& attr : s_grenadeAttr) attr = nullptr;
    memset(s_heroAttrs, 0, sizeof(s_heroAttrs));
    InterlockedExchange(&s_outsideCount, 0);
    memset(s_outside, 0, sizeof(s_outside));
}

bool CopyName(const void* key, char* out) {
    auto len = *(const intptr_t*)((const char*)key + kObSize);
    if (len <= 0 || len >= kNameLen) return false;
    const char* s = (const char*)key + kUnicodeData;
    for (intptr_t i = 0; i < len; i++) {
        if (s[i] < 0x21 || s[i] > 0x7e) return false;
        out[i] = s[i];
    }
    out[len] = 0;
    return true;
}

bool HasGrenade(const char* name) {
    for (; *name; name++) {
        if ((*name | 0x20) == 'g' && !_strnicmp(name, "grenade", 7)) return true;
    }
    return false;
}

// Names worth reporting while the attributes behind fire rate, grenades and scrolls are unknown.
bool IsInteresting(const char* name) {
    if (HasGrenade(name)) return true;
    return false;
}

bool IsGrenadeCount(const char* name) {
    if (!HasGrenade(name)) return false;
    for (const char* other : { "Max", "CD", "Cd", "Time", "ID", "Id", "Type", "Skill", "Speed", "Range" }) {
        if (strstr(name, other)) return false;
    }
    return true;
}

// Grenade-named attributes outside the hero dict are only logged: their owners die and the memory
// is reused, so protecting those slots could freeze an unrelated value.
void NoteOutside(void** slot, void* key, const char* name) {
    if (!s_strType || *(void**)((char*)key + kObType) != s_strType) return;
    size_t hash = ((uintptr_t)key >> 4) & (kKeyCache - 1);
    if (s_plainKeys[hash] == key) return;

    bool known = false;
    for (int i = 0; i < s_grenadeKeyCount; i++) known |= s_grenadeKeys[i] == key;
    if (!known) {
        char probe[kNameLen];
        if (!CopyName(key, probe) || !IsInteresting(probe) || s_grenadeKeyCount >= kMaxGrenadeKeys) {
            s_plainKeys[hash] = key;
            return;
        }
        s_grenadeKeys[s_grenadeKeyCount++] = key;
    }

    LONG count = s_outsideCount;
    for (LONG i = 0; i < count; i++) {
        if (s_outside[i].slot == slot) return;
    }
    if (count >= kMaxOutside) return;
    Attr& attr = s_outside[count];
    if (!CopyName(key, attr.name)) return;
    attr.slot = slot;
    InterlockedExchange(&s_outsideCount, count + 1);
}

void UpdateDetour(void* self, void* method) {
    hkUpdate.Hit();
    s_lastUpdate = GetTickCount();
    LONG id = *(int*)((char*)self + s_heroIdOff);
    if (id != 0 && id != s_heroId) {
        ForgetHero();
        InterlockedExchange(&s_heroId, id);
    }
    hkUpdate.Orig<void (*)(void*, void*)>()(self, method);
    Aimbot::RepeatHeldShot();
    WeakLock::Tick();
}

long long LongValue(const void* obj) {
    long long size = *(const long long*)((const char*)obj + kObSize);
    const uint32_t* digit = (const uint32_t*)((const char*)obj + kLongDigit);
    long long count = size < 0 ? -size : size;
    long long value = 0;
    for (long long i = (count > 2 ? 2 : count) - 1; i >= 0; i--) value = (value << 30) | digit[i];
    return size < 0 ? -value : value;
}

// The logic keeps m_ColdTime = { perform id : frame the cooldown ends } and m_CacheColdTime =
// { perform id : frame it was last used }. Only weapon attack performs (m_AttPerform) are shortened,
// so dodge, skills and grenades keep their own cooldowns.
struct FakeLong {
    long long refcnt;
    void* type;
    long long size;
    uint32_t digit;
    uint32_t pad;
};
constexpr int kLongPool = 1024;
constexpr int kMaxAttackIds = 8;
constexpr float kLogicFps = 24.0f;
FakeLong s_longPool[kLongPool];
int s_longNext = 0;
long long s_attackIds[kMaxAttackIds] = {};
long long s_lastFire[kMaxAttackIds] = {};
long long s_lastWritten[kMaxAttackIds] = {};
int s_attackNext = 0;

// Int objects are immutable and small ones are shared, so the entry gets a new object instead.
// Pool objects are never freed by the interpreter; the replaced int leaks one reference.
void* MakeLong(long long value) {
    FakeLong& slot = s_longPool[s_longNext];
    s_longNext = (s_longNext + 1) % kLongPool;
    slot.refcnt = 1LL << 40;
    slot.type = s_longType;
    slot.size = 1;
    slot.digit = (uint32_t)value;
    return &slot;
}

int AttackIndex(long long id) {
    for (int i = 0; i < kMaxAttackIds; i++)
        if (s_attackIds[i] == id) return i;
    return -1;
}

void** DictIntEntry(void* dict, long long id) {
    const char* keys = *(const char* const*)((const char*)dict + 0x20);
    void** values = *(void** const*)((const char*)dict + 0x28);
    if (!keys) return nullptr;
    long long size = *(const long long*)(keys + 0x8);
    long long entries = *(const long long*)(keys + 0x20);
    if (size <= 0 || size > 0x10000 || entries < 0 || entries > size) return nullptr;
    int indexBytes = size <= 0xff ? 1 : size <= 0xffff ? 2 : 4;
    char* first = (char*)keys + 0x28 + size * indexBytes;
    for (long long i = 0; i < entries; i++) {
        void* k = *(void**)(first + i * 24 + 8);
        void** v = values ? &values[i] : (void**)(first + i * 24 + 16);
        if (!k || !*v || *(void**)((char*)k + kObType) != s_longType) continue;
        if (*(void**)((char*)*v + kObType) != s_longType) continue;
        if (LongValue(k) == id) return v;
    }
    return nullptr;
}

void RapidFireLookup(void** slot, const char* name) {
    if (!s_longType) return;
    void* value = *slot;
    if (!value) return;
    if (!memcmp(name, "m_AttPerform", 13)) {
        if (*(void**)((char*)value + kObType) != s_longType) return;
        long long id = LongValue(value);
        if (id <= 0 || AttackIndex(id) >= 0) return;
        s_attackIds[s_attackNext] = id;
        s_lastFire[s_attackNext] = 0;
        s_lastWritten[s_attackNext] = 0;
        s_attackNext = (s_attackNext + 1) % kMaxAttackIds;
        return;
    }
    bool cache = !memcmp(name, "m_CacheColdTime", 16);
    if (!cache && memcmp(name, "m_ColdTime", 11)) return;
    const void* type = *(void**)((char*)value + kObType);
    const char* typeName = type ? *(const char* const*)((const char*)type + kTypeName) : nullptr;
    if (!typeName || strcmp(typeName, "dict")) return;

    for (int i = 0; i < kMaxAttackIds; i++) {
        if (!s_attackIds[i]) continue;
        void** entry = DictIntEntry(value, s_attackIds[i]);
        if (!entry) continue;
        long long frame = LongValue(*entry);
        if (cache) { s_lastFire[i] = frame; continue; }
        if (!g_RapidFire) continue;
        long long fired = s_lastFire[i];
        long long remaining = frame - fired;
        if (!fired || frame == s_lastWritten[i] || remaining <= 1 || remaining > 3000) continue;
        // The logic counts cooldowns in frames at kLogicFps (0.5 s showed up as 12 frames).
        long long shortened = (long long)(g_FireIntervalMs * kLogicFps / 1000.0f + 0.5f);
        if (shortened < 1) shortened = 1;
        long long target = fired + shortened;
        if (target >= frame || target <= 0 || target >= (1 << 30)) continue;
        *entry = MakeLong(target);
        s_lastWritten[i] = target;
    }
}

// AddRelic builds the scroll object and reads its m_Level (1 = normal) and m_MaxLevel before it works out
// the level data and tells the client. Raising m_Level at that read makes the scroll an enhanced one.
// These objects outlive the long pool, so they are separate and never reused.
FakeLong s_relicLevel[2];
bool s_inAddRelic = false;
void** s_raisedLevel = nullptr;

void* RelicLevelObject(int level) {
    FakeLong& object = s_relicLevel[level - 1];
    object.refcnt = 1LL << 40;
    object.type = s_longType;
    object.size = 1;
    object.digit = (uint32_t)level;
    return &object;
}

void RelicLevelLookup(void** slot, const char* name) {
    // Fallback only: it raises the first level-1 read after AddRelic, which is the new scroll most of
    // the time but not always. When logicmods.cpp has patched AddRelic itself, this stays out of the way.
    if (LogicMods::AddRelicPatched()) return;
    if (!strcmp(name, "AddRelic")) { s_inAddRelic = true; s_raisedLevel = nullptr; return; }
    if (!strcmp(name, "GS2CAddRelic")) { s_inAddRelic = false; s_raisedLevel = nullptr; return; }
    if (!s_inAddRelic || !s_longType) return;
    void* value = *slot;
    if (!value || *(void**)((char*)value + kObType) != s_longType) return;
    if (!strcmp(name, "m_Level")) {
        if (s_raisedLevel || LongValue(value) != 1) return;
        *slot = RelicLevelObject(2);
        s_raisedLevel = slot;
    } else if (!strcmp(name, "m_MaxLevel") && s_raisedLevel) {
        if (LongValue(value) < 2) *s_raisedLevel = RelicLevelObject(1);
        s_inAddRelic = false;
    }
}

// The logic keeps each weapon's magazine in m_CurBullet and deducts every shot itself, whatever the client
// says, then orders a reload at zero. With Infinite Ammo on, a nearly empty magazine is put back to its
// largest seen count before the logic reads it. Each tracked slot owns its int object, since the shared pool gets reused.
struct MagazineSlot {
    void** slot;
    long long best;
    unsigned lastUse;
    FakeLong object;
};
constexpr int kMagazineSlots = 64;
MagazineSlot s_magazines[kMagazineSlots] = {};
unsigned s_magazineUse = 0;
constexpr long long kRefillAt = 2;
// HeroEquipWeapon.m_CurMaxBulletNum: the client's magazine size for the weapon in hand.
void* s_clientMagazineMax = nullptr;

// A tracked slot can be forgotten while many objects read m_CurBullet, and a slot first seen nearly empty
// has no history. Without a fallback the magazine would then run to zero, and since the client never
// reloads under Infinite Ammo every shot after that would deal no damage.
long long RefillCount(long long best) {
    int clientMax = 0;
    if (s_clientMagazineMax) il2cpp_field_static_get_value(s_clientMagazineMax, &clientMax);
    if (clientMax > best && clientMax <= 100000) return clientMax;
    return best;
}

void MagazineLookup(void** slot) {
    void* value = *slot;
    if (!s_longType || !value || *(void**)((char*)value + kObType) != s_longType) return;
    long long count = LongValue(value);
    if (count < 0 || count > 100000) return;
    MagazineSlot* entry = nullptr;
    MagazineSlot* oldest = &s_magazines[0];
    for (auto& m : s_magazines) {
        if (m.slot == slot) { entry = &m; break; }
        if (m.lastUse < oldest->lastUse) oldest = &m;
    }
    if (!entry) {
        entry = oldest;
        entry->slot = slot;
        entry->best = count;
    }
    entry->lastUse = ++s_magazineUse;
    if (!g_InfiniteAmmo || count > entry->best) { entry->best = count; return; }
    // Holding the count still made shots deal no damage, so it runs down as usual and is refilled at half.
    // Waiting until it is nearly empty is not enough: a shot that costs several bullets (charged shots)
    // is refused once fewer than that remain, and the count then never drops to the refill point.
    long long refill = RefillCount(entry->best);
    if (refill <= count) return;
    if (count > kRefillAt && count * 2 > refill) return;
    entry->best = refill;
    entry->object.refcnt = 1LL << 40;
    entry->object.type = s_longType;
    entry->object.size = 1;
    entry->object.digit = (uint32_t)refill;
    *slot = &entry->object;
}

// Weapon inscriptions, from the logic's own code (cominscription):
//   ResetInscription:  iNum = self.m_InscriptionNum, then ChooseInscription(iNum, ...)
//   ChooseInscription: for type in (GEMINI, EXCLUSIVE, RARE): up to GetRestTypeNum(type) picks, each made when
//                      Random(10000) < InscriptionTypeProb[type][weapon grade]; normal and rare fill the rest
//   GetRestTypeNum:    Gemini limit is BASE_GEMINI_NUM (+ run bonus); the exclusive limit is the run's
//                      WarMgr.m_Data['ExclusiveInscription']
// So with the three probabilities at 10000 and the exclusive limit raised, a weapon rolls one Gemini, then
// every exclusive inscription its own list allows, and rare ones in the slots left over (normal ones only
// when the rare list runs out too). The Gemini needs BASE_GEMINI_NUM raised from 0 to 1, which logicmods.cpp
// does: without it a weapon gets a Gemini only in a run that has an "AdditionalGemini" effect.
// Tested in game: a weapon ends up with at most six inscriptions (five plus one Gemini) even when the
// count is 8, and a count of 10 breaks the dropped weapon (invisible, cannot be picked up).
constexpr int kMaxInscriptionCount = 6;
constexpr int kInscriptionTypeGemini = 3;
constexpr int kInscriptionTypeRare = 2;
constexpr int kInscriptionTypeExclusive = 4;
// One object per count: weapons keep pointing at the one they were rolled with.
FakeLong s_inscriptionCounts[kMaxInscriptionCount + 1] = {};
FakeLong s_certainProb = {};
FakeLong s_exclusiveLimit = {};

bool s_resetPending = false;
struct SavedProb {
    void** slot;
    void* original;
};
constexpr int kSavedProbs = 192;
SavedProb s_savedProbs[kSavedProbs] = {};
int s_savedProbCount = 0;
void* s_patchedProbDict = nullptr;

void* ConstLong(FakeLong& object, long long value) {
    object.refcnt = 1LL << 40;
    object.type = s_longType;
    object.size = value ? 1 : 0;
    object.digit = (uint32_t)value;
    return &object;
}

// A menu button requests a one-time fill: the next time the logic reads gold or essence, the amount
// is raised to a fixed value and spending works normally afterwards. The total-gained counter is
// raised with the gold so the held amount never exceeds it.
constexpr long long kCurrencyFill = 99999;
FakeLong s_currencyFill = {};

void FillCurrency(void** slot) {
    void* value = *slot;
    if (!value || !s_longType || *(void**)((char*)value + kObType) != s_longType) return;
    auto size = *(intptr_t*)((char*)value + kObSize);
    if (size > 1 || (size == 1 && *(uint32_t*)((char*)value + kLongDigit) >= kCurrencyFill)) return;
    *slot = ConstLong(s_currencyFill, kCurrencyFill);
}

// Calls visit(key, valueSlot) for every live entry of a CPython 3.6 dict.
template <class F>
void ForEachDictEntry(void* dict, F visit) {
    const char* keys = *(const char* const*)((const char*)dict + 0x20);
    void** values = *(void** const*)((const char*)dict + 0x28);
    if (!keys) return;
    long long size = *(const long long*)(keys + 0x8);
    long long entries = *(const long long*)(keys + 0x20);
    if (size <= 0 || size > 0x10000 || entries < 0 || entries > size) return;
    int indexBytes = size <= 0xff ? 1 : size <= 0xffff ? 2 : 4;
    char* first = (char*)keys + 0x28 + size * indexBytes;
    for (long long i = 0; i < entries; i++) {
        void* k = *(void**)(first + i * 24 + 8);
        void** v = values ? &values[i] : (void**)(first + i * 24 + 16);
        if (k && *v) visit(k, v);
    }
}

bool IsType(const void* obj, const char* want) {
    const void* type = *(const void* const*)((const char*)obj + kObType);
    const char* typeName = type ? *(const char* const*)((const char*)type + kTypeName) : nullptr;
    return typeName && !strcmp(typeName, want);
}

void RestoreInscriptionProbs() {
    for (int i = 0; i < s_savedProbCount; i++) *s_savedProbs[i].slot = s_savedProbs[i].original;
    s_savedProbCount = 0;
    s_patchedProbDict = nullptr;
}

void PatchInscriptionProbs(void* table) {
    if (!IsType(table, "dict") || table == s_patchedProbDict) return;
    RestoreInscriptionProbs();
    s_patchedProbDict = table;
    void* certain = ConstLong(s_certainProb, 10000);
    ForEachDictEntry(table, [&](void* type, void** grades) {
        if (*(void**)((char*)type + kObType) != s_longType) return;
        long long id = LongValue(type);
        // Rare is made certain as well: ChooseInscription tries Gemini, exclusive, rare in that order, so
        // the slots the exclusive list cannot fill go to rare inscriptions instead of normal ones.
        bool wanted = id == kInscriptionTypeGemini || id == kInscriptionTypeExclusive || id == kInscriptionTypeRare;
        if (!wanted || !IsType(*grades, "dict")) return;
        ForEachDictEntry(*grades, [&](void*, void** prob) {
            if (*(void**)((char*)*prob + kObType) != s_longType || s_savedProbCount >= kSavedProbs) return;
            s_savedProbs[s_savedProbCount++] = { prob, *prob };
            *prob = certain;
        });
    });
}

int InscriptionCount() {
    int count = g_InscriptionCount;
    return count < 0 ? 0 : count > kMaxInscriptionCount ? kMaxInscriptionCount : count;
}

void InscriptionLookup(void** slot, const char* name) {
    if (!s_longType) return;
    // WarMgr.Query('ExclusiveInscription') reads the run's exclusive limit from the manager's m_Data dict.
    if (!strcmp(name, "m_Data")) {
        void* data = *slot;
        if (!g_MaxInscriptions || !data || !IsType(data, "dict")) return;
        ForEachDictEntry(data, [&](void* key, void** limit) {
            char text[kNameLen];
            if (!IsType(key, "str") || !CopyName(key, text) || strcmp(text, "ExclusiveInscription")) return;
            // Every slot after the Gemini one may be exclusive.
            int wanted = InscriptionCount() - 1;
            if (*(void**)((char*)*limit + kObType) != s_longType || LongValue(*limit) >= wanted) return;
            *limit = ConstLong(s_exclusiveLimit, wanted);
        });
        return;
    }
    // The table is read with a subscript, which this hook does not see, so it is reached through the
    // attribute that holds it.
    if (!strcmp(name, "m_WeaponGradeInfo")) {
        if (!g_MaxInscriptions) { if (s_patchedProbDict) RestoreInscriptionProbs(); return; }
        void* info = *slot;
        if (!info || !IsType(info, "dict")) return;
        ForEachDictEntry(info, [&](void* key, void** table) {
            char text[kNameLen];
            if (IsType(key, "str") && CopyName(key, text) && !strcmp(text, "InscriptionTypeProb")) PatchInscriptionProbs(*table);
        });
        return;
    }
    if (!g_MaxInscriptions) return;
    if (!strcmp(name, "ResetInscription")) { s_resetPending = true; return; }
    if (s_resetPending && !strcmp(name, "m_InscriptionNum")) {
        s_resetPending = false;
        void* value = *slot;
        if (!value || *(void**)((char*)value + kObType) != s_longType) return;
        int count = InscriptionCount();
        if (LongValue(value) != count) *slot = ConstLong(s_inscriptionCounts[count], count);
    }
}

// Runs after every successful dict lookup in the logic interpreter, so it must stay cheap.
void InspectLookup(void*** valueAddr, void* key) {
    __try {
        void** slot = *valueAddr;
        if (!slot || !key) return;
        const char* name = (const char*)key + kUnicodeData;
        if (!memcmp(name, "m_ID", 5)) {
            void* value = *slot;
            if (value && s_heroId > 0 && *(int*)((char*)value + kLongDigit) == s_heroId) {
                s_heroDict = slot;
                s_longType = *(void**)((char*)value + kObType);
                s_strType = *(void**)((char*)key + kObType);
            }
            return;
        }

        if (name[0] == 'm' && name[1] == '_' && (name[2] == 'A' || name[2] == 'C')) RapidFireLookup(slot, name);
        if (g_UpgradeRelics && (name[0] == 'A' || name[0] == 'G' || (name[0] == 'm' && name[2] == 'L') || (name[0] == 'm' && name[2] == 'M'))) RelicLevelLookup(slot, name);
        if (!memcmp(name, "m_CurBullet", 12)) MagazineLookup(slot);
        if (name[0] == 'R' || (name[0] == 'm' && (name[2] == 'I' || name[2] == 'W' || name[2] == 'D'))) InscriptionLookup(slot, name);

        if (!s_heroDict) return;
        if (slot <= s_heroDict || (char*)slot >= (char*)s_heroDict + kAttrWindow) {
            NoteOutside(slot, key, name);
            return;
        }
        if (!memcmp(name, "m_HP", 5)) s_found.hp = slot;
        else if (!memcmp(name, "m_Shield", 9)) s_found.shield = slot;
        else if (!memcmp(name, "m_WarCash", 10)) { if (g_FillGold) { FillCurrency(slot); g_FillGold = false; } }
        else if (!memcmp(name, "m_TotalGainWarCash", 19)) { if (g_FillGoldTotal) { FillCurrency(slot); g_FillGoldTotal = false; } }
        else if (!memcmp(name, "m_WarGSCash", 12)) { if (g_FillEssence) { FillCurrency(slot); g_FillEssence = false; } }

        Attr& attr = s_heroAttrs[slot - s_heroDict];
        if (!attr.slot && CopyName(key, attr.name)) attr.slot = slot;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool ReadInt(void** slot, long long& out) {
    void* obj = *slot;
    if (!obj || !s_longType || *(void**)((char*)obj + kObType) != s_longType) return false;
    auto size = *(intptr_t*)((char*)obj + kObSize);
    if (size < -1 || size > 1) return false;
    long long digit = *(uint32_t*)((char*)obj + kLongDigit);
    out = size == 0 ? 0 : size > 0 ? digit : -digit;
    return true;
}

void TrackAttr(Attr& attr, const char* where) {
    if (!attr.slot) return;
    long long value = 0;
    if (!ReadInt(attr.slot, value)) {
        if (attr.state == Attr::Unseen) {
            attr.state = Attr::Object;
        }
        return;
    }
    if (attr.state != Attr::Int) {
        attr.state = Attr::Int;
        attr.last = value;
        return;
    }
    if (value == attr.last) return;
    attr.last = value;
}

// Runs on the mod thread; the logic interpreter owns these objects, so every read is guarded.
void PollAttrs() {
    __try {
        if (!s_heroDict) return;
        for (auto& attr : s_heroAttrs) TrackAttr(attr, "hero");
        LONG outside = s_outsideCount;
        for (LONG i = 0; i < outside; i++) TrackAttr(s_outside[i], "other");

        Attr* picked[kGrenadeSlots] = {};
        int n = 0;
        if (g_InfiniteGrenade) {
            for (auto& attr : s_heroAttrs) {
                if (n == kGrenadeSlots) break;
                if (attr.state == Attr::Int && IsGrenadeCount(attr.name)) picked[n++] = &attr;
            }
        }
        for (int i = 0; i < kGrenadeSlots; i++) {
            if (s_grenadeAttr[i] == picked[i]) continue;
            s_grenadeAttr[i] = picked[i];
            s_slots.grenade[i] = picked[i] ? picked[i]->slot : nullptr;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

struct Asm {
    enum Label { Done, Check, Swap, LabelCount };
    std::vector<uint8_t> code;
    struct Fixup { size_t at; Label label; };
    std::vector<Fixup> fixups;
    size_t labels[LabelCount] = {};

    void Bytes(std::initializer_list<uint8_t> b) { code.insert(code.end(), b); }
    void Imm64(const void* p) {
        auto v = (uint64_t)p;
        for (int i = 0; i < 8; i++) code.push_back((uint8_t)(v >> (i * 8)));
    }
    void Jcc(uint8_t opcode, Label label) {
        code.push_back(opcode);
        fixups.push_back({ code.size(), label });
        code.push_back(0);
    }
    void Bind(Label label) { labels[label] = code.size(); }
    void JmpAbs(const void* target) {
        Bytes({ 0xFF, 0x25, 0, 0, 0, 0 });
        Imm64(target);
    }
    bool Finish(uint8_t* out) {
        for (auto& f : fixups) {
            size_t distance = labels[f.label] - (f.at + 1);
            if (distance > 127) return false;
            code[f.at] = (uint8_t)distance;
        }
        memcpy(out, code.data(), code.size());
        return true;
    }
};

// Performs the displaced lookup call, then reports the key and the slot it resolved to.
bool BuildLookupStub(uint8_t* out, const uint8_t* resume) {
    Asm a;
    a.Bytes({ 0x49, 0xBB }); a.Imm64(&s_saved);          // mov r11, &s_saved
    a.Bytes({ 0x4D, 0x89, 0x0B });                       // mov [r11], r9
    a.Bytes({ 0x49, 0x89, 0x53, 0x08 });                 // mov [r11+8], rdx
    a.Bytes({ 0xFF, 0x50, 0x10 });                       // call [rax+0x10]
    a.Bytes({ 0x48, 0x85, 0xC0 });                       // test rax, rax
    a.Jcc(0x78, Asm::Done);                              // js done
    a.Bytes({ 0x50 });                                   // push rax
    a.Bytes({ 0x48, 0x83, 0xEC, 0x28 });                 // sub rsp, 0x28
    a.Bytes({ 0x49, 0xBB }); a.Imm64(&s_saved);          // mov r11, &s_saved
    a.Bytes({ 0x49, 0x8B, 0x0B });                       // mov rcx, [r11]
    a.Bytes({ 0x49, 0x8B, 0x53, 0x08 });                 // mov rdx, [r11+8]
    a.Bytes({ 0x48, 0xB8 }); a.Imm64((void*)&InspectLookup);    // mov rax, InspectLookup
    a.Bytes({ 0xFF, 0xD0 });                             // call rax
    a.Bytes({ 0x48, 0x83, 0xC4, 0x28 });                 // add rsp, 0x28
    a.Bytes({ 0x58 });                                   // pop rax
    a.Bind(Asm::Done);
    a.Bytes({ 0x48, 0x85, 0xC0 });                       // test rax, rax
    a.JmpAbs(resume);
    return a.Finish(out);
}

// Keeps the old value when a smaller int is stored into a protected slot. Swapping the two objects
// instead of skipping the store keeps the interpreter's reference counts balanced. Toggles are
// applied by nulling entries in s_slots, so the stub itself has no on/off check.
bool BuildStoreStub(uint8_t* out, const uint8_t* resume) {
    Asm a;
    a.Bytes({ 0x53, 0x52 });                             // push rbx; push rdx
    a.Bytes({ 0x48, 0x89, 0xC3 });                       // mov rbx, rax
    a.Bytes({ 0x48, 0x8B, 0x0B });                       // mov rcx, [rbx]
    a.Bytes({ 0x48, 0x85, 0xC9 });                       // test rcx, rcx
    a.Jcc(0x74, Asm::Done);
    a.Bytes({ 0x48, 0x85, 0xF6 });                       // test rsi, rsi
    a.Jcc(0x74, Asm::Done);
    a.Bytes({ 0x48, 0xB8 }); a.Imm64(&s_slots);          // mov rax, &s_slots
    a.Bytes({ 0x48, 0x3B, 0x18 });                       // cmp rbx, [rax]       (hp)
    a.Jcc(0x74, Asm::Check);
    a.Bytes({ 0x48, 0x3B, 0x58, 0x08 });                 // cmp rbx, [rax+8]    (shield)
    a.Jcc(0x74, Asm::Check);
    a.Bytes({ 0x48, 0x3B, 0x58, 0x18 });                 // cmp rbx, [rax+0x18] (warcash)
    a.Jcc(0x74, Asm::Check);
    a.Bytes({ 0x48, 0x3B, 0x58, 0x20 });                 // cmp rbx, [rax+0x20] (totalwarcash)
    a.Jcc(0x74, Asm::Check);
    a.Bytes({ 0x48, 0x3B, 0x58, 0x28 });                 // cmp rbx, [rax+0x28] (gscash)
    a.Jcc(0x74, Asm::Check);
    a.Bytes({ 0x48, 0x3B, 0x58, 0x30 });                 // cmp rbx, [rax+0x30] (grenade 0)
    a.Jcc(0x74, Asm::Check);
    a.Bytes({ 0x48, 0x3B, 0x58, 0x38 });                 // cmp rbx, [rax+0x38] (grenade 1)
    a.Jcc(0x75, Asm::Done);
    a.Bind(Asm::Check);
    a.Bytes({ 0x48, 0x8B, 0x41, 0x08 });                 // mov rax, [rcx+8]      old type
    a.Bytes({ 0x48, 0x3B, 0x46, 0x08 });                 // cmp rax, [rsi+8]      new type
    a.Jcc(0x75, Asm::Done);
    a.Bytes({ 0x48, 0x83, 0x79, 0x10, 0x01 });           // cmp qword [rcx+0x10], 1   old is a one-digit int
    a.Jcc(0x75, Asm::Done);
    a.Bytes({ 0x48, 0x8B, 0x46, 0x10 });                 // mov rax, [rsi+0x10]   new digit count
    a.Bytes({ 0x48, 0x85, 0xC0 });                       // test rax, rax
    a.Jcc(0x74, Asm::Swap);                              // zero
    a.Jcc(0x78, Asm::Swap);                              // negative
    a.Bytes({ 0x48, 0x83, 0xF8, 0x01 });                 // cmp rax, 1
    a.Jcc(0x75, Asm::Done);
    a.Bytes({ 0x8B, 0x51, 0x18 });                       // mov edx, [rcx+0x18]
    a.Bytes({ 0x39, 0x56, 0x18 });                       // cmp [rsi+0x18], edx
    a.Jcc(0x73, Asm::Done);                              // jae
    a.Bind(Asm::Swap);
    a.Bytes({ 0x48, 0x89, 0xF2 });                       // mov rdx, rsi
    a.Bytes({ 0x48, 0x89, 0xCE });                       // mov rsi, rcx
    a.Bytes({ 0x48, 0x89, 0xD1 });                       // mov rcx, rdx
    a.Bytes({ 0x48, 0xB8 }); a.Imm64(&s_slots);          // mov rax, &s_slots
    a.Bytes({ 0xFF, 0x40, 0x10 });                       // inc dword [rax+0x10]
    a.Bind(Asm::Done);
    a.Bytes({ 0x48, 0x89, 0x33 });                       // mov [rbx], rsi
    a.Bytes({ 0x5A, 0x5B });                             // pop rdx; pop rbx
    a.JmpAbs(resume);
    return a.Finish(out);
}

uint8_t* FindUnique(HMODULE module, const char* pattern, const char* what) {
    std::vector<int> pat;
    for (const char* p = pattern; *p;) {
        if (*p == ' ') { p++; continue; }
        if (*p == '?') { pat.push_back(-1); p++; continue; }
        pat.push_back((int)strtoul(p, nullptr, 16));
        p += 2;
    }

    auto base = (uint8_t*)module;
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto section = IMAGE_FIRST_SECTION(nt);
    uint8_t* found = nullptr;
    int matches = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, section++) {
        if (memcmp(section->Name, ".text", 6) != 0) continue;
        uint8_t* start = base + section->VirtualAddress;
        size_t size = section->Misc.VirtualSize;
        if (size < pat.size()) continue;
        for (size_t at = 0; at + pat.size() <= size; at++) {
            size_t k = 0;
            while (k < pat.size() && (pat[k] < 0 || start[at + k] == pat[k])) k++;
            if (k < pat.size()) continue;
            matches++;
            found = start + at;
        }
    }
    if (matches != 1) {
        ModLog("[GFR Mod] godmode: %s pattern matched %d times in m1logic4.dll, expected 1\n", what, matches);
        return nullptr;
    }
    return found;
}

// --- Direct syscall bypass for hooked NtProtectVirtualMemory ---
typedef NTSTATUS (NTAPI *NtProtectVirtualMemory_t)(
    HANDLE ProcessHandle, PVOID* BaseAddress, PSIZE_T RegionSize,
    ULONG NewProtect, PULONG OldProtect);

NtProtectVirtualMemory_t s_syscallProtect = nullptr;

void InitSyscallStub() {
    HANDLE hFile = CreateFileA("C:\\Windows\\System32\\ntdll.dll",
        GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        ModLog("[GFR Mod] godmode: cannot open ntdll.dll from disk (error %lu)\n", GetLastError());
        return;
    }

    HANDLE hMap = CreateFileMappingA(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        ModLog("[GFR Mod] godmode: cannot map ntdll.dll (error %lu)\n", GetLastError());
        CloseHandle(hFile);
        return;
    }

    auto mapped = (uint8_t*)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!mapped) {
        ModLog("[GFR Mod] godmode: MapViewOfFile failed (error %lu)\n", GetLastError());
        CloseHandle(hMap);
        CloseHandle(hFile);
        return;
    }

    // Parse PE to find NtProtectVirtualMemory export
    auto dos = (IMAGE_DOS_HEADER*)mapped;
    auto nt = (IMAGE_NT_HEADERS*)(mapped + dos->e_lfanew);
    auto& exportDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    auto exports = (IMAGE_EXPORT_DIRECTORY*)(mapped + exportDir.VirtualAddress);
    auto names = (DWORD*)(mapped + exports->AddressOfNames);
    auto ordinals = (WORD*)(mapped + exports->AddressOfNameOrdinals);
    auto functions = (DWORD*)(mapped + exports->AddressOfFunctions);

    DWORD funcRVA = 0;
    for (DWORD i = 0; i < exports->NumberOfNames; i++) {
        const char* name = (const char*)(mapped + names[i]);
        if (strcmp(name, "NtProtectVirtualMemory") == 0) {
            funcRVA = functions[ordinals[i]];
            break;
        }
    }

    if (!funcRVA) {
        ModLog("[GFR Mod] godmode: NtProtectVirtualMemory not found in ntdll exports\n");
        UnmapViewOfFile(mapped);
        CloseHandle(hMap);
        CloseHandle(hFile);
        return;
    }

    // Read the SSN from the clean on-disk copy
    uint8_t* func = mapped + funcRVA;
    if (func[0] != 0x4C || func[1] != 0x8B || func[2] != 0xD1 || func[3] != 0xB8) {
        ModLog("[GFR Mod] godmode: unexpected ntdll stub prefix at RVA 0x%lx: %02x %02x %02x %02x\n",
            funcRVA, func[0], func[1], func[2], func[3]);
        UnmapViewOfFile(mapped);
        CloseHandle(hMap);
        CloseHandle(hFile);
        return;
    }

    DWORD ssn = *(DWORD*)(func + 4);

    UnmapViewOfFile(mapped);
    CloseHandle(hMap);
    CloseHandle(hFile);

    // Build syscall stub in executable memory
    auto stub = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub) {
        ModLog("[GFR Mod] godmode: VirtualAlloc for syscall stub failed (error %lu)\n", GetLastError());
        return;
    }

    uint8_t shellcode[] = {
        0x4C, 0x8B, 0xD1,                          // mov r10, rcx
        0xB8, 0x00, 0x00, 0x00, 0x00,              // mov eax, <SSN>
        0x0F, 0x05,                                 // syscall
        0xC3                                        // ret
    };
    memcpy(shellcode + 4, &ssn, sizeof(ssn));
    memcpy(stub, shellcode, sizeof(shellcode));

    s_syscallProtect = (NtProtectVirtualMemory_t)stub;
}

bool SyscallProtect(void* addr, size_t len, DWORD newProt, DWORD* oldProt) {
    if (!s_syscallProtect) return false;
    PVOID base = addr;
    SIZE_T size = len;
    NTSTATUS status = s_syscallProtect(GetCurrentProcess(), &base, &size, newProt, (PULONG)oldProt);
    return status >= 0;
}

constexpr size_t kStubSize = 0x100;
constexpr uintptr_t kNearRange = 0x70000000;

struct Patch {
    uint8_t* site;
    uint8_t original[kSiteLen];
};
Patch s_patches[2] = {};
int s_patchCount = 0;

// The patch is a rel32 jump, so the stubs have to sit within 2 GB of the logic module.
uint8_t* AllocNear(uint8_t* origin) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uintptr_t step = si.dwAllocationGranularity;
    uintptr_t start = (uintptr_t)origin & ~(step - 1);
    for (uintptr_t delta = step; delta < kNearRange; delta += step) {
        for (uintptr_t addr : { start + delta, start - delta }) {
            MEMORY_BASIC_INFORMATION mbi;
            if (!VirtualQuery((void*)addr, &mbi, sizeof(mbi)) || mbi.State != MEM_FREE) continue;
            if (auto mem = VirtualAlloc((void*)addr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE))
                return (uint8_t*)mem;
        }
    }
    return nullptr;
}

// The module is protected and can refuse protection changes. Never drop execute: the logic thread runs this page.
bool WriteCode(uint8_t* at, const uint8_t* bytes, size_t len, const char* what) {
    // Try direct syscall first (bypasses hooked NtProtectVirtualMemory)
    if (s_syscallProtect) {
        DWORD old = 0;
        if (SyscallProtect(at, len, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(at, bytes, len);
            SyscallProtect(at, len, old, &old);
            FlushInstructionCache(GetCurrentProcess(), at, len);
            return true;
        }
        ModLog("[GFR Mod] godmode: syscall protect failed for %s, trying fallbacks\n", what);
    }
    // Fallback: regular VirtualProtect (works for unprotected modules)
    for (DWORD protect : { PAGE_EXECUTE_READWRITE, PAGE_EXECUTE_WRITECOPY }) {
        DWORD old = 0;
        if (!VirtualProtect(at, len, protect, &old)) continue;
        memcpy(at, bytes, len);
        VirtualProtect(at, len, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, len);
        return true;
    }
    DWORD protectError = GetLastError();
    SIZE_T written = 0;
    if (WriteProcessMemory(GetCurrentProcess(), at, bytes, len, &written) && written == len) {
        FlushInstructionCache(GetCurrentProcess(), at, len);
        return true;
    }
    ModLog("[GFR Mod] godmode: cannot write %s site %p (VirtualProtect error %lu, WriteProcessMemory error %lu)\n",
        what, (void*)at, protectError, GetLastError());
    return false;
}

bool PatchSite(uint8_t* site, uint8_t* stub, const char* what) {
    uint8_t jump[kSiteLen] = { 0xE9, 0, 0, 0, 0, 0x90 };
    int32_t rel = (int32_t)(stub - (site + 5));
    memcpy(jump + 1, &rel, sizeof(rel));

    Patch& patch = s_patches[s_patchCount];
    patch.site = site;
    memcpy(patch.original, site, kSiteLen);
    if (!WriteCode(site, jump, kSiteLen, what)) return false;
    s_patchCount++;
    return true;
}

void RestorePatches() {
    while (s_patchCount > 0) {
        Patch& patch = s_patches[--s_patchCount];
        WriteCode(patch.site, patch.original, kSiteLen, "restore");
    }
}

void InstallLogicHooks() {
    HMODULE logic = GetModuleHandleA("m1logic4.dll");
    if (!logic) return;

    if (!s_syscallProtect) InitSyscallStub();

    s_state = State::Failed;
    uint8_t* lookup = nullptr;
    uint8_t* store = nullptr;
    __try {
        lookup = FindUnique(logic, kLookupSite, "lookup");
        store = FindUnique(logic, kStoreSite, "store");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ModLog("[GFR Mod] godmode: scanning m1logic4.dll faulted\n");
        return;
    }
    if (!lookup || !store) return;

    uint8_t* stubs = AllocNear(lookup);
    if (!stubs) {
        ModLog("[GFR Mod] godmode: no free memory near m1logic4.dll for the stubs\n");
        return;
    }
    if (!BuildLookupStub(stubs, lookup + kSiteLen) || !BuildStoreStub(stubs + kStubSize, store + kSiteLen)) {
        ModLog("[GFR Mod] godmode: a stub jump is out of short range, not patching\n");
        return;
    }

    if (!PatchSite(lookup, stubs, "lookup") || !PatchSite(store, stubs + kStubSize, "store")) {
        RestorePatches();
        return;
    }
    s_state = State::Installed;
    ModLog("[GFR Mod] godmode: logic hooks installed, lookup=m1logic4+0x%llx store=m1logic4+0x%llx stubs=%p\n",
        (unsigned long long)(lookup - (uint8_t*)logic), (unsigned long long)(store - (uint8_t*)logic), (void*)stubs);
}
}

void Godmode::Init() {
    if (auto equip = il2::Class(g_ImgCSharp, "", "HeroEquipWeapon"))
        s_clientMagazineMax = il2cpp_class_get_field_from_name(equip, "m_CurMaxBulletNum");
    auto sight = il2::Class(g_ImgCSharp, "", "Sight_logic");
    s_heroIdOff = il2::FieldOffset(sight, "HeroID", s_heroIdOff);
    AddHook(hkUpdate, &UpdateDetour);
}

// The local hero's id, for code outside this file that has to tell it from other heroes.
int LocalHeroId() {
    return s_heroId;
}

// True while the client is in a run: Sight_logic.Update only ticks there.
bool LocalRunActive() {
    return s_lastUpdate && GetTickCount() - s_lastUpdate < kRunIdleMs;
}

void Godmode::Tick() {
    if (s_state == State::Installed) {
        if (s_heroId == 0) {
            __try {
                int id = GetMainCtrlId();
                if (id > 0) {
                    InterlockedExchange(&s_heroId, id);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        Publish();
        DWORD now = GetTickCount();
        if (now - s_lastPoll >= kPollMs) {
            s_lastPoll = now;
            PollAttrs();
        }
        return;
    }
    if (s_state != State::Pending || !g_HooksInstalled.load(std::memory_order_acquire)) return;
    DWORD now = GetTickCount();
    if (now - s_lastAttempt < kInstallRetryMs) return;
    s_lastAttempt = now;
    InstallLogicHooks();
}

void Godmode::Shutdown() {
    // These logic values point at objects inside this module.
    RestoreInscriptionProbs();
    RestorePatches();
}

