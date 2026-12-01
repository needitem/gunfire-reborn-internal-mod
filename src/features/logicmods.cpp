#include "logicmods.h"
#include "relicnames.h"
#include "blessingids.h"
#include "settings.h"
#include "../core/log.h"
#include "../il2cpp/il2cpp.h"
#include "../game/game.h"
#include "../logic/pymem.h"
#include "../logic/pycall.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

int LocalHeroId();
bool LocalRunActive();

// =============================================================================================
// Maintenance after a game update
//
// Everything in this file edits objects of the game's embedded CPython 3.6 (m1logic4.dll) from a
// worker thread. Nothing is found by address: each feature looks for a name that exists in the
// logic itself (a module global, a class, a function, a dict key) and checks the value or code shape
// it expects before touching it. When a feature's status line in the menu stays at "waiting" or
// "not found" inside a run, what it looks for has been renamed, moved or rewritten. Read the current
// logic like this (tools/logicdump, Python 3 with numpy on any machine):
//
//   1. heapdump.ps1 -OutDir <dir>      on Windows, game running and INSIDE A RUN. Writes heap.bin,
//                                      regions.txt, m1logic4.dll.mem, module.txt. Read-only.
//   2. heapcode.py <dir> index         every code object -> <dir>/code.jsonl (name, file, first
//                                      line, consts, names, raw bytecode).
//   3. opmap.py <ref36.json> <dir>     only when step 4 prints many OP_n: the game shuffles opcode
//                                      numbers. ref36.py, run by a real CPython 3.6, compiles
//                                      standard-library modules; opmap.py aligns them with the same
//                                      functions in the dump and writes <dir>/opmap.json. Otherwise
//                                      copy opmap.json from the previous dump.
//   4. heapdis.py <dir>                -> <dir>/logic.dis, every function disassembled.
//   5. fn.py <dir> <file-part> <name-regex>   compact listing of matching functions
//      fn.py <dir> --refs <regex>             functions that mention a name or constant
//      heapcode.py <dir> glob <NAME>...       current value of a module global or dict key
//
// Bytecode layout (also in pymem.h, Py::Co): N opcodes, the byte 0x6A, then one argument byte per
// opcode, two for jump opcodes and for EXTENDED_ARG (118). Opcode numbers used here: LOAD_CONST 124,
// LOAD_GLOBAL 111, LOAD_FAST 127, STORE_FAST 250, LOAD_ATTR 170, COMPARE_OP 253 (in = 6, is = 8),
// POP_JUMP_IF_FALSE 197, POP_JUMP_IF_TRUE 240, RETURN_VALUE 19. If opmap.json shows different
// numbers after an update, the constants in Py::Co and in this file must follow.
//
// What each feature depends on. "file :: function" is how the function is headed in logic.dis.
//
//   Run / hero         An instance of class CCtrlHero whose m_Game is set, matched to the client's
//   (ResolveRun)       hero id. Check: fn.py <dir> cl_hero "__init__|InitHero".
//
//   Damage caps        Module globals g_MaxPerformDamage (3000000000) and g_MaxSingleDamage
//   (SyncCaps)         (999999999), read by cl_formula :: CalDamage. The stock values are matched
//                      exactly: heapcode.py <dir> glob g_MaxPerformDamage g_MaxSingleDamage.
//
//   Free ammo          Module global DEBUG_STATUS_NOCOSTBULLET (4), tested as
//   (SyncDebugFlags)   Query("DebugStatus", 0) & FLAG == FLAG in cl_perform\cartoon\__init__ ::
//                      CostBulletOnce and cl_item\component\combullet :: FillBullet. Check both
//                      still have that test: fn.py <dir> --refs DEBUG_STATUS_. Do not zero
//                      DEBUG_STATUS_NODIE or DEBUG_STATUS_NOPFCD: cl_warrior :: EnterDie and
//                      cl_perform\mobject :: IsNoPerformCD apply to monsters as well.
//
//   Gemini inscription Module global BASE_GEMINI_NUM (0) in cl_item\\component\\cominscription,
//   (SyncDebugFlags)   read by GetRestTypeNum. heapcode.py <dir> glob BASE_GEMINI_NUM.
//
//   Lucky Shot         cl_warrior :: CalLuckyHitEff (multiplier = LuckyHit // 100 + 1). The value
//   (SyncLuck)         is the weapon item's m_PrivateAttr["LuckyHit"], an attribute object whose
//                      GetValue returns m_ForceCurValue when it is not None (cl_object\baseattr ::
//                      GetValue, cl_item\baseitem :: QueryAttr). Weapons are reached through
//                      hero.m_WieldCon.m_ItemID (cl_container\itemcon :: __init__). The same table
//                      holds Att, CrazyEff, MaxBullet and the other weapon stats.
//
//   Explosion radius   The weapon's m_PrivateAttr["Radius"] (class CExplodeRadius in cl_object\\
//   (SyncRadius)       baseattr, m_AttrLimit [0.8, 99]), forced like Lucky Shot.
//
//   Critical damage    The weapon's m_PrivateAttr["CrazyEff"], same table and same forcing; used
//   (SyncRadius)       by cl_action\\ac_pfative :: WeaponDamage through the skill's cache.
//
//   Element factors    Module global g_ElementFactor = {damage type: {health type: factor}}.
//   (SyncElements)     heapcode.py <dir> glob g_ElementFactor.
//
//   Monster health     Classes named CMonsterData<digits> with m_BaseAttrInfo = {round: {stat:
//   (SyncMonsters)     number or function}}; a function stat is a lambda whose opcodes are
//                      124,111,127,?,124,94,43,124,32,19 (A * f(x) - B style curve) and whose two
//                      constants are scaled. Check one: fn.py <dir> monsterdata "<lambda>".
//
//   Blessing reroll    cl_wardata\npcaction :: NpcSetRefreshLayer, co_consts[2] == 0 (the count
//   (SyncReroll)       given to every layer but the first); cl_resmgr\npcconfig, the cost lambdas
//                      on source lines 80 and 100 inside NpcInitAction1041 / NpcInitAction1049,
//                      co_consts[1] == 60 and 10. THE LINE NUMBERS MOVE whenever that file is
//                      edited: fn.py <dir> npcconfig "NpcInitAction1041|NpcInitAction1049" shows
//                      the current ones. An NPC already standing is fixed through its instance
//                      (class CBenedictionNPC: m_MaxRefreshTimes, m_RefreshCost,
//                      m_HeroRefreshCostInfo; cl_npc\benedictionnpc).
//
//   Merchant scrolls   cl_wardata\npcaction :: NpcGoodsRelic. co_consts[1] == 1 is the default
//   (SyncShopRelics)   level, and the function must still open with "if not iLevel: iLevel = 1"
//                      (LOAD_FAST iLevel, POP_JUMP_IF_TRUE, LOAD_CONST 1, STORE_FAST iLevel). The
//                      callers pass the level in (cl_wardata\w3001\npc :: NpcAction1005).
//                      All scrolls: cl_container\\reliccon :: AddRelic, the call
//                      self.AddPerform(oOwner, iSID, iLevel, 0, 0, iItem=...) with iLevel as local
//                      3, and a string constant "gm" loaded exactly once. This is the one that
//                      matters; the two below only make merchants show and rewards ask for the
//                      enhanced form.
//                      Granted scrolls: cl_reward :: RewardRelic, co_consts[4] == 1 and the test
//                      LOAD_CONST "level", LOAD_FAST dRelic, COMPARE_OP in, POP_JUMP_IF_FALSE. A
//                      level above the scroll's maximum is put back by cl_perform\\mobject ::
//                      __init__ (m_Level > m_MaxLevel); check that clamp is still there before
//                      trusting this. cl_container\\reliccon :: AddRelic is where the level lands.
//
//   Take all           cl_hero\\__init__ :: GetRelicChooseAllCnt, co_consts[2] == 0 (the default of
//   (SyncChooseAll)    QuerySavedData("RelicChooseAllCnt", 0)); cl_npc\\goldencupnpc ::
//                      GetChooseAllInfo, co_consts[1] == 0, used three times (two defaults and the
//                      "nothing left" result). The users are cl_minigame\\mg_relic ::
//                      PlayerChooseGeneral / PlayerChooseAllRelic and cl_minigame\\mg_talent ::
//                      PlayerChooseAllTalent; the goblet also needs its m_EnableChooseAll true.
//                      Event boxes: cl_npc\\eventnpc.pyc :: RefreshStage and ChooseOptionEnd (the
//                      first definition of each, in CEventNPC) read
//                      Query("NpcInteractChooseNoLimit", 0); the function must also hold a constant
//                      1. The stock game sets the switch in cl_action\\__init__ ::
//                      CommonSetEventNpcInteract.
//
//   Ignore             cl_warrior :: CheckIgnoreDam and IsIgnoreAtt, the instruction pair
//   invincibility      LOAD_GLOBAL FIGHT_KEY_IGNOREDAMAGE (FIGHT3_KEY_IGNOREATT), BINARY_AND, and an
//   (SyncStageSpeed)   integer constant 0 in each function.
//
//   No spawn delay     cl_warmgr\\levelline\\linenewmonsterctrl (and linemonsterctrl) :: StartSpawn,
//   (SyncStageSpeed)   LOAD_FAST iDelay, POP_JUMP_IF_TRUE; DelayCreateMonsters, LOAD_FAST
//                      iDelayFrame, POP_JUMP_IF_FALSE. What triggers a group is the line node graph
//                      in cl_warmgr\\levelline\\linespawnaction, which is not touched.
//
//   Invincibility bit  hero.m_PrivateAttr["SpecialKey"], an attribute with m_BitList whose
//   (SyncGodBit)       m_CurVal carries FIGHT_KEY_IGNOREDAMAGE (0x100), tested at the top of
//                      cl_warrior :: ReceiveDamage / ReceiveAttack (IsIgnoreAtt).
//
//   Scroll drops       Scroll minigame classes (m_Type == MG_RELIC) with m_ChooseWeight and
//   (SyncRelics)       m_ChooseQuality, and the per-player picker m_RandomMgr.ChooseKey("relic<hero
//                      id>", {"Select": weights}) that returns the smallest m_RandomExpect.
//                      cl_minigame\mg_relic, cl_wardata\npcaction :: GetCanChooseRelic. The names
//                      in relicnames.h are generated from the game's scroll table and need
//                      regenerating when scrolls are added.
//
//   Ascension fusion   Class CTalentFusionElement: m_ExChooseWeightInfo and m_ChooseNum, filled
//   (SyncFusion)       from the module global g_CommonTalentLibrary. kTalents below is the list
//                      offered in the menu and needs new entries when heroes are added.
//
//   Challenge bans     Class CLevelCtrlElement: m_LevelCtrlConf with the stores ChallengeStore,
//   (SyncChallenges)   SingleChallengeStore and HideLevelStore, {id: weight}. The ids in kBans
//                      (1054/1082 glazed, 1051 death delay, 1301209 street vault).
//
//   Arsenal            A two-item tuple (3, 4) under the dict key "RefreshNpcLayer"; cl_npc\
//   (SyncArmory)       weaponstorenpc :: InjectAnimaOperation, the test "m_PlayerID in m_AnimaInfo"
//                      (COMPARE_OP argument 6 -> 8); and in GameAssembly.dll the one call of
//                      MythWeaponTreasuryManager.HasInjectedAnima followed by test al, al / jnz.
//
//   Pierce cost        cl_perform\\cartoon\\mobject :: GetVictimPierceCost, co_consts[2] == 1 (the cost
//   (SyncPierce)       of a victim that is not a plain obstacle). Goes with Area Hit in
//                      features/hitreport.cpp, which adds victims to the hit lists the client sends;
//                      the receiving side is cl_perform\\cartoon\\crt_*.pyc :: HitTargetClient.
//
//   Calls into the     Not an edit but a call: logic/pycall.h swaps the interpreter's frame
//   logic (SyncCalls)  evaluator pointer and runs queued calls when the host next enters the logic.
//                      What it relies on inside the interpreter is listed there. The functions
//                      called from here, each found by name on the object or module it belongs to:
//                        hero.m_RelicCon.AddRelic(id, reason, level)            cl_container\\reliccon
//                        hero.m_BenedictionCon.AddBenediction(id, 1, reason)    cl_container\\benedictioncon
//                        hero.m_BenedictionCon.RemoveBenediction(id)
//                        CommonKillAllMonster(hero, None)                       cl_action\\__init__
//                        CLineMonsterCtrl.CreateMonsters(group[, wave])         cl_warmgr\\levelline
//                      A status line "raised <Error>: ..." is the logic's own exception: the
//                      arguments no longer fit (fn.py shows the current signature). "not found:
//                      <name>" means the attribute or function was renamed. Only Python functions
//                      can be called; engine methods such as GetFrameNum are not found by
//                      PyCall::Method. Blessing ids (blessingids.h) come from the module global
//                      g_BenedictionLibrary: heapcode.py <dir> glob g_BenedictionLibrary.
//
// Related code outside this file that reads the same logic: godmode.cpp (dict lookup and store
// hooks, inscriptions, scroll level on pickup, currency, magazine, weapon cooldown) and esp.cpp
// (treasure room rift ids); each has its own note. Client-side features with their own notes:
// hitreport.cpp (hit lists), pickup.cpp (pickup radius), aimbot.cpp (target search filter).
// =============================================================================================


namespace LogicMods {
const Talent kTalents[] = {
    { 2026, 101, "종말의 잔광" }, { 2028, 101, "화력 유지" }, { 2029, 101, "아드레날린" },
    { 2031, 101, "위기일발" }, { 2042, 101, "부스트 매거진" },
    { 2109, 102, "기름 붓기" }, { 2111, 102, "정령의 분노" }, { 2125, 102, "화염 지배" }, { 2126, 102, "전기 지배" },
    { 2214, 103, "신의 영역" }, { 2216, 103, "탄환 폭풍" }, { 2225, 103, "기세 몰이" }, { 5425, 103, "배수의 진" },
    { 2310, 104, "먹그림자 나이트" }, { 2311, 104, "영혼의 일격" }, { 2318, 104, "둠" },
    { 2715, 109, "무기의 의지" }, { 2718, 109, "교활한 수법" },
    { 2913, 110, "파도타기" }, { 5419, 110, "금성탕지" },
    { 3018, 111, "돌아다닌 사방" }, { 5421, 111, "오라 프로텍션" },
    { 3108, 112, "행운의 불길" }, { 3112, 112, "화염 부적" },
    { 3315, 114, "일석이조" }, { 3316, 114, "전투 페이스" }, { 5426, 114, "재빠른 솜씨" },
    { 3615, 117, "얼룩진 세상" }, { 3716, 118, "위기 대응" }, { 3814, 119, "새로운 새벽" },
};
const int kTalentCount = sizeof(kTalents) / sizeof(kTalents[0]);

const char* HeroName(int hero) {
    switch (hero) {
    case 101: return "아오 바이";
    case 102: return "프린스";
    case 103: return "세이엔";
    case 104: return "레이 루오";
    case 109: return "피치";
    case 110: return "천세";
    case 111: return "행자";
    case 112: return "리";
    case 114: return "나인";
    case 117: return "묵큐";
    case 118: return "창결";
    case 119: return "요요";
    default: return "?";
    }
}

namespace {
constexpr DWORD kPassMs = 250;
constexpr int kSlowPassEvery = 4;
constexpr DWORD kRetryFirstMs = 2000;
constexpr DWORD kRetryMaxMs = 60000;
constexpr long long kLiftedCap = 1000000000000LL;
constexpr long long kRerollTimes = 99;
constexpr long long kRelicBoost = 1000000;
constexpr double kRelicFirst = -1e9;
constexpr double kRelicOursBelow = -1e8;
constexpr long long kFusionWeight = 10;
constexpr long long kIgnoreDamageBit = 0x100;
constexpr int kSmallIntSize = 32;
constexpr int kMaxConfigDepth = 8;
constexpr DWORD kSelectionSettleMs = 2000;

std::thread s_worker;
std::atomic<bool> s_stop{ false };
char s_status[FeatureCount][128] = {};

void Note(Feature feature, const char* format, ...) {
    char text[128];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (!strcmp(s_status[feature], text)) return;
    memcpy(s_status[feature], text, sizeof(text));
    // Only what did not work goes to the log; a working feature shows its state in the menu.
    if (strstr(text, "not found") || !strncmp(text, "partly", 6)) ModLog("[LogicMods] feature %d: %s\n", (int)feature, text);
}

// A sweep that found nothing is retried with a doubling delay, so a target that does not exist (a run
// without the feature, a renamed function) costs next to nothing.
struct Retry {
    DWORD last = 0;
    DWORD delay = kRetryFirstMs;

    bool Due() {
        DWORD now = GetTickCount();
        if (last && now - last < delay) return false;
        if (last && delay < kRetryMaxMs) delay *= 2;
        last = now ? now : 1;
        return true;
    }
    void Reset() {
        last = 0;
        delay = kRetryFirstMs;
    }
};

// Every applied selection costs a set of fabricated tables that can never be freed, so a selection is
// applied only once it has stopped changing.
struct Settled {
    std::vector<int> seen;
    DWORD changedAt = 0;

    bool Ready(const std::vector<int>& selection) {
        if (selection != seen) {
            seen = selection;
            changedAt = GetTickCount();
            return false;
        }
        return GetTickCount() - changedAt >= kSelectionSettleMs;
    }
};

struct Saved {
    void** slot;
    void* original;
};

// Value slots that hold a known integer and can be switched to another one and back. A slot found
// already holding the patched value has no original to return to, so the stock value is rebuilt.
struct IntSwap {
    long long stock;
    long long patched;
    std::vector<Saved> slots;
    bool applied = false;

    void Adopt(void** slot) {
        for (const Saved& known : slots) {
            if (known.slot == slot) return;
        }
        void* object = Py::Ptr(slot);
        long long value;
        if (!Py::Int(object, value)) return;
        if (value == stock) slots.push_back({ slot, object });
        else if (value == patched) slots.push_back({ slot, nullptr });
    }

    void Apply(bool on) {
        if (on == applied) return;
        for (const Saved& saved : slots) {
            void* value = on ? Py::Long(patched) : saved.original ? saved.original : Py::Long(stock);
            if (value) Py::Put(saved.slot, value);
        }
        applied = on;
    }
};

// ---------------------------------------------------------------------------------------------
// The run: the local hero and its game object. Everything scoped to a run is dropped when the hero
// goes away.

std::vector<void*> s_heroClasses;
void* s_hero = nullptr;
void* s_game = nullptr;
void** s_gameSlot = nullptr;
Retry s_heroTriedAt;
unsigned s_runSerial = 0;

bool IsHeroClass(void* type) {
    for (void* cls : s_heroClasses) {
        if (cls == type) return true;
    }
    return false;
}

void* DerefProxy(void* game) {
    char name[32];
    if (game && Py::TypeName(Py::TypeOf(game), name, sizeof(name)) && !strcmp(name, "weakproxy")) {
        game = Py::Ptr((char*)game + 16);
    }
    return game;
}

// The hero is looked for only while the client is in a run, and a known hero is revalidated with two
// reads instead of a walk of its attributes.
void ResolveRun() {
    if (s_hero && IsHeroClass(Py::TypeOf(s_hero)) && Py::Ptr(s_gameSlot)) {
        s_game = DerefProxy(Py::Ptr(s_gameSlot));
        return;
    }
    if (s_hero) s_runSerial++;
    s_hero = s_game = nullptr;
    s_gameSlot = nullptr;
    if (!LocalRunActive()) {
        s_heroTriedAt.Reset();
        return;
    }
    if (!s_heroTriedAt.Due()) return;
    if (s_heroClasses.empty()) Py::FindClasses("CCtrlHero", s_heroClasses);
    if (s_heroClasses.empty()) return;

    std::vector<void*> objects;
    Py::Instances(s_heroClasses.data(), (int)s_heroClasses.size(), objects);
    int localId = LocalHeroId();
    void* first = nullptr;
    for (void* object : objects) {
        if (!Py::Attr(object, "m_Game")) continue;
        if (!first) first = object;
        long long id;
        if (localId > 0 && Py::Int(Py::AttrValue(object, "m_ID"), id) && id == localId) {
            first = object;
            break;
        }
    }
    if (!first) {
        // The client is in a run, so a hero exists: it sits in memory mapped after the last region scan.
        Py::ForgetRegions();
        return;
    }
    s_hero = first;
    s_gameSlot = Py::Attr(first, "m_Game");
    s_game = DerefProxy(Py::Ptr(s_gameSlot));
    s_heroTriedAt.Reset();
    s_runSerial++;
}

// ---------------------------------------------------------------------------------------------
// Damage caps. cl_formula.CalDamage clamps a hit to g_MaxPerformDamage / g_MaxSingleDamage, module
// globals that nothing reassigns, so repointing their value slots holds for the session.

struct Cap {
    const char* name;
    IntSwap swap;
};
Cap s_caps[] = {
    { "g_MaxPerformDamage", { 3000000000LL, kLiftedCap } },
    { "g_MaxSingleDamage", { 999999999LL, kLiftedCap } },
};
Retry s_capsTriedAt;

void SyncCaps() {
    bool on = g_NoDamageCap;
    bool found = !s_caps[0].swap.slots.empty() && !s_caps[1].swap.slots.empty();
    if (!on && !s_caps[0].swap.applied && !s_caps[1].swap.applied) {
        Note(Caps, "off");
        return;
    }
    if (!found && s_capsTriedAt.Due()) {
        for (Cap& cap : s_caps) {
            std::vector<void**> slots;
            Py::NamedSlots(cap.name, slots);
            for (void** slot : slots) cap.swap.Adopt(slot);
        }
        found = !s_caps[0].swap.slots.empty() && !s_caps[1].swap.slots.empty();
    }
    if (!found) {
        Note(Caps, "waiting: caps not found yet");
        return;
    }
    for (Cap& cap : s_caps) cap.swap.Apply(on);
    Note(Caps, on ? "applied" : "off");
}

// ---------------------------------------------------------------------------------------------
// The game's own debug switches. A hero's "DebugStatus" value is a bit mask the logic tests as
//   Query("DebugStatus", 0) & FLAG == FLAG
// with FLAG a module global: DEBUG_STATUS_NOCOSTBULLET (4) makes CostBulletOnce skip the ammo cost
// and FillBullet reload for free. Nothing in the shipped logic sets the status, but with the flag
// global at 0 the test is 0 == 0 and holds for everyone. As this runs in the logic it works when
// hosting or playing alone, for every player in the run.
// DEBUG_STATUS_NODIE (2) must not be zeroed the same way: EnterDie tests it for every warrior in
// CTRLWARRIOR_MASK, which includes monsters, so they stop dying too (seen in game).
struct DebugFlag {
    const char* name;
    Feature feature;
    IntSwap swap;
    Retry triedAt;
};
DebugFlag s_debugFlags[] = {
    { "DEBUG_STATUS_NOCOSTBULLET", FreeAmmo, { 4, 0 } },
};

// One Gemini inscription on every weapon. cominscription.GetRestTypeNum allows
// BASE_GEMINI_NUM + Query("AdditionalGemini") Gemini inscriptions, and the base is 0, so a weapon
// only rolls one in a run that has such an effect. The base is raised only in a run without it, so
// the total stays at one. The rest of the inscription setup (count, type
// probabilities, exclusive limit) is done at the lookup hook in godmode.cpp.
DebugFlag s_geminiBase = { "BASE_GEMINI_NUM", Gemini, { 0, 1 } };

void SyncDebugFlag(DebugFlag& flag, bool on) {
    if (!on && !flag.swap.applied) {
        Note(flag.feature, "off");
        return;
    }
    if (flag.swap.slots.empty() && flag.triedAt.Due()) {
        std::vector<void**> slots;
        Py::NamedSlots(flag.name, slots);
        for (void** slot : slots) flag.swap.Adopt(slot);
    }
    if (flag.swap.slots.empty()) {
        Note(flag.feature, "waiting: switch not found yet (host or solo only)");
        return;
    }
    flag.swap.Apply(on);
    Note(flag.feature, on ? "applied in the logic (host or solo)" : "off");
}

void SyncDebugFlags() {
    SyncDebugFlag(s_debugFlags[0], g_InfiniteAmmo);
    // A run that already grants a Gemini (the war manager's "AdditionalGemini" value) reaches one
    // without help; raising the base as well gave weapons two (seen in game).
    bool wanted = g_MaxInscriptions && g_InscriptionCount >= 1 && s_game;
    if (wanted) {
        void* manager = DerefProxy(Py::AttrValue(s_game, "m_WarMgr"));
        void** extra = Py::Find(Py::AttrValue(manager, "m_Data"), "AdditionalGemini");
        long long count = 0;
        if (extra && Py::Int(Py::Ptr(extra), count) && count > 0) wanted = false;
    }
    SyncDebugFlag(s_geminiBase, wanted);
}

void** ConstSlot(void* code, int index) {
    void** items = nullptr;
    int count = Py::Items(Py::Ptr((char*)code + Py::Co::kConsts), &items);
    return index < count ? items + index : nullptr;
}

struct BytePatch {
    uint8_t* at;
    uint8_t original[2];
    uint8_t patched[2];
    int length;
    bool code;
};

void WriteBytes(const BytePatch& patch, bool on) {
    const uint8_t* bytes = on ? patch.patched : patch.original;
    DWORD old = 0;
    if (patch.code && !VirtualProtect(patch.at, patch.length, PAGE_EXECUTE_READWRITE, &old)) return;
    Py::Write(patch.at, bytes, patch.length);
    if (patch.code) {
        VirtualProtect(patch.at, patch.length, old, &old);
        FlushInstructionCache(GetCurrentProcess(), patch.at, patch.length);
    }
}

// ---------------------------------------------------------------------------------------------
// Scaled numbers. A group of value slots whose numbers are multiplied by a menu slider, always from
// the originals, and put back when the slider returns to 1.

struct Factor {
    void** slot;
    void* original;
    double value;
    bool integer;
};
struct ScaleGroup {
    std::vector<Factor> factors;
    Retry retry;
    Settled settled;
    int applied = 100;
};

void AddFactor(std::vector<Factor>& factors, void** slot, bool positiveOnly) {
    for (const Factor& known : factors) {
        if (known.slot == slot) return;
    }
    void* object = Py::Ptr(slot);
    long long whole;
    double real;
    if (Py::Int(object, whole)) {
        if (!positiveOnly || whole > 0) factors.push_back({ slot, object, (double)whole, true });
    } else if (Py::Real(object, real)) {
        if (!positiveOnly || real > 0) factors.push_back({ slot, object, real, false });
    }
}

void WriteScale(ScaleGroup& group, int percent) {
    for (const Factor& factor : group.factors) {
        double scaled = factor.value * percent / 100.0;
        long long whole = (long long)scaled;
        // A positive whole number never scales down to zero: zero health or a zero factor is a
        // different thing from a small one.
        if (factor.integer && factor.value > 0 && whole < 1) whole = 1;
        void* value = percent == 100 ? factor.original : factor.integer ? Py::Long(whole) : Py::Real(scaled);
        if (value) Py::Put(factor.slot, value);
    }
    group.applied = percent;
}

void SyncScale(ScaleGroup& group, Feature feature, float multiplier, void (*find)(std::vector<Factor>&), const char* missing) {
    int wanted = (int)(multiplier * 100.0f + 0.5f);
    if (wanted == 100 && group.applied == 100) {
        Note(feature, "off");
        return;
    }
    if (group.factors.empty() && group.retry.Due()) find(group.factors);
    if (group.factors.empty()) {
        Note(feature, "waiting: %s", missing);
        return;
    }
    if (wanted != group.applied) {
        if (!group.settled.Ready({ wanted })) {
            Note(feature, "changed, applying shortly");
            return;
        }
        WriteScale(group, wanted);
    }
    if (wanted == 100) Note(feature, "off");
    else Note(feature, "applied: x%.2f on %d values", wanted / 100.0, (int)group.factors.size());
}

// Element factors. g_ElementFactor is {damage type: {health type: factor}}, the table the damage
// formula multiplies by when an element meets shield, armor or flesh.
ScaleGroup s_elementScale;

void FindElementFactors(std::vector<Factor>& out) {
    std::vector<void**> slots;
    Py::NamedSlots("g_ElementFactor", slots);
    std::vector<Py::Entry> types, factors;
    for (void** slot : slots) {
        if (!Py::Entries(Py::Ptr(slot), types, 64)) continue;
        for (const Py::Entry& type : types) {
            if (!Py::Entries(type.value, factors, 64)) continue;
            for (const Py::Entry& factor : factors) AddFactor(out, factor.slot, false);
        }
    }
}

// Monster health. Monsters carry no numbers of their own: each CMonsterData<id> class holds
// m_BaseAttrInfo = {reincarnation round: {stat: number or formula}}, read when a monster is built. A
// plain number is scaled in its dict slot. The common health formula is `A * (grade - 1) + B`, a lambda
// whose two integers live in co_consts; any other formula is left alone, since a formula scaled in part
// is worse than one not scaled at all. A change reaches the next monster created.
ScaleGroup s_monsterScale;

bool IsKnownOpcode(uint8_t opcode) {
    static const uint8_t kKnown[] = { 2, 15, 19, 23, 29, 32, 41, 43, 44, 45, 51, 82, 84, 89, 94, 98, 100, 103, 111, 118,
        124, 125, 127, 135, 149, 150, 151, 166, 170, 183, 184, 185, 195, 197, 208, 210, 221, 240, 242, 245, 249, 250, 253 };
    for (uint8_t known : kKnown) {
        if (known == opcode) return true;
    }
    return false;
}

// LOAD_CONST A, LOAD_GLOBAL, LOAD_FAST, call, LOAD_CONST 1, SUBTRACT, MULTIPLY, LOAD_CONST B, ADD, RETURN.
void AddCurveConsts(std::vector<Factor>& out, void* function) {
    static const uint8_t kCurve[] = { 124, 111, 127, 0, 124, 94, 43, 124, 32, 19 };
    constexpr int kOps = _countof(kCurve);
    constexpr int kCallAt = 3, kFirstAt = 0, kSecondAt = 7;
    void* code = Py::Ptr((char*)function + 16);
    if (Py::TypeOf(code) != Py::ty.code) return;
    void* bytes = Py::Ptr((char*)code + Py::Co::kCode);
    uint8_t body[kOps * 2 + 1];
    if (Py::Get<long long>((char*)bytes + 16) != sizeof(body)) return;
    if (!Py::Copy((char*)bytes + Py::Co::kBytesData, body, sizeof(body)) || body[kOps] != Py::Co::kSeparator) return;
    for (int i = 0; i < kOps; i++) {
        if (i == kCallAt ? IsKnownOpcode(body[i]) : body[i] != kCurve[i]) return;
    }
    void** first = ConstSlot(code, body[kOps + 1 + kFirstAt]);
    void** second = ConstSlot(code, body[kOps + 1 + kSecondAt]);
    long long a, b;
    if (!first || !second || !Py::Int(Py::Ptr(first), a) || !Py::Int(Py::Ptr(second), b) || a <= 1 || b <= 1) return;
    AddFactor(out, first, true);
    AddFactor(out, second, true);
}

void FindMonsterStats(std::vector<Factor>& out) {
    static const char* const kStats[] = { "HPMax", "ArmorMax", "ShieldMax" };
    std::vector<void*> classes;
    Py::Instances(&Py::ty.type, 1, classes);
    std::vector<Py::Entry> rounds;
    for (void* cls : classes) {
        char name[48];
        if (!Py::TypeName(cls, name, sizeof(name)) || strncmp(name, "CMonsterData", 12) || !name[12]) continue;
        bool digits = true;
        for (const char* c = name + 12; *c; c++) digits = digits && *c >= '0' && *c <= '9';
        void** info = digits ? Py::Find(Py::ClassDict(cls), "m_BaseAttrInfo") : nullptr;
        if (!info || !Py::Entries(Py::Ptr(info), rounds, 16)) continue;
        for (const Py::Entry& round : rounds) {
            for (const char* stat : kStats) {
                void** slot = Py::Find(round.value, stat);
                if (!slot) continue;
                void* value = Py::Ptr(slot);
                if (Py::TypeOf(value) == Py::ty.integer) AddFactor(out, slot, true);
                else AddCurveConsts(out, value);
            }
        }
    }
}

void SyncElements() {
    SyncScale(s_elementScale, Elements, g_ElementMultiplier, FindElementFactors, "element table not found");
}

void SyncMonsters() {
    SyncScale(s_monsterScale, Monsters, g_MonsterHealthMultiplier, FindMonsterStats, "monster data not loaded (start a run)");
}

// ---------------------------------------------------------------------------------------------
// Blessing rerolls. NpcSetRefreshLayer zeroes the reroll count on every layer but the first, and two
// lambdas price a reroll; all three are integers in co_consts.

struct CodeConst {
    const char* file;
    const char* name;
    int line;
    int index;
    IntSwap swap;
};
CodeConst s_rerollConsts[] = {
    { "npcaction", "NpcSetRefreshLayer", 0, 2, { 0, kRerollTimes } },
    { "npcconfig", "<lambda>", 80, 1, { 60, 0 } },
    { "npcconfig", "<lambda>", 100, 1, { 10, 0 } },
};
Retry s_rerollTriedAt;
unsigned s_rerollFixedRun = ~0u;

// A blessing NPC that already stands in the level read its reroll count before the constants changed.
// Only one the game gave zero rerolls is touched. The cached price is marked stale the way the game
// marks it itself, with a times value of -1.
void FixLiveBlessings() {
    std::vector<void*> classes, objects;
    Py::FindClasses("CBenedictionNPC", classes);
    if (classes.empty()) return;
    Py::Instances(classes.data(), (int)classes.size(), objects);
    for (void* npc : objects) {
        void** times = Py::Attr(npc, "m_MaxRefreshTimes");
        void** cost = Py::Attr(npc, "m_RefreshCost");
        long long current;
        if (!times || !cost || !Py::Int(Py::Ptr(times), current) || current != 0) continue;
        Py::Put(times, Py::Long(kRerollTimes));
        Py::Put(cost, Py::Long(0));
        std::vector<Py::Entry> cached;
        if (!Py::Entries(Py::AttrValue(npc, "m_HeroRefreshCostInfo"), cached, 64)) continue;
        for (const Py::Entry& entry : cached) {
            void** items = nullptr;
            if (Py::TypeOf(entry.value) == Py::ty.tuple && Py::Items(entry.value, &items) > 0) Py::Put(items, Py::Long(-1));
        }
    }
}

void SyncReroll() {
    bool on = g_FreeReroll;
    bool found = true;
    bool applied = false;
    for (CodeConst& c : s_rerollConsts) {
        found = found && !c.swap.slots.empty();
        applied = applied || c.swap.applied;
    }
    if (!on && !applied) {
        Note(Reroll, "off");
        return;
    }
    if (!found && s_rerollTriedAt.Due()) {
        for (void* code : Py::CodeObjects()) {
            for (CodeConst& c : s_rerollConsts) {
                if (!Py::CodeIs(code, c.name, c.file, c.line)) continue;
                if (void** slot = ConstSlot(code, c.index)) c.swap.Adopt(slot);
            }
        }
        found = true;
        for (CodeConst& c : s_rerollConsts) found = found && !c.swap.slots.empty();
    }
    if (!found) {
        Note(Reroll, "waiting: reroll code not found (game update?)");
        return;
    }
    for (CodeConst& c : s_rerollConsts) c.swap.Apply(on);
    if (on && s_hero && s_rerollFixedRun != s_runSerial) {
        s_rerollFixedRun = s_runSerial;
        FixLiveBlessings();
    }
    Note(Reroll, on ? "applied: rerolls on every layer, free" : "off");
}

// ---------------------------------------------------------------------------------------------
// Enhanced scrolls at merchants. npcaction.NpcGoodsRelic stocks a scroll at the level it is given,
// defaulting to 1 through a constant used nowhere else in the function; at 2 the merchant picks only
// among scrolls that have an enhanced form (GetChooseRelicSet filters by level) and sells that form.
// Scrolls from chests and rewards are raised in godmode.cpp where the scroll object is built.

CodeConst s_shopRelicLevel = { "npcaction", "NpcGoodsRelic", 0, 1, { 1, 2 } };
Retry s_shopRelicTriedAt;
// The merchants pass the level in (1), so the default alone changes nothing. The function opens with
//   if not iLevel: iLevel = <const 1>
// compiled as LOAD_FAST iLevel, POP_JUMP_IF_TRUE, LOAD_CONST 1, STORE_FAST iLevel. Turning the first
// instruction into LOAD_CONST 0 (None) makes the assignment unconditional, and the constant is 2.
std::vector<BytePatch> s_shopRelicBytes;
constexpr uint8_t kOpLoadFast = 127, kOpLoadConst = 124, kOpStoreFast = 250, kOpJumpIfTrue = 240;

void FindShopRelicCheck(void* code) {
    void* bytes = Py::Ptr((char*)code + Py::Co::kCode);
    auto size = Py::Get<long long>((char*)bytes + 16);
    if (size <= 0 || size >= 65536) return;
    std::vector<uint8_t> body((size_t)size);
    if (!Py::Copy((char*)bytes + Py::Co::kBytesData, body.data(), body.size())) return;
    auto separator = std::find(body.begin(), body.end(), Py::Co::kSeparator);
    if (separator == body.end()) return;
    int opCount = (int)(separator - body.begin());
    std::vector<int> argumentAt(opCount);
    int offset = 0;
    for (int i = 0; i < opCount; i++) {
        argumentAt[i] = offset;
        offset += Py::Co::IsWide(body[i]) ? 2 : 1;
    }
    if (offset > (int)body.size() - opCount - 1) return;
    const uint8_t* arguments = body.data() + opCount + 1;
    uint8_t* base = (uint8_t*)bytes + Py::Co::kBytesData;
    for (int i = 0; i + 3 < opCount; i++) {
        if (body[i + 1] != kOpJumpIfTrue || body[i + 2] != kOpLoadConst || body[i + 3] != kOpStoreFast) continue;
        if (arguments[argumentAt[i + 2]] != s_shopRelicLevel.index) continue;
        uint8_t variable = arguments[argumentAt[i + 3]];
        bool stock = body[i] == kOpLoadFast && arguments[argumentAt[i]] == variable;
        bool ours = body[i] == kOpLoadConst && arguments[argumentAt[i]] == 0;
        if (!stock && !ours) continue;
        s_shopRelicBytes.push_back({ base + i, { kOpLoadFast }, { kOpLoadConst }, 1, false });
        s_shopRelicBytes.push_back({ base + opCount + 1 + argumentAt[i], { variable }, { 0 }, 1, false });
        return;
    }
}

// Every other granted scroll (stage rewards, effects that hand out scrolls, events, merchant
// purchases) goes through cl_reward.RewardRelic, which takes the level as
//   iLevel = dRelic["level"] if "level" in dRelic else <const 1>
// and most callers put level 1 in. Turning the test `"level" in dRelic` into `"level" is dRelic`
// (COMPARE_OP argument 6 -> 8) makes it always false, and the constant becomes 2. A scroll without
// an enhanced form is safe: CPerform.__init__ puts a level above m_MaxLevel back to m_MaxLevel.
CodeConst s_rewardRelicLevel = { "cl_reward", "RewardRelic", 0, 4, { 1, 2 } };
constexpr uint8_t kCompareIn = 6, kCompareIs = 8;

void FindRewardRelicCheck(void* code) {
    void* bytes = Py::Ptr((char*)code + Py::Co::kCode);
    auto size = Py::Get<long long>((char*)bytes + 16);
    if (size <= 0 || size >= 65536) return;
    std::vector<uint8_t> body((size_t)size);
    if (!Py::Copy((char*)bytes + Py::Co::kBytesData, body.data(), body.size())) return;
    auto separator = std::find(body.begin(), body.end(), Py::Co::kSeparator);
    if (separator == body.end()) return;
    int opCount = (int)(separator - body.begin());
    std::vector<int> argumentAt(opCount);
    int offset = 0;
    for (int i = 0; i < opCount; i++) {
        argumentAt[i] = offset;
        offset += Py::Co::IsWide(body[i]) ? 2 : 1;
    }
    if (offset > (int)body.size() - opCount - 1) return;
    const uint8_t* arguments = body.data() + opCount + 1;
    void** consts = nullptr;
    int constCount = Py::Items(Py::Ptr((char*)code + Py::Co::kConsts), &consts);
    // LOAD_CONST "level", LOAD_FAST dRelic, COMPARE_OP in, POP_JUMP_IF_FALSE
    for (int i = 0; i + 3 < opCount; i++) {
        if (body[i] != kOpLoadConst || body[i + 1] != kOpLoadFast || body[i + 2] != Py::Co::kCompare || body[i + 3] != Py::Co::kJumpIfFalse) continue;
        int index = arguments[argumentAt[i]];
        if (index >= constCount || !Py::StrIs(Py::Ptr(consts + index), "level")) continue;
        uint8_t current = arguments[argumentAt[i + 2]];
        if (current != kCompareIn && current != kCompareIs) continue;
        uint8_t* at = (uint8_t*)bytes + Py::Co::kBytesData + opCount + 1 + argumentAt[i + 2];
        s_shopRelicBytes.push_back({ at, { kCompareIn }, { kCompareIs }, 1, false });
        return;
    }
}

// The one place every scroll passes through, whatever its source (pickup, reward, purchase,
// exchange, effect), is CRelicCon.AddRelic(self, iSID, sReason, iLevel, dExtInfo, iSource), which
// creates the scroll with
//   self.AddPerform(oOwner, iSID, iLevel, 0, 0, iItem=...)
// The iLevel argument of that call is replaced by a constant 2: LOAD_FAST iLevel becomes LOAD_CONST
// of the slot that held the string "gm" (used once, in `sReason != "gm"`, which only decides whether
// a duplicate is logged), and that slot is repointed to the integer 2. CPerform.__init__ puts a
// level above m_MaxLevel back, so a scroll without an enhanced form stays as it is. The duplicate
// test earlier in the function still sees the real iLevel, so owning a scroll already behaves as in
// the stock game.
std::vector<BytePatch> s_addRelicBytes;
Saved s_addRelicConst = {};
bool s_addRelicApplied = false;

void FindAddRelicCall(void* code) {
    void* bytes = Py::Ptr((char*)code + Py::Co::kCode);
    auto size = Py::Get<long long>((char*)bytes + 16);
    if (size <= 0 || size >= 65536) return;
    std::vector<uint8_t> body((size_t)size);
    if (!Py::Copy((char*)bytes + Py::Co::kBytesData, body.data(), body.size())) return;
    auto separator = std::find(body.begin(), body.end(), Py::Co::kSeparator);
    if (separator == body.end()) return;
    int opCount = (int)(separator - body.begin());
    std::vector<int> argumentAt(opCount);
    int offset = 0;
    for (int i = 0; i < opCount; i++) {
        argumentAt[i] = offset;
        offset += Py::Co::IsWide(body[i]) ? 2 : 1;
    }
    if (offset > (int)body.size() - opCount - 1) return;
    const uint8_t* arguments = body.data() + opCount + 1;
    void** names = nullptr;
    int nameCount = Py::Items(Py::Ptr((char*)code + Py::Co::kNames), &names);
    void** consts = nullptr;
    int constCount = Py::Items(Py::Ptr((char*)code + Py::Co::kConsts), &consts);
    int spare = -1, spareUses = 0;
    for (int i = 0; i < constCount && i < 256; i++) {
        if (Py::StrIs(Py::Ptr(consts + i), "gm")) spare = i;
    }
    if (spare < 0) return;
    for (int i = 0; i < opCount; i++) spareUses += body[i] == kOpLoadConst && arguments[argumentAt[i]] == spare;
    if (spareUses != 1) return;
    // iLevel is the fourth parameter: local 3.
    constexpr uint8_t kLevelLocal = 3;
    for (int i = 0; i + 3 < opCount; i++) {
        if (body[i] != Py::Co::kLoadAttr) continue;
        int index = arguments[argumentAt[i]];
        if (index >= nameCount || !Py::StrIs(Py::Ptr(names + index), "AddPerform")) continue;
        if (body[i + 1] != kOpLoadFast || body[i + 2] != kOpLoadFast || body[i + 3] != kOpLoadFast) return;
        if (arguments[argumentAt[i + 3]] != kLevelLocal) return;
        uint8_t* base = (uint8_t*)bytes + Py::Co::kBytesData;
        s_addRelicBytes.push_back({ base + i + 3, { kOpLoadFast }, { kOpLoadConst }, 1, false });
        s_addRelicBytes.push_back({ base + opCount + 1 + argumentAt[i + 3], { kLevelLocal }, { (uint8_t)spare }, 1, false });
        s_addRelicConst = { consts + spare, Py::Ptr(consts + spare) };
        return;
    }
}

void SyncAddRelic(bool on) {
    if (on == s_addRelicApplied) return;
    if (s_addRelicBytes.empty()) return;
    if (on) {
        void* two = Py::Long(2);
        if (!two) return;
        // The constant first, then the instruction: in between the old instruction still reads iLevel.
        Py::Put(s_addRelicConst.slot, two);
        WriteBytes(s_addRelicBytes[1], true);
        WriteBytes(s_addRelicBytes[0], true);
    } else {
        WriteBytes(s_addRelicBytes[0], false);
        WriteBytes(s_addRelicBytes[1], false);
        Py::Put(s_addRelicConst.slot, s_addRelicConst.original);
    }
    s_addRelicApplied = on;
}

void SyncShopRelics() {
    bool on = g_UpgradeRelics;
    IntSwap& shop = s_shopRelicLevel.swap;
    IntSwap& reward = s_rewardRelicLevel.swap;
    static bool bytesApplied = false;
    static bool shopBytes = false, rewardBytes = false;
    static size_t bytesWritten = 0;
    if (!on && !shop.applied && !reward.applied && !bytesApplied && !s_addRelicApplied) {
        Note(ShopRelics, "off");
        return;
    }
    bool found = !shop.slots.empty() && !reward.slots.empty() && shopBytes && rewardBytes && !s_addRelicBytes.empty();
    if (!found && s_shopRelicTriedAt.Due()) {
        for (void* code : Py::CodeObjects()) {
            if (Py::CodeIs(code, s_shopRelicLevel.name, s_shopRelicLevel.file, s_shopRelicLevel.line)) {
                if (void** slot = ConstSlot(code, s_shopRelicLevel.index)) shop.Adopt(slot);
                if (!shopBytes) {
                    size_t before = s_shopRelicBytes.size();
                    FindShopRelicCheck(code);
                    shopBytes = s_shopRelicBytes.size() > before;
                }
            } else if (s_addRelicBytes.empty() && Py::CodeIs(code, "AddRelic", "reliccon", 0)) {
                FindAddRelicCall(code);
            } else if (Py::CodeIs(code, s_rewardRelicLevel.name, s_rewardRelicLevel.file, s_rewardRelicLevel.line)) {
                if (void** slot = ConstSlot(code, s_rewardRelicLevel.index)) reward.Adopt(slot);
                if (!rewardBytes) {
                    size_t before = s_shopRelicBytes.size();
                    FindRewardRelicCheck(code);
                    rewardBytes = s_shopRelicBytes.size() > before;
                }
            }
        }
        found = !shop.slots.empty() && !reward.slots.empty() && shopBytes && rewardBytes && !s_addRelicBytes.empty();
    }
    // Whatever was found is applied; a part still missing keeps the search going.
    shop.Apply(on && shopBytes);
    reward.Apply(on && rewardBytes);
    if (on != bytesApplied || (on && bytesWritten != s_shopRelicBytes.size())) {
        for (const BytePatch& patch : s_shopRelicBytes) WriteBytes(patch, on);
        bytesApplied = on;
        bytesWritten = s_shopRelicBytes.size();
    }
    SyncAddRelic(on);
    if (!on) Note(ShopRelics, "off");
    else if (found) Note(ShopRelics, "applied: every scroll is created enhanced (host or solo)");
    else Note(ShopRelics, "partly applied: all scrolls %s, merchant %s, rewards %s", s_addRelicApplied ? "yes" : "not found",
        shopBytes && !shop.slots.empty() ? "yes" : "not found", rewardBytes && !reward.slots.empty() ? "yes" : "not found");
}

// ---------------------------------------------------------------------------------------------
// Take all. The game already has "choose all" for scroll choices and for the Ascension goblet; a
// few scrolls and talents hand out charges for it. Both read the charges with a default of 0:
//   CCtrlHero.GetRelicChooseAllCnt:   self.QuerySavedData("RelicChooseAllCnt", 0)
//   CGoldenCupNpc.GetChooseAllInfo:   max  = oHero.Query("TalentChooseAll", 0)
//                                     used = oHero.QuerySavedData("save.UseTalentChooseAll", 0)
//                                     left = max - used if max > used else 0
// With the constant 0 at 99, a hero without charges reads 99 scroll charges, and the goblet gets
// max = 99, used = 99, so the else branch returns the same constant: 99 left. Using one stores a
// real count, after which the subtraction applies.
// Event boxes have their own switch: with oHero.Query("NpcInteractChooseNoLimit", 0) set, choosing
// an option does not move the box to its next stage while another option is still unchosen, so
// every option can be taken, each once (CEventNPC.RefreshStage and ChooseOptionEnd). Both read it
// with LOAD_CONST "NpcInteractChooseNoLimit", LOAD_CONST 0; the second instruction is pointed at the
// function's constant 1 instead. RefreshStage uses the same 0 for another default right after, which
// is why the instruction is redirected rather than the constant changed.
std::vector<BytePatch> s_noLimitBytes;
int s_noLimitFound = 0;

bool RedirectQueryDefault(void* code, const char* key) {
    void* bytes = Py::Ptr((char*)code + Py::Co::kCode);
    auto size = Py::Get<long long>((char*)bytes + 16);
    if (size <= 0 || size >= 65536) return false;
    std::vector<uint8_t> body((size_t)size);
    if (!Py::Copy((char*)bytes + Py::Co::kBytesData, body.data(), body.size())) return false;
    auto separator = std::find(body.begin(), body.end(), Py::Co::kSeparator);
    if (separator == body.end()) return false;
    int opCount = (int)(separator - body.begin());
    std::vector<int> argumentAt(opCount);
    int offset = 0;
    for (int i = 0; i < opCount; i++) {
        argumentAt[i] = offset;
        offset += Py::Co::IsWide(body[i]) ? 2 : 1;
    }
    if (offset > (int)body.size() - opCount - 1) return false;
    const uint8_t* arguments = body.data() + opCount + 1;
    void** consts = nullptr;
    int constCount = Py::Items(Py::Ptr((char*)code + Py::Co::kConsts), &consts);
    int zero = -1, one = -1;
    for (int i = 0; i < constCount && i < 256; i++) {
        long long value;
        void* object = Py::Ptr(consts + i);
        if (Py::TypeOf(object) != Py::ty.integer || !Py::Int(object, value)) continue;
        if (value == 0 && zero < 0) zero = i;
        if (value == 1 && one < 0) one = i;
    }
    if (zero < 0 || one < 0) return false;
    for (int i = 0; i + 1 < opCount; i++) {
        if (body[i] != kOpLoadConst || body[i + 1] != kOpLoadConst) continue;
        int index = arguments[argumentAt[i]];
        if (index >= constCount || !Py::StrIs(Py::Ptr(consts + index), key)) continue;
        uint8_t current = arguments[argumentAt[i + 1]];
        if (current != zero && current != one) continue;
        uint8_t* at = (uint8_t*)bytes + Py::Co::kBytesData + opCount + 1 + argumentAt[i + 1];
        s_noLimitBytes.push_back({ at, { (uint8_t)zero }, { (uint8_t)one }, 1, false });
        return true;
    }
    return false;
}

constexpr long long kChooseAllCharges = 99;
CodeConst s_chooseAllConsts[] = {
    { "cl_hero", "GetRelicChooseAllCnt", 0, 2, { 0, kChooseAllCharges } },
    { "goldencupnpc", "GetChooseAllInfo", 0, 1, { 0, kChooseAllCharges } },
};
Retry s_chooseAllTriedAt;

// The goblet only offers take-all when its class attribute m_EnableChooseAll is true. The ordinary
// goblet class has it true and a subclass (the limited goblet) false; the false ones are pointed at
// the same True object. A class attribute is cached per type, so the goblet classes are invalidated.
std::vector<Saved> s_enableSlots;
bool s_enableApplied = false;
Retry s_enableTriedAt;

void SyncGobletSwitch(bool on) {
    if (on == s_enableApplied && !(on && s_enableSlots.empty())) return;
    if (on && s_enableSlots.empty()) {
        if (!s_enableTriedAt.Due()) return;
        std::vector<void**> slots;
        Py::NamedSlots("m_EnableChooseAll", slots);
        void* truth = nullptr;
        std::vector<void**> off;
        for (void** slot : slots) {
            void* value = Py::Ptr(slot);
            char name[16];
            if (!value || !Py::TypeName(Py::TypeOf(value), name, sizeof(name)) || strcmp(name, "bool")) continue;
            // bool is an int: True has one digit, False none.
            if (Py::Get<long long>((char*)value + 16)) truth = value;
            else off.push_back(slot);
        }
        if (!truth) return;
        for (void** slot : off) s_enableSlots.push_back({ slot, Py::Ptr(slot) });
        if (s_enableSlots.empty()) {
            s_enableApplied = true;   // nothing is switched off
            return;
        }
        for (const Saved& saved : s_enableSlots) Py::Put(saved.slot, truth);
        s_enableApplied = true;
    } else if (!on) {
        for (const Saved& saved : s_enableSlots) Py::Put(saved.slot, saved.original);
        s_enableSlots.clear();
        s_enableApplied = false;
    }
    std::vector<void*> classes;
    Py::FindClasses("CGoldenCupNpc", classes);
    for (void* cls : classes) Py::InvalidateType(cls);
}

void SyncChooseAll() {
    bool on = g_ChooseAll;
    bool found = true, applied = false;
    for (CodeConst& c : s_chooseAllConsts) {
        found = found && !c.swap.slots.empty();
        applied = applied || c.swap.applied;
    }
    static bool bytesApplied = false;
    static size_t bytesWritten = 0;
    if (!on && !applied && !bytesApplied && !s_enableApplied) {
        Note(ChooseAll, "off");
        return;
    }
    found = found && s_noLimitFound == 3;
    if (!found && s_chooseAllTriedAt.Due()) {
        for (void* code : Py::CodeObjects()) {
            for (CodeConst& c : s_chooseAllConsts) {
                if (!Py::CodeIs(code, c.name, c.file, c.line)) continue;
                if (void** slot = ConstSlot(code, c.index)) c.swap.Adopt(slot);
            }
            // "eventnpc.pyc" keeps eventnpcaction.pyc out; the base class's two functions are the
            // ones that read the switch (a subclass overrides both and calls up).
            bool stage = Py::CodeIs(code, "RefreshStage", "eventnpc.pyc", 0);
            bool end = !stage && Py::CodeIs(code, "ChooseOptionEnd", "eventnpc.pyc", 0);
            if ((stage && !(s_noLimitFound & 1)) || (end && !(s_noLimitFound & 2))) {
                if (RedirectQueryDefault(code, "NpcInteractChooseNoLimit")) s_noLimitFound |= stage ? 1 : 2;
            }
        }
    }
    int ready = 0;
    for (CodeConst& c : s_chooseAllConsts) {
        if (c.swap.slots.empty()) continue;
        c.swap.Apply(on);
        ready++;
    }
    SyncGobletSwitch(on);
    // The two event box edits only make sense together.
    bool boxes = s_noLimitFound == 3;
    if (boxes && (on != bytesApplied || (on && bytesWritten != s_noLimitBytes.size()))) {
        for (const BytePatch& patch : s_noLimitBytes) WriteBytes(patch, on);
        bytesApplied = on;
        bytesWritten = s_noLimitBytes.size();
    }
    if (!on) Note(ChooseAll, "off");
    else if (ready == 2 && boxes) Note(ChooseAll, "applied: scrolls, goblet and event boxes (host or solo)");
    else Note(ChooseAll, "partly applied: scrolls and goblet %d of 2, event boxes %s", ready, boxes ? "yes" : "not found");
}

// ---------------------------------------------------------------------------------------------
// Faster stages. Two sets of one-instruction edits, each turning a value the function loads into a
// constant already in its co_consts:
//
// Ignore invincibility. A warrior is immune while its "SpecialKey" bit attribute has
// FIGHT_KEY_IGNOREDAMAGE (CWarrior.CheckIgnoreDam, used by ReceiveDamage) or FIGHT3_KEY_IGNOREATT
// (CWarrior.IsIgnoreAtt, used by ReceiveAttack). Both test `QueryBitAttr("SpecialKey") & MASK` with
// the mask as a module global; loading the constant 0 instead makes the test false for everyone.
// That includes the hero: the invincibility bit set by Godmode stops counting, and Godmode is then
// carried by its guard on the stored HP alone.
//
// No spawn delay. A group of monsters is started by StartSpawn, which waits iDelay seconds when it
// is not zero, and its monsters are created by DelayCreateMonsters after each monster's
// m_CreateDelayFrame. Loading None in place of the delay makes both take their immediate branch.
// The groups still follow the stage's own triggers (the previous group dying, entering an area).
struct LoadEdit {
    const char* file;
    const char* function;
    uint8_t load;         // kOpLoadFast or kOpLoadGlobal
    const char* name;     // the local or global that is loaded
    uint8_t next;         // the instruction that follows it
    bool zero;            // replace with the constant 0, otherwise with None
};
constexpr uint8_t kOpLoadGlobal = 111, kOpBinaryAnd = 82;
constexpr int kCoVarNames = 64;

struct EditGroup {
    Feature feature;
    const LoadEdit* edits;
    int count;
    std::vector<BytePatch> bytes;
    unsigned found = 0;
    bool applied = false;
    Retry triedAt;
};
const LoadEdit kImmunityEdits[] = {
    { "cl_warrior", "CheckIgnoreDam", kOpLoadGlobal, "FIGHT_KEY_IGNOREDAMAGE", kOpBinaryAnd, true },
    { "cl_warrior", "IsIgnoreAtt", kOpLoadGlobal, "FIGHT3_KEY_IGNOREATT", kOpBinaryAnd, true },
};
const LoadEdit kSpawnEdits[] = {
    { "linenewmonsterctrl", "StartSpawn", kOpLoadFast, "iDelay", kOpJumpIfTrue, false },
    { "linenewmonsterctrl", "DelayCreateMonsters", kOpLoadFast, "iDelayFrame", Py::Co::kJumpIfFalse, false },
    { "linemonsterctrl", "StartSpawn", kOpLoadFast, "iDelay", kOpJumpIfTrue, false },
    { "linemonsterctrl", "DelayCreateMonsters", kOpLoadFast, "iDelayFrame", Py::Co::kJumpIfFalse, false },
};
EditGroup s_immunityEdits = { Immunity, kImmunityEdits, 2 };
EditGroup s_spawnEdits = { SpawnDelay, kSpawnEdits, 4 };

bool FindLoadEdit(void* code, const LoadEdit& edit, std::vector<BytePatch>& out) {
    void* bytes = Py::Ptr((char*)code + Py::Co::kCode);
    auto size = Py::Get<long long>((char*)bytes + 16);
    if (size <= 0 || size >= 65536) return false;
    std::vector<uint8_t> body((size_t)size);
    if (!Py::Copy((char*)bytes + Py::Co::kBytesData, body.data(), body.size())) return false;
    auto separator = std::find(body.begin(), body.end(), Py::Co::kSeparator);
    if (separator == body.end()) return false;
    int opCount = (int)(separator - body.begin());
    std::vector<int> argumentAt(opCount);
    int offset = 0;
    for (int i = 0; i < opCount; i++) {
        argumentAt[i] = offset;
        offset += Py::Co::IsWide(body[i]) ? 2 : 1;
    }
    if (offset > (int)body.size() - opCount - 1) return false;
    const uint8_t* arguments = body.data() + opCount + 1;
    void** names = nullptr;
    int nameCount = Py::Items(Py::Ptr((char*)code + (edit.load == kOpLoadFast ? kCoVarNames : Py::Co::kNames)), &names);
    void** consts = nullptr;
    int constCount = Py::Items(Py::Ptr((char*)code + Py::Co::kConsts), &consts);
    int target = -1;
    for (int i = 0; i < constCount && i < 256 && target < 0; i++) {
        void* object = Py::Ptr(consts + i);
        long long value;
        char type[16];
        if (edit.zero) {
            if (Py::TypeOf(object) == Py::ty.integer && Py::Int(object, value) && value == 0) target = i;
        } else if (Py::TypeName(Py::TypeOf(object), type, sizeof(type)) && !strcmp(type, "NoneType")) {
            target = i;
        }
    }
    if (target < 0) return false;
    uint8_t* base = (uint8_t*)bytes + Py::Co::kBytesData;
    for (int i = 0; i + 1 < opCount; i++) {
        if (body[i + 1] != edit.next) continue;
        uint8_t argument = arguments[argumentAt[i]];
        bool stock = body[i] == edit.load && argument < nameCount && Py::StrIs(Py::Ptr(names + argument), edit.name);
        if (!stock) continue;
        out.push_back({ base + i, { edit.load }, { kOpLoadConst }, 1, false });
        out.push_back({ base + opCount + 1 + argumentAt[i], { argument }, { (uint8_t)target }, 1, false });
        return true;
    }
    return false;
}

void SyncEditGroup(EditGroup& group, bool on, int required, const char* appliedText) {
    if (!on && !group.applied) {
        Note(group.feature, "off");
        return;
    }
    unsigned all = (1u << group.count) - 1;
    if (on && group.found != all && group.triedAt.Due()) {
        for (void* code : Py::CodeObjects()) {
            for (int i = 0; i < group.count; i++) {
                if (group.found & (1u << i)) continue;
                const LoadEdit& edit = group.edits[i];
                if (!Py::CodeIs(code, edit.function, edit.file, 0)) continue;
                if (FindLoadEdit(code, edit, group.bytes)) group.found |= 1u << i;
            }
        }
    }
    int have = 0;
    for (int i = 0; i < group.count; i++) have += (group.found >> i) & 1;
    if (on && have < required) {
        Note(group.feature, "waiting: %d of %d found (start a run)", have, group.count);
        return;
    }
    static size_t written[FeatureCount] = {};
    if (on != group.applied || (on && written[group.feature] != group.bytes.size())) {
        // Argument first when switching on, opcode first when switching off, so the instruction in
        // between is always one of the two valid forms.
        for (size_t i = 0; i + 1 < group.bytes.size(); i += 2) {
            WriteBytes(group.bytes[on ? i + 1 : i], on);
            WriteBytes(group.bytes[on ? i : i + 1], on);
        }
        group.applied = on;
        written[group.feature] = group.bytes.size();
    }
    Note(group.feature, on ? appliedText : "off");
}

// ---------------------------------------------------------------------------------------------
// Pierce cost. A bullet's hit list (see features/hitreport.cpp) is read until its pierce count is
// spent; CBaseCartoon.GetVictimPierceCost (cl_perform\\cartoon\\mobject) charges 1 per victim that is
// not a plain obstacle. With the constant 1 repointed to 0 a list is read to its end, so Area Hit
// reaches every monster it reported. Bullets that charge a literal 1 themselves (crt_rangespread)
// keep the pierce count of their weapon. Check with  fn.py <dir> "cartoon\\mobject" "^GetVictimPierceCost$".

CodeConst s_pierceCost = { "cartoon\\mobject", "GetVictimPierceCost", 0, 2, { 1, 0 } };
Retry s_pierceTriedAt;

void SyncPierce() {
    bool on = g_AreaHitRadius > 0.0f;
    if (!on && !s_pierceCost.swap.applied) {
        Note(Pierce, "off");
        return;
    }
    if (s_pierceCost.swap.slots.empty() && s_pierceTriedAt.Due()) {
        for (void* code : Py::CodeObjects()) {
            if (!Py::CodeIs(code, s_pierceCost.name, s_pierceCost.file, s_pierceCost.line)) continue;
            if (void** slot = ConstSlot(code, s_pierceCost.index)) s_pierceCost.swap.Adopt(slot);
        }
    }
    if (s_pierceCost.swap.slots.empty()) {
        Note(Pierce, "waiting: pierce limit stays (guest, or not in a run yet)");
        return;
    }
    s_pierceCost.swap.Apply(on);
    Note(Pierce, on ? "applied: no pierce limit (host or solo)" : "off");
}

void SyncStageSpeed() {
    SyncEditGroup(s_immunityEdits, g_IgnoreInvincible, 2, "applied: nothing is immune to damage (host or solo)");
    // The older controller is not loaded in every mode, so one pair is enough.
    SyncEditGroup(s_spawnEdits, g_NoSpawnDelay, 2, "applied: monster groups appear without delay (host or solo)");
}

// ---------------------------------------------------------------------------------------------
// Invincibility bit. CWarrior.ReceiveDamage returns before any damage is computed when the
// SpecialKey bit attribute has FIGHT_KEY_IGNOREDAMAGE set. The game recomputes the value as buffs
// come and go, so the bit is put back every pass; the store hook in godmode.cpp stays as the net.

void** s_specialKeyValue = nullptr;
unsigned s_specialKeyRun = ~0u;
bool s_godBitSet = false;

void** SpecialKeyValue() {
    if (s_specialKeyRun == s_runSerial && s_specialKeyValue) return s_specialKeyValue;
    s_specialKeyRun = s_runSerial;
    s_specialKeyValue = nullptr;
    void** key = Py::Find(Py::AttrValue(s_hero, "m_PrivateAttr"), "SpecialKey");
    void* attribute = key ? Py::Ptr(key) : nullptr;
    if (attribute && Py::Attr(attribute, "m_BitList")) s_specialKeyValue = Py::Attr(attribute, "m_CurVal");
    return s_specialKeyValue;
}

void SyncGodBit() {
    bool on = g_MaxDefense;
    if (!s_hero) {
        s_godBitSet = false;
        Note(GodBit, on ? "waiting for a run" : "off");
        return;
    }
    if (!on && !s_godBitSet) {
        Note(GodBit, "off");
        return;
    }
    void** slot = SpecialKeyValue();
    long long value;
    if (!slot || !Py::Int(Py::Ptr(slot), value)) {
        Note(GodBit, "invincibility bit not found, HP guard only");
        return;
    }
    if (on && !(value & kIgnoreDamageBit)) Py::Put(slot, Py::Long(value | kIgnoreDamageBit));
    if (!on && (value & kIgnoreDamageBit)) Py::Put(slot, Py::Long(value & ~kIgnoreDamageBit));
    s_godBitSet = on;
    Note(GodBit, on ? "applied" : "off");
}

// ---------------------------------------------------------------------------------------------
// Lucky Shot. CWarrior.CalLuckyHitEff turns the attacker's LuckyHit percentage into the multiplier
// LuckyHit // 100 + 1, plus one more with a chance of LuckyHit % 100, and has no upper bound of its
// own. The percentage is a weapon attribute (the hero has none; seen in game): a skill's attribute
// cache takes it from the weapon item's m_PrivateAttr["LuckyHit"] through GetValue, which returns
// m_ForceCurValue when that is not None. Forcing it to (multiplier - 1) * 100 makes every shot lucky
// at exactly that multiplier.

// The slider stops at 10; a typed value may go up to this.
constexpr int kLuckyMultiplierMax = 1000000;
int s_luckApplied = 1;
void* s_luckNone = nullptr;

// Forces one attribute object (value null puts the game's None back). Returns whether it now holds
// what was asked for.
bool ForceAttribute(void* attribute, void* value) {
    if (!attribute || !Py::Attr(attribute, "m_CurValue")) return false;
    void** force = Py::Attr(attribute, "m_ForceCurValue");
    if (!force) return false;
    void* current = Py::Ptr(force);
    // Whatever is there that is not a number is the game's None.
    if (current && Py::TypeOf(current) != Py::ty.integer && Py::TypeOf(current) != Py::ty.real) s_luckNone = current;
    void* wanted = value ? value : s_luckNone;
    if (!wanted) return false;
    if (current != wanted) Py::Put(force, wanted);
    return true;
}

// The attribute objects are reached from the hero, with no memory sweep: the hero's own attribute
// table and the table of every item in its wield container (m_WieldCon.m_ItemID = {id: item}).
int ForceLuck(void* value, int& items) {
    int forced = 0;
    items = 0;
    void** own = Py::Find(Py::AttrValue(s_hero, "m_PrivateAttr"), "LuckyHit");
    if (own && ForceAttribute(Py::Ptr(own), value)) forced++;
    std::vector<Py::Entry> held;
    if (!Py::Entries(Py::AttrValue(Py::AttrValue(s_hero, "m_WieldCon"), "m_ItemID"), held, 256)) return forced;
    for (const Py::Entry& entry : held) {
        items++;
        void** slot = Py::Find(Py::AttrValue(entry.value, "m_PrivateAttr"), "LuckyHit");
        if (slot && ForceAttribute(Py::Ptr(slot), value)) forced++;
    }
    return forced;
}

// Explosion radius. It sits in the same weapon table as "Radius" (class CExplodeRadius, limit
// [0.8, 99], 0 on a weapon that does not explode; 7 and 14 were seen on explosive ones). Forced the
// same way as Lucky Shot, to the current value times the slider and never past the game's own
// limit. Only weapons that already explode are touched.
constexpr double kRadiusLimit = 99.0;
// Critical damage is "CrazyEff" in the same table (cl_action\ac_pfative :: WeaponDamage reads it from
// the skill's attribute cache). Its unit is left alone: the value is only multiplied.
constexpr double kCritLimit = 9999999.0;

struct WeaponScale {
    const char* attribute;
    Feature feature;
    double limit;
    const char* what;
    int applied = 100;
};
WeaponScale s_radiusScale = { "Radius", Radius, kRadiusLimit, "explosive weapons" };
WeaponScale s_critScale = { "CrazyEff", Crit, kCritLimit, "weapons" };

// Forces attribute = current value * percent / 100 on every held weapon whose value is above zero;
// 100 puts the game's own value back.
int ForceWeaponScale(const WeaponScale& scale, int percent) {
    int forced = 0;
    std::vector<Py::Entry> held;
    if (!Py::Entries(Py::AttrValue(Py::AttrValue(s_hero, "m_WieldCon"), "m_ItemID"), held, 256)) return 0;
    for (const Py::Entry& entry : held) {
        void** slot = Py::Find(Py::AttrValue(entry.value, "m_PrivateAttr"), scale.attribute);
        void* attribute = slot ? Py::Ptr(slot) : nullptr;
        if (!attribute) continue;
        void* current = Py::AttrValue(attribute, "m_CurValue");
        long long whole = 0;
        double value = 0;
        if (Py::Int(current, whole)) value = (double)whole;
        else if (!Py::Real(current, value)) continue;
        if (value <= 0) continue;
        if (percent == 100) {
            if (ForceAttribute(attribute, nullptr)) forced++;
            continue;
        }
        double scaled = value * percent / 100.0;
        if (scaled > scale.limit) scaled = scale.limit;
        if (ForceAttribute(attribute, Py::Long((long long)(scaled + 0.5)))) forced++;
    }
    return forced;
}

void SyncWeaponScale(WeaponScale& scale, float multiplier, float most) {
    int percent = (int)(multiplier * 100.0f + 0.5f);
    if (percent < 100) percent = 100;
    if (percent > (int)(most * 100.0f)) percent = (int)(most * 100.0f);
    if (percent == 100 && scale.applied == 100) {
        Note(scale.feature, "off");
        return;
    }
    if (!s_hero) {
        scale.applied = 100;
        Note(scale.feature, percent > 100 ? "waiting for a run" : "off");
        return;
    }
    int forced = ForceWeaponScale(scale, percent);
    scale.applied = percent;
    if (percent == 100) Note(scale.feature, "off");
    else if (forced) Note(scale.feature, "applied: x%.1f on %d %s (host or solo)", percent / 100.0, forced, scale.what);
    else Note(scale.feature, "waiting: no held weapon has this value");
}

void SyncRadius() {
    SyncWeaponScale(s_radiusScale, g_ExplosionRadiusMultiplier, 15.0f);
    SyncWeaponScale(s_critScale, g_CritMultiplier, 100.0f);
}

void SyncLuck() {
    int multiplier = g_LuckyMultiplier < 1 ? 1 : g_LuckyMultiplier > kLuckyMultiplierMax ? kLuckyMultiplierMax : g_LuckyMultiplier;
    if (multiplier == 1 && s_luckApplied == 1) {
        Note(Luck, "off");
        return;
    }
    if (!s_hero) {
        s_luckApplied = 1;
        Note(Luck, multiplier > 1 ? "waiting for a run" : "off");
        return;
    }
    int items = 0;
    if (multiplier == 1) {
        ForceLuck(nullptr, items);
        s_luckApplied = 1;
        Note(Luck, "off");
        return;
    }
    int forced = ForceLuck(Py::Long((long long)(multiplier - 1) * 100), items);
    s_luckApplied = multiplier;
    if (forced) Note(Luck, "applied: x%d on %d attributes, %d held items (host or solo)", multiplier, forced, items);
    else Note(Luck, "waiting: no Lucky Shot attribute on the hero or its %d held items", items);
}

// ---------------------------------------------------------------------------------------------
// Scroll drops. Every scroll source is a minigame class in CWarData.m_MiniGameData. The scroll is
// picked by a per-player shuffle bag that returns the candidate with the smallest expectation
// (m_RandomExpect), so a chosen scroll gets an expectation far below every other. It must also be a
// key of the class's m_ChooseWeight table, and m_ChooseQuality is emptied so no quality is drawn
// first and filters it out.

struct RelicClass {
    void* cls;
    void** weight;
    void** quality;
};
struct ClassSlot {
    void** slot;
    void* original;
    void* cls;
    void* ours;
};
struct SavedExpect {
    void* dict;
    long long relic;
    void* original;
};
std::vector<RelicClass> s_relicClasses;
std::vector<ClassSlot> s_relicSlots;
std::vector<SavedExpect> s_relicExpect;
std::vector<int> s_relicApplied;
bool s_relicActive = false;
void* s_relicLookup = nullptr;
void* s_relicEmpty = nullptr;
Retry s_relicClassesAt;
Settled s_relicSettled;
DWORD s_relicClassesRefreshed = 0;
constexpr DWORD kRelicClassRefreshMs = 10000;
unsigned s_relicRun = ~0u;

bool IsRelicId(long long id) {
    for (const RelicName& relic : kRelicNames) {
        if (relic.id == id) return true;
    }
    return false;
}

bool Contains(const std::vector<int>& values, long long value) {
    return std::find(values.begin(), values.end(), (int)value) != values.end();
}

void FindRelicClasses() {
    s_relicClasses.clear();
    void* warData = Py::AttrValue(s_game, "m_WarData");
    void** table = warData ? Py::ClassAttr(Py::TypeOf(warData), "m_MiniGameData") : nullptr;
    std::vector<Py::Entry> games;
    if (!table || !Py::Entries(Py::Ptr(table), games)) return;

    // MG_RELIC is not assumed: it is the m_Type shared by the classes whose weight table is keyed by
    // scroll ids, and every class of that type is taken.
    struct Row {
        void* cls;
        long long type;
        bool scrollTable;
    };
    std::vector<Row> rows;
    std::vector<Py::Entry> weights;
    for (const Py::Entry& game : games) {
        Row row = { game.value, -1, false };
        void** typeSlot = Py::ClassAttr(row.cls, "m_Type");
        if (typeSlot) Py::Int(Py::Ptr(typeSlot), row.type);
        void** weight = Py::Find(Py::ClassDict(row.cls), "m_ChooseWeight");
        if (weight && Py::Entries(Py::Ptr(weight), weights) && !weights.empty()) {
            row.scrollTable = true;
            for (const Py::Entry& entry : weights) {
                long long id;
                row.scrollTable = row.scrollTable && Py::Int(entry.key, id) && IsRelicId(id);
            }
        }
        rows.push_back(row);
    }
    long long relicType = -1;
    int best = 0;
    for (const Row& row : rows) {
        if (!row.scrollTable) continue;
        int votes = 0;
        for (const Row& other : rows) votes += other.scrollTable && other.type == row.type;
        if (votes > best) {
            best = votes;
            relicType = row.type;
        }
    }
    if (!best) return;
    for (const Row& row : rows) {
        if (row.type != relicType) continue;
        void* own = Py::ClassDict(row.cls);
        s_relicClasses.push_back({ row.cls, Py::Find(own, "m_ChooseWeight"), Py::Find(own, "m_ChooseQuality") });
    }
}

void RelicRandoms(std::vector<void*>& out) {
    out.clear();
    void* manager = Py::AttrValue(s_game, "m_RandomMgr");
    std::vector<Py::Entry> randoms;
    if (!manager || !Py::Entries(Py::AttrValue(manager, "m_Random"), randoms, 512)) return;
    for (const Py::Entry& entry : randoms) {
        char key[32];
        if (!Py::Str(entry.key, key, sizeof(key)) || strncmp(key, "relic", 5) || !key[5]) continue;
        bool digits = true;
        for (const char* c = key + 5; *c; c++) digits = digits && *c >= '0' && *c <= '9';
        void* expect = digits ? Py::AttrValue(entry.value, "m_RandomExpect") : nullptr;
        if (expect) out.push_back(expect);
    }
}

// Puts the chosen scrolls first in every scroll random and every other scroll back. Bookkeeping is by
// value, not by slot: the game rebuilds m_RandomExpect as a new dict at every layer and copies our
// values across, so anything under kRelicOursBelow is ours wherever it sits.
int SyncRelicExpect(const std::vector<int>& selected, const std::vector<void*>& randoms) {
    void* first = Py::Real(kRelicFirst);
    std::vector<Py::Entry> entries;
    for (void* dict : randoms) {
        if (!Py::Entries(dict, entries)) continue;
        bool haveMedian = false;
        double median = 100;
        for (const Py::Entry& entry : entries) {
            long long relic;
            double current;
            if (!Py::Int(entry.key, relic) || !Py::Real(entry.value, current)) continue;
            auto saved = std::find_if(s_relicExpect.begin(), s_relicExpect.end(),
                [&](const SavedExpect& s) { return s.relic == relic; });
            if (Contains(selected, relic)) {
                if (current > kRelicOursBelow) {
                    if (saved == s_relicExpect.end()) s_relicExpect.push_back({ dict, relic, entry.value });
                    else saved->original = entry.value;
                }
                if (entry.value != first) Py::Put(entry.slot, first);
                continue;
            }
            if (current > kRelicOursBelow) continue;
            void* original = saved != s_relicExpect.end() ? saved->original : nullptr;
            if (saved != s_relicExpect.end()) s_relicExpect.erase(saved);
            if (!original) {
                if (!haveMedian) {
                    std::vector<double> real;
                    for (const Py::Entry& other : entries) {
                        double value;
                        if (Py::Real(other.value, value) && value > kRelicOursBelow) real.push_back(value);
                    }
                    std::sort(real.begin(), real.end());
                    if (!real.empty()) median = (double)(long long)(real[real.size() / 2] + 0.5);
                    haveMedian = true;
                }
                original = Py::Real(median);
            }
            Py::Put(entry.slot, original);
        }
    }
    return (int)randoms.size();
}

void PutClassSlot(ClassSlot& saved, void* value) {
    Py::Put(saved.slot, value);
    saved.ours = value;
    Py::InvalidateType(saved.cls);
}

ClassSlot* TrackClassSlot(void** slot, void* cls) {
    void* current = Py::Ptr(slot);
    for (ClassSlot& saved : s_relicSlots) {
        if (saved.slot != slot) continue;
        if (!Py::IsOurs(current) && current != saved.original) saved.original = current;
        return &saved;
    }
    if (Py::IsOurs(current)) return nullptr;
    s_relicSlots.push_back({ slot, current, cls, nullptr });
    return &s_relicSlots.back();
}

void* BoostedWeights(void* original, const std::vector<int>& selected) {
    std::vector<Py::Entry> entries;
    if (!Py::Entries(original, entries)) return nullptr;
    std::vector<Py::DictItem> items;
    void* boost = Py::Long(kRelicBoost);
    for (const Py::Entry& entry : entries) {
        long long id;
        if (Py::Int(entry.key, id)) items.push_back({ id, entry.key, Contains(selected, id) ? boost : entry.value });
    }
    for (int id : selected) {
        bool present = false;
        for (const Py::DictItem& item : items) present = present || item.key == id;
        if (!present) items.push_back({ id, Py::Long(id), boost });
    }
    return Py::Dict(items.data(), (int)items.size(), s_relicLookup);
}

bool HasContent(void* object) {
    std::vector<Py::Entry> entries;
    if (Py::Entries(object, entries)) return !entries.empty();
    void** items = nullptr;
    return Py::Items(object, &items) > 0;
}

void RestoreRelics() {
    if (s_game) {
        std::vector<void*> randoms;
        RelicRandoms(randoms);
        SyncRelicExpect({}, randoms);
    }
    s_relicExpect.clear();
    for (ClassSlot& saved : s_relicSlots) {
        if (Py::Ptr(saved.slot) != saved.ours) continue;
        Py::Put(saved.slot, saved.original);
        Py::InvalidateType(saved.cls);
    }
    s_relicSlots.clear();
    s_relicApplied.clear();
    s_relicActive = false;
}

void SyncRelics() {
    std::vector<int> selected;
    if (g_PickRelics) {
        for (int i = 0; i < kRelicNameCount && i < kMaxRelicPick; i++) {
            if (g_RelicPick[i]) selected.push_back(kRelicNames[i].id);
        }
    }
    if (selected.empty()) {
        if (s_relicActive) RestoreRelics();
        Note(Relics, g_PickRelics ? "no scroll selected" : "off");
        return;
    }
    if (!s_relicSettled.Ready(selected) && s_relicApplied != selected) {
        Note(Relics, "selection changed, applying shortly");
        return;
    }
    if (!s_game) {
        Note(Relics, "waiting for a run");
        return;
    }
    if (s_relicRun != s_runSerial) {
        s_relicRun = s_runSerial;
        s_relicExpect.clear();
        s_relicClasses.clear();
        s_relicClassesAt.Reset();
    }
    // Minigame classes can be loaded as the run goes on, so a found set is still refreshed now and then.
    DWORD now = GetTickCount();
    bool stale = !s_relicClasses.empty() && now - s_relicClassesRefreshed > kRelicClassRefreshMs;
    if (stale || (s_relicClasses.empty() && s_relicClassesAt.Due())) {
        FindRelicClasses();
        s_relicClassesRefreshed = now;
    }
    if (s_relicClasses.empty()) {
        Note(Relics, "waiting: scroll drop tables not found");
        return;
    }
    std::vector<void*> randoms;
    RelicRandoms(randoms);
    int randomCount = SyncRelicExpect(selected, randoms);

    bool intact = s_relicActive && s_relicApplied == selected;
    for (const ClassSlot& saved : s_relicSlots) intact = intact && Py::Ptr(saved.slot) == saved.ours;
    if (!intact) {
        for (const RelicClass& cls : s_relicClasses) {
            void* weights = cls.weight ? Py::Ptr(cls.weight) : nullptr;
            if (!s_relicLookup && weights && !Py::IsOurs(weights)) s_relicLookup = Py::LookupOf(weights);
        }
        if (!s_relicLookup) {
            Note(Relics, "waiting: original drop table not found");
            return;
        }
        if (!s_relicEmpty) s_relicEmpty = Py::Dict(nullptr, 0, s_relicLookup);
        for (const RelicClass& cls : s_relicClasses) {
            if (cls.weight) {
                ClassSlot* saved = TrackClassSlot(cls.weight, cls.cls);
                void* boosted = saved ? BoostedWeights(saved->original, selected) : nullptr;
                if (boosted) PutClassSlot(*saved, boosted);
            }
            if (cls.quality && s_relicEmpty) {
                ClassSlot* saved = TrackClassSlot(cls.quality, cls.cls);
                if (saved && HasContent(saved->original)) PutClassSlot(*saved, s_relicEmpty);
            }
        }
        s_relicApplied = selected;
        s_relicActive = true;
    }
    if (!randomCount) Note(Relics, "tables set, draw order not found yet (enter a stage)");
    else Note(Relics, "applied: %d tables, %d selected", (int)s_relicClasses.size(), (int)selected.size());
}

// ---------------------------------------------------------------------------------------------
// Ascension Fusion. CTalentFusionElement draws its candidates from every other hero's talents with
// the weight m_ExChooseWeightInfo.get(talent, m_ChooseWeight). The override table ships empty; it is
// replaced by one that names every talent, the chosen ones at the shipped weight and the rest at 0.

void* s_fusionElement = nullptr;
unsigned s_fusionRun = ~0u;
Retry s_fusionTriedAt;
void* s_fusionLibrary = nullptr;
Retry s_fusionLibraryTriedAt;
Saved s_fusionSaved = {};
void* s_fusionOurs = nullptr;
std::vector<int> s_fusionApplied;
Settled s_fusionSettled;

void RestoreFusion() {
    if (s_fusionSaved.slot && Py::Ptr(s_fusionSaved.slot) == s_fusionOurs) Py::Put(s_fusionSaved.slot, s_fusionSaved.original);
    s_fusionSaved = {};
    s_fusionOurs = nullptr;
    s_fusionApplied.clear();
}

void SyncFusion() {
    std::vector<int> selected;
    if (g_PickFusion) {
        for (int i = 0; i < kTalentCount && i < kMaxTalentPick; i++) {
            if (g_TalentPick[i]) selected.push_back(kTalents[i].id);
        }
    }
    if (s_fusionRun != s_runSerial) {
        s_fusionRun = s_runSerial;
        s_fusionElement = nullptr;
        s_fusionTriedAt.Reset();
        s_fusionSaved = {};
        s_fusionOurs = nullptr;
        s_fusionApplied.clear();
    }
    if (selected.empty()) {
        if (s_fusionOurs) RestoreFusion();
        Note(Fusion, g_PickFusion ? "no Ascension selected" : "off");
        return;
    }
    if (!s_fusionSettled.Ready(selected) && s_fusionApplied != selected) {
        Note(Fusion, "selection changed, applying shortly");
        return;
    }
    if (!s_hero) {
        Note(Fusion, "waiting for a run");
        return;
    }
    if (!s_fusionLibrary && s_fusionLibraryTriedAt.Due()) {
        std::vector<void**> slots;
        Py::NamedSlots("g_CommonTalentLibrary", slots);
        for (void** slot : slots) {
            std::vector<Py::Entry> careers;
            long long career;
            if (Py::Entries(Py::Ptr(slot), careers, 64) && !careers.empty() && Py::Int(careers[0].key, career)) {
                s_fusionLibrary = Py::Ptr(slot);
            }
        }
    }
    if (!s_fusionLibrary) {
        Note(Fusion, "waiting: Ascension library not found");
        return;
    }
    if (!s_fusionElement && s_fusionTriedAt.Due()) {
        std::vector<void*> classes, objects;
        Py::FindClasses("CTalentFusionElement", classes);
        if (!classes.empty()) Py::Instances(classes.data(), (int)classes.size(), objects);
        for (void* object : objects) {
            if (Py::Attr(object, "m_GenCommonTalent") && Py::Attr(object, "m_ExChooseWeightInfo")) s_fusionElement = object;
        }
    }
    if (!s_fusionElement) {
        Note(Fusion, "this run has no Ascension Fusion");
        return;
    }

    std::vector<Py::Entry> drawn;
    if (Py::Entries(Py::AttrValue(s_fusionElement, "m_GenCommonTalent"), drawn, 8)) {
        for (const Py::Entry& entry : drawn) {
            void** items = nullptr;
            if (Py::Items(entry.value, &items) > 0) {
                Note(Fusion, s_fusionOurs ? "applied: candidates drawn" : "candidates were already drawn this run");
                return;
            }
        }
    }

    // The draw needs m_ChooseNum[0] candidates that are not the hero's own, or it runs dry.
    long long career = -1, need = 6;
    Py::Int(Py::AttrValue(s_hero, "m_Career"), career);
    void** counts = nullptr;
    if (Py::Items(Py::AttrValue(s_fusionElement, "m_ChooseNum"), &counts) > 0) Py::Int(Py::Ptr(counts), need);
    std::vector<Py::DictItem> table;
    std::vector<Py::Entry> careers, talents;
    int usable = 0;
    Py::Entries(s_fusionLibrary, careers, 64);
    for (const Py::Entry& entry : careers) {
        long long owner = -2;
        Py::Int(entry.key, owner);
        if (!Py::Entries(entry.value, talents, 64)) continue;
        for (const Py::Entry& talent : talents) {
            long long id;
            if (!Py::Int(talent.key, id)) continue;
            bool chosen = Contains(selected, id);
            usable += chosen && owner != career;
            table.push_back({ id, talent.key, Py::Long(chosen ? kFusionWeight : 0) });
        }
    }
    if (usable < need) {
        if (s_fusionOurs) RestoreFusion();
        Note(Fusion, "need %d picks from other heroes, have %d: not applied", (int)need, usable);
        return;
    }
    if (s_fusionOurs && s_fusionApplied == selected && Py::Ptr(s_fusionSaved.slot) == s_fusionOurs) {
        Note(Fusion, "applied: pool of %d", usable);
        return;
    }
    void** slot = Py::Attr(s_fusionElement, "m_ExChooseWeightInfo");
    void* dict = slot ? Py::Dict(table.data(), (int)table.size(), Py::LookupOf(s_fusionLibrary)) : nullptr;
    if (!dict) {
        Note(Fusion, "could not build the weight table");
        return;
    }
    if (!s_fusionSaved.slot) s_fusionSaved = { slot, Py::Ptr(slot) };
    Py::Put(slot, dict);
    s_fusionOurs = dict;
    s_fusionApplied = selected;
    Note(Fusion, "applied: pool of %d", usable);
}

// ---------------------------------------------------------------------------------------------
// Challenge and vault bans. Both are drawn by weight from the level config, and both choosers treat a
// weight of 0 as "never", so the weight item of each (sid, weight) pair is repointed at an int 0.

struct Ban {
    bool* enabled;
    bool vault;
    int ids[2];
    long long weight;
};
const Ban kBans[] = {
    { &g_BanGlazed, false, { 1054, 1082 }, 1 },
    { &g_BanDeathDelay, false, { 1051, 0 }, 1 },
    { &g_BanStreetVault, true, { 1301209, 0 }, 10 },
};
struct BanSlot {
    void** slot;
    void* original;
    const Ban* ban;
    bool applied;
};
std::vector<BanSlot> s_banSlots;
void* s_levelConfig = nullptr;
unsigned s_banRun = ~0u;
Retry s_banTriedAt;

const Ban* BanFor(long long id, bool vault) {
    for (const Ban& ban : kBans) {
        if (ban.vault == vault && (ban.ids[0] == id || (ban.ids[1] && ban.ids[1] == id))) return &ban;
    }
    return nullptr;
}

void TrackBan(void** slot, const Ban* ban) {
    for (const BanSlot& known : s_banSlots) {
        if (known.slot == slot) return;
    }
    void* object = Py::Ptr(slot);
    long long weight;
    if (!Py::Int(object, weight)) return;
    s_banSlots.push_back({ slot, weight ? object : nullptr, ban, false });
}

void WalkLevelConfig(void* object, int depth) {
    std::vector<Py::Entry> entries;
    if (depth > kMaxConfigDepth || !Py::Entries(object, entries, 1024)) return;
    for (const Py::Entry& entry : entries) {
        char name[32] = {};
        Py::Str(entry.key, name, sizeof(name));
        if (!strcmp(name, "ChallengeStore") || !strcmp(name, "SingleChallengeStore")) {
            std::vector<Py::Entry> stages;
            if (!Py::Entries(entry.value, stages, 256)) continue;
            for (const Py::Entry& stage : stages) {
                void** pairs = nullptr;
                int count = Py::Items(stage.value, &pairs);
                for (int i = 0; i < count; i++) {
                    void* pair = Py::Ptr(pairs + i);
                    void** items = nullptr;
                    long long id;
                    if (Py::TypeOf(pair) != Py::ty.tuple || Py::Items(pair, &items) != 2 || !Py::Int(Py::Ptr(items), id)) continue;
                    if (const Ban* ban = BanFor(id, false)) TrackBan(items + 1, ban);
                }
            }
        } else if (!strcmp(name, "HideLevelStore")) {
            std::vector<Py::Entry> tiers, vaults;
            if (!Py::Entries(entry.value, tiers, 64)) continue;
            for (const Py::Entry& tier : tiers) {
                if (!Py::Entries(tier.value, vaults, 1024)) continue;
                for (const Py::Entry& vault : vaults) {
                    void** items = nullptr;
                    long long id;
                    if (Py::TypeOf(vault.key) != Py::ty.tuple || Py::Items(vault.key, &items) < 1 || !Py::Int(Py::Ptr(items), id)) continue;
                    if (const Ban* ban = BanFor(id, true)) TrackBan(vault.slot, ban);
                }
            }
        } else {
            WalkLevelConfig(entry.value, depth + 1);
        }
    }
}

void SyncChallenges() {
    bool any = false;
    for (const Ban& ban : kBans) any = any || *ban.enabled;
    bool applied = false;
    for (const BanSlot& slot : s_banSlots) applied = applied || slot.applied;
    if (!any && !applied) {
        Note(Challenges, "off");
        return;
    }
    if (s_banRun != s_runSerial) {
        s_banRun = s_runSerial;
        s_levelConfig = nullptr;
        s_banTriedAt.Reset();
    }
    if (any && s_hero && !s_levelConfig && s_banTriedAt.Due()) {
        std::vector<void*> classes, objects;
        Py::FindClasses("CLevelCtrlElement", classes);
        if (!classes.empty()) Py::Instances(classes.data(), (int)classes.size(), objects);
        for (void* object : objects) {
            void* config = Py::AttrValue(object, "m_LevelCtrlConf");
            if (!config) continue;
            s_levelConfig = config;
            WalkLevelConfig(config, 0);
        }
    }
    int count = 0;
    for (BanSlot& slot : s_banSlots) {
        bool on = *slot.ban->enabled;
        if (on != slot.applied) {
            void* value = on ? Py::Long(0) : slot.original ? slot.original : Py::Long(slot.ban->weight);
            if (value) Py::Put(slot.slot, value);
            slot.applied = on;
        }
        count += slot.applied;
    }
    if (any && s_banSlots.empty()) Note(Challenges, s_hero ? "waiting: level config not found" : "waiting for a run");
    else Note(Challenges, "applied: %d weights set to 0", count);
}

// ---------------------------------------------------------------------------------------------
// Early arsenal. CWeaponStoreElement places the arsenal on the acts named by RefreshNpcLayer, (3, 4);
// both items are repointed at the interpreter's small int 1. One arsenal takes both saves once the
// logic's "already saved here" test (`in` -> `is`, never true) and the client's greyed button (a jne
// after HasInjectedAnima) are out of the way.

std::vector<Saved> s_armoryTuple;
void* s_armoryOne = nullptr;
std::vector<BytePatch> s_armoryBytes;
bool s_armoryFound = false;
bool s_armoryApplied = false;
Retry s_armoryTriedAt;

void FindArmoryTuple() {
    std::vector<void**> slots;
    Py::NamedSlots("RefreshNpcLayer", slots);
    for (void** slot : slots) {
        void* tuple = Py::Ptr(slot);
        void** items = nullptr;
        if (Py::TypeOf(tuple) != Py::ty.tuple || Py::Items(tuple, &items) != 2) continue;
        void* first = Py::Ptr(items);
        void* second = Py::Ptr(items + 1);
        long long a, b;
        if (!Py::Int(first, a) || !Py::Int(second, b)) continue;
        // Small ints are one array of 32-byte objects, so 1 sits two objects below 3.
        void* three = nullptr;
        void* four = nullptr;
        if (a == 3 && b == 4) {
            three = first;
            four = second;
        } else if (a == 1 && b == 1 && first == second) {
            three = (char*)first + 2 * kSmallIntSize;
            four = (char*)first + 3 * kSmallIntSize;
        } else {
            continue;
        }
        void* one = (char*)three - 2 * kSmallIntSize;
        long long check3, check4, check1;
        if (!Py::Int(three, check3) || !Py::Int(four, check4) || !Py::Int(one, check1)) continue;
        if (check3 != 3 || check4 != 4 || check1 != 1) continue;
        bool known = false;
        for (const Saved& saved : s_armoryTuple) known = known || saved.slot == items;
        if (known) continue;
        s_armoryOne = one;
        s_armoryTuple.push_back({ items, three });
        s_armoryTuple.push_back({ items + 1, four });
    }
}

void FindArmoryCheck() {
    for (void* code : Py::CodeObjects()) {
        if (!Py::CodeIs(code, "InjectAnimaOperation", "weaponstorenpc", 0)) continue;
        void* bytes = Py::Ptr((char*)code + Py::Co::kCode);
        auto size = Py::Get<long long>((char*)bytes + 16);
        std::vector<uint8_t> body;
        if (size <= 0 || size >= 65536) continue;
        body.resize((size_t)size);
        if (!Py::Copy((char*)bytes + Py::Co::kBytesData, body.data(), body.size())) continue;
        auto separator = std::find(body.begin(), body.end(), Py::Co::kSeparator);
        if (separator == body.end()) continue;
        int opCount = (int)(separator - body.begin());
        std::vector<int> argumentAt(opCount);
        int offset = 0;
        for (int i = 0; i < opCount; i++) {
            argumentAt[i] = offset;
            offset += Py::Co::IsWide(body[i]) ? 2 : 1;
        }
        const uint8_t* arguments = body.data() + opCount + 1;
        int argumentBytes = (int)body.size() - opCount - 1;
        if (offset > argumentBytes) continue;
        void** names = nullptr;
        int nameCount = Py::Items(Py::Ptr((char*)code + Py::Co::kNames), &names);
        auto nameIs = [&](int op, const char* text) {
            int index = arguments[argumentAt[op]];
            return body[op] == Py::Co::kLoadAttr && index < nameCount && Py::StrIs(Py::Ptr(names + index), text);
        };
        // ?, LOAD_ATTR m_PlayerID, ?, LOAD_ATTR m_AnimaInfo, COMPARE_OP in|is, POP_JUMP_IF_FALSE
        for (int i = 4; i + 1 < opCount; i++) {
            if (body[i] != Py::Co::kCompare || body[i + 1] != Py::Co::kJumpIfFalse) continue;
            if (!nameIs(i - 3, "m_PlayerID") || !nameIs(i - 1, "m_AnimaInfo")) continue;
            uint8_t current = arguments[argumentAt[i]];
            if (current != 6 && current != 8) continue;
            uint8_t* at = (uint8_t*)bytes + Py::Co::kBytesData + opCount + 1 + argumentAt[i];
            bool known = false;
            for (const BytePatch& patch : s_armoryBytes) known = known || patch.at == at;
            if (!known) s_armoryBytes.push_back({ at, { 6, 0 }, { 8, 0 }, 1, false });
            break;
        }
    }
}

// The one call to HasInjectedAnima that is followed by `test al, al; jne`.
void FindArmoryButton() {
    void* target = il2::Resolve(g_ImgCSharp, "", "MythWeaponTreasuryManager", "HasInjectedAnima", -1);
    if (!target || !g_GameAssembly) return;
    auto base = (uint8_t*)g_GameAssembly;
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto section = IMAGE_FIRST_SECTION(nt);
    uint8_t* site = nullptr;
    int hits = 0;
    for (int s = 0; s < nt->FileHeader.NumberOfSections; s++, section++) {
        if (!(section->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* start = base + section->VirtualAddress;
        size_t size = section->Misc.VirtualSize;
        for (size_t i = 0; i + 9 <= size; i++) {
            if (start[i] != 0xE8) continue;
            int32_t relative;
            memcpy(&relative, start + i + 1, sizeof(relative));
            if (start + i + 5 + relative != (uint8_t*)target) continue;
            const uint8_t* after = start + i + 5;
            if (after[0] != 0x84 || after[1] != 0xC0 || after[2] != 0x75) continue;
            site = start + i + 7;
            hits++;
        }
    }
    if (hits != 1) return;
    s_armoryBytes.push_back({ site, { site[0], site[1] }, { 0x90, 0x90 }, 2, true });
}

void SyncArmory() {
    bool on = g_EarlyArmory;
    if (!on && !s_armoryApplied) {
        Note(Armory, "off");
        return;
    }
    if (!s_armoryFound && s_armoryTriedAt.Due()) {
        if (s_armoryTuple.empty()) FindArmoryTuple();
        bool haveCheck = false, haveButton = false;
        for (const BytePatch& patch : s_armoryBytes) (patch.code ? haveButton : haveCheck) = true;
        if (!haveCheck) FindArmoryCheck();
        if (!haveButton) FindArmoryButton();
        haveCheck = haveButton = false;
        for (const BytePatch& patch : s_armoryBytes) (patch.code ? haveButton : haveCheck) = true;
        s_armoryFound = !s_armoryTuple.empty() && haveCheck && haveButton;
    }
    if (s_armoryTuple.empty()) {
        Note(Armory, "waiting: arsenal config not found (start a run)");
        return;
    }
    if (on != s_armoryApplied) {
        for (const Saved& saved : s_armoryTuple) Py::Put(saved.slot, on ? s_armoryOne : saved.original);
        for (const BytePatch& patch : s_armoryBytes) WriteBytes(patch, on);
        s_armoryApplied = on;
    } else if (on) {
        // Parts found on a later pass are brought in line.
        for (const BytePatch& patch : s_armoryBytes) {
            if (Py::Get<uint8_t>(patch.at) == patch.original[0]) WriteBytes(patch, true);
        }
    }
    Note(Armory, !on ? "off" : s_armoryFound ? "applied: arsenal in act 1, two saves" : "applied: arsenal in act 1 (two-save patch not found)");
}

// The code object list is only needed until every search of it has succeeded or is switched off.
void ReleaseCodeListWhenDone() {
    bool rerollPending = g_FreeReroll;
    for (const CodeConst& c : s_rerollConsts) rerollPending = rerollPending && c.swap.slots.empty();
    bool checkFound = false;
    for (const BytePatch& patch : s_armoryBytes) checkFound = checkFound || !patch.code;
    bool armoryPending = g_EarlyArmory && !checkFound;
    bool shopPending = g_UpgradeRelics && (s_shopRelicLevel.swap.slots.empty() || s_rewardRelicLevel.swap.slots.empty() || s_shopRelicBytes.size() < 3 || s_addRelicBytes.empty());
    bool chooseAllPending = false;
    for (const CodeConst& c : s_chooseAllConsts) chooseAllPending = chooseAllPending || (g_ChooseAll && c.swap.slots.empty());
    chooseAllPending = chooseAllPending || (g_ChooseAll && s_noLimitFound != 3);
    chooseAllPending = chooseAllPending || (g_IgnoreInvincible && s_immunityEdits.found != 3) || (g_NoSpawnDelay && (s_spawnEdits.found & 3) != 3 && (s_spawnEdits.found & 12) != 12);
    if (!rerollPending && !armoryPending && !shopPending && !chooseAllPending) Py::ReleaseCodeObjects();
}

void RestoreAll() {
    if (s_elementScale.applied != 100) WriteScale(s_elementScale, 100);
    if (s_monsterScale.applied != 100) WriteScale(s_monsterScale, 100);
    for (Cap& cap : s_caps) cap.swap.Apply(false);
    for (DebugFlag& flag : s_debugFlags) flag.swap.Apply(false);
    s_geminiBase.swap.Apply(false);
    for (CodeConst& c : s_rerollConsts) c.swap.Apply(false);
    s_shopRelicLevel.swap.Apply(false);
    s_rewardRelicLevel.swap.Apply(false);
    for (CodeConst& c : s_chooseAllConsts) c.swap.Apply(false);
    s_pierceCost.swap.Apply(false);
    for (const BytePatch& patch : s_noLimitBytes) WriteBytes(patch, false);
    SyncGobletSwitch(false);
    for (EditGroup* group : { &s_immunityEdits, &s_spawnEdits }) {
        if (!group->applied) continue;
        for (size_t i = 0; i + 1 < group->bytes.size(); i += 2) {
            WriteBytes(group->bytes[i], false);
            WriteBytes(group->bytes[i + 1], false);
        }
        group->applied = false;
    }
    SyncAddRelic(false);
    for (const BytePatch& patch : s_shopRelicBytes) WriteBytes(patch, false);
    if (s_relicActive) RestoreRelics();
    if (s_fusionOurs) RestoreFusion();
    for (BanSlot& slot : s_banSlots) {
        if (!slot.applied) continue;
        void* value = slot.original ? slot.original : Py::Long(slot.ban->weight);
        if (value) Py::Put(slot.slot, value);
        slot.applied = false;
    }
    if (s_armoryApplied) {
        for (const Saved& saved : s_armoryTuple) Py::Put(saved.slot, saved.original);
        for (const BytePatch& patch : s_armoryBytes) WriteBytes(patch, false);
        s_armoryApplied = false;
    }
    if (s_hero && IsHeroClass(Py::TypeOf(s_hero))) {
        for (WeaponScale* scale : { &s_radiusScale, &s_critScale }) {
            if (scale->applied == 100) continue;
            ForceWeaponScale(*scale, 100);
            scale->applied = 100;
        }
    }
    if (s_luckApplied != 1 && s_hero && IsHeroClass(Py::TypeOf(s_hero))) {
        int items = 0;
        ForceLuck(nullptr, items);
        s_luckApplied = 1;
    }
    long long value;
    if (s_godBitSet && s_hero && IsHeroClass(Py::TypeOf(s_hero)) && s_specialKeyValue && Py::Int(Py::Ptr(s_specialKeyValue), value)) {
        Py::Put(s_specialKeyValue, Py::Long(value & ~kIgnoreDamageBit));
    }
}

// ---------------------------------------------------------------------------------------------
// Calls into the logic (logic/pycall.h). Requests come from the menu as flags; each becomes one or
// more calls that the logic thread runs the next time the host enters it. All of this needs the
// logic to run on this machine (host or solo).
//   Give scrolls:   hero.m_RelicCon.AddRelic(id, "gm", level)   cl_container\\reliccon; the function
//                   every scroll source ends in. Level 2 is put back to the scroll's m_MaxLevel.
//   Blessings:      hero.m_BenedictionCon.AddBenediction(id, 1, reason) / RemoveBenediction(id)
//                   cl_container\\benedictioncon; what the blessing NPC calls on a choice. The limit of
//                   three (MAX_BENE_CNT) and the price are checked by the NPC only.
//   Kill the room:  cl_action.CommonKillAllMonster(hero, None)   damages every monster of the hero's
//                   scene by its HP; bosses and attached parts are left out by the game.
//   Spawn all:      CLineMonsterCtrl.CreateMonsters for every waiting wave of the controllers that
//                   already have monsters out. m_GroupInfo = {group: {"Wait": {wave: ..}, "Live": [..]}}.
//                   Two controllers share the class name: cl_warmgr\\levelline\\linenewmonsterctrl takes
//                   (group) and creates the next wave, linemonsterctrl takes (group, wave). A group the
//                   stage starts later finds nothing waiting and does nothing.
// Check after an update:  fn.py <dir> reliccon "^AddRelic$"; benedictioncon "^AddBenediction$";
//   "cl_action\\__init__" "^CommonKillAllMonster$"; linenewmonsterctrl "^(StartSpawn|CreateMonsters)$".

constexpr int kCoArgCount = 16;
constexpr int kFunctionCode = 16;
unsigned s_callsSeen = 0;
void* s_killAll = nullptr;
Retry s_killAllTriedAt;
std::vector<void*> s_spawnClasses;

bool PostCall(const char* label, void* function, void* self, void* a = nullptr, void* b = nullptr, void* c = nullptr) {
    PyCall::Call call = {};
    strncpy_s(call.label, label, _TRUNCATE);
    call.callable = function;
    call.selfType = Py::TypeOf(self);
    call.args[call.count++] = self;
    for (void* argument : { a, b, c }) {
        if (argument) call.args[call.count++] = argument;
    }
    if (PyCall::Post(call)) return true;
    Note(LogicCall, "too many calls waiting");
    return false;
}

void* CodeOf(void* function) {
    return Py::Ptr((char*)function + kFunctionCode);
}

void* ConstOfType(void* function, const char* typeName, const char* text = nullptr) {
    void** consts = nullptr;
    int count = Py::Items(Py::Ptr((char*)CodeOf(function) + Py::Co::kConsts), &consts);
    for (int i = 0; i < count; i++) {
        void* object = Py::Ptr(consts + i);
        char type[16];
        if (!Py::TypeName(Py::TypeOf(object), type, sizeof(type)) || strcmp(type, typeName)) continue;
        if (!text || Py::StrIs(object, text)) return object;
    }
    return nullptr;
}

// The reason string of a call: a constant of the function when it has the wanted one, its own name
// otherwise. "gm" keeps AddRelic from logging a duplicate scroll as an error.
void* Reason(void* function, const char* preferred) {
    if (Py::StrIs(s_addRelicConst.original, preferred)) return s_addRelicConst.original;
    void* found = ConstOfType(function, "str", preferred);
    return found ? found : Py::Ptr((char*)CodeOf(function) + Py::Co::kName);
}

void GiveRelics() {
    void* container = Py::AttrValue(s_hero, "m_RelicCon");
    void* addRelic = container ? PyCall::Method(container, "AddRelic") : nullptr;
    if (!addRelic) {
        Note(LogicCall, "not found: m_RelicCon.AddRelic");
        return;
    }
    void* reason = Reason(addRelic, "gm");
    void* level = Py::Long(g_UpgradeRelics ? 2 : 1);
    for (int i = 0; i < kRelicNameCount && i < kMaxRelicPick; i++) {
        if (!g_RelicPick[i]) continue;
        char label[32];
        _snprintf_s(label, sizeof(label), _TRUNCATE, "scroll %d", kRelicNames[i].id);
        PostCall(label, addRelic, container, Py::Long(kRelicNames[i].id), reason, level);
    }
}

void ChangeBlessings(bool give) {
    void* container = Py::AttrValue(s_hero, "m_BenedictionCon");
    void* function = container ? PyCall::Method(container, give ? "AddBenediction" : "RemoveBenediction") : nullptr;
    if (!function) {
        Note(LogicCall, "not found: m_BenedictionCon.%s", give ? "AddBenediction" : "RemoveBenediction");
        return;
    }
    void* reason = give ? Reason(function, "") : nullptr;
    for (int i = 0; i < kBlessingCount && i < kMaxBlessingPick; i++) {
        if (!g_BlessingPick[i]) continue;
        char label[32];
        _snprintf_s(label, sizeof(label), _TRUNCATE, "blessing %d", kBlessings[i].id);
        if (give) PostCall(label, function, container, Py::Long(kBlessings[i].id), Py::Long(1), reason);
        else PostCall(label, function, container, Py::Long(kBlessings[i].id));
    }
}

void KillRoom() {
    if (!s_killAll && s_killAllTriedAt.Due()) s_killAll = PyCall::Function("CommonKillAllMonster", "cl_action\\__init__");
    void* none = s_killAll ? ConstOfType(s_killAll, "NoneType") : nullptr;
    if (!none) {
        Note(LogicCall, "not found: CommonKillAllMonster");
        return;
    }
    PostCall("kill room", s_killAll, s_hero, none);
}

int ListSize(void* list) {
    void** items = nullptr;
    int count = Py::Items(list, &items);
    return count > 0 ? count : 0;
}

void SpawnAll() {
    if (s_spawnClasses.empty()) Py::FindClasses("CLineMonsterCtrl", s_spawnClasses);
    std::vector<void*> controllers;
    if (!s_spawnClasses.empty()) Py::Instances(s_spawnClasses.data(), (int)s_spawnClasses.size(), controllers);
    int waves = 0;
    for (void* controller : controllers) {
        std::vector<Py::Entry> groups;
        if (!Py::Entries(Py::AttrValue(controller, "m_GroupInfo"), groups, 256)) continue;
        // Only a room whose fight has begun: a controller with nothing alive belongs to a room not
        // entered yet, or to one that is over.
        bool active = false;
        for (const Py::Entry& group : groups) active = active || ListSize(Py::Ptr(Py::Find(group.value, "Live"))) > 0;
        void* create = active ? PyCall::Method(controller, "CreateMonsters") : nullptr;
        if (!create) continue;
        bool takesWave = Py::Get<int>((char*)CodeOf(create) + kCoArgCount) == 3;
        for (const Py::Entry& group : groups) {
            long long id;
            std::vector<Py::Entry> waiting;
            void** wait = Py::Find(group.value, "Wait");
            if (!Py::Int(group.key, id) || !wait || !Py::Entries(Py::Ptr(wait), waiting, 256)) continue;
            for (const Py::Entry& wave : waiting) {
                long long index;
                if (takesWave && !Py::Int(wave.key, index)) continue;
                if (!PostCall("spawn", create, controller, Py::Long(id), takesWave ? Py::Long(index) : nullptr)) return;
                waves++;
            }
        }
    }
    if (!waves) Note(LogicCall, "spawn: nothing waiting (press it once the first monsters are out)");
}

void SyncCalls() {
    char status[128] = "";
    bool wanted = g_GiveRelicsRequested || g_GiveBlessingsRequested || g_RemoveBlessingsRequested || g_KillRoomRequested || g_SpawnAllRequested;
    if (!PyCall::Install(status, sizeof(status))) {
        if (status[0]) Note(LogicCall, "%s", status);
        g_GiveRelicsRequested = g_GiveBlessingsRequested = g_RemoveBlessingsRequested = false;
        g_KillRoomRequested = g_SpawnAllRequested = false;
        return;
    }
    if (wanted) {
        bool relics = g_GiveRelicsRequested.exchange(false);
        bool bless = g_GiveBlessingsRequested.exchange(false);
        bool unbless = g_RemoveBlessingsRequested.exchange(false);
        bool kill = g_KillRoomRequested.exchange(false);
        bool spawn = g_SpawnAllRequested.exchange(false);
        if (!s_hero || !IsHeroClass(Py::TypeOf(s_hero))) {
            Note(LogicCall, "no hero: start a run as host or solo");
        } else {
            if (relics) GiveRelics();
            if (bless) ChangeBlessings(true);
            if (unbless) ChangeBlessings(false);
            if (spawn) SpawnAll();
            if (kill) KillRoom();
        }
    }
    PyCall::Expire();
    char text[160];
    unsigned finished = PyCall::Results(text, sizeof(text));
    if (text[0] && (finished != s_callsSeen || strstr(text, "not running"))) {
        s_callsSeen = finished;
        Note(LogicCall, "%s", text);
    } else if (!strcmp(s_status[LogicCall], "starting")) {
        Note(LogicCall, "ready");
    }
}

// The invincibility bit is rewritten by the game as buffs change, so it is checked every pass; the
// rest holds its state and is looked at once a second.
void Pass(bool slow) {
    __try {
        ResolveRun();
        SyncGodBit();
        SyncCalls();
        if (!slow) return;
        SyncCaps();
        SyncDebugFlags();
        SyncLuck();
        SyncRadius();
        SyncElements();
        SyncMonsters();
        SyncReroll();
        SyncShopRelics();
        SyncChooseAll();
        SyncStageSpeed();
        SyncPierce();
        SyncRelics();
        SyncFusion();
        SyncChallenges();
        SyncArmory();
        ReleaseCodeListWhenDone();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void RestoreGuarded() {
    __try {
        RestoreAll();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void Worker() {
    void* attached = il2cpp_thread_attach ? il2cpp_thread_attach(il2cpp_domain_get()) : nullptr;
    unsigned pass = 0;
    while (!s_stop.load(std::memory_order_acquire)) {
        Sleep(kPassMs);
        if (!Py::Init()) continue;
        Pass(pass++ % kSlowPassEvery == 0);
    }
    PyCall::Remove();
    if (Py::Init()) RestoreGuarded();
    if (attached && il2cpp_thread_detach) il2cpp_thread_detach(attached);
}
}

void Init() {
    for (auto& status : s_status) strcpy_s(status, "starting");
    s_worker = std::thread(Worker);
}

void Shutdown() {
    s_stop.store(true, std::memory_order_release);
    if (s_worker.joinable()) s_worker.join();
}

// True while every scroll is created enhanced in the logic itself; the older raise at the level
// read in godmode.cpp is skipped then.
bool AddRelicPatched() {
    return s_addRelicApplied;
}

const char* Status(Feature feature) {
    return s_status[feature];
}
}
