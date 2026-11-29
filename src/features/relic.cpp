#include "features.h"
#include "settings.h"
#include "../core/log.h"
#include "../hooks/hooks.h"

// Asks the game logic to mark held scrolls as enhanced through the request the bag UI sends for
// suit 15326 (s2crelic.C2GSSetUpgradeRelic). The logic decides whether to honour it.
namespace {
constexpr int kUpgradeSuitType = 1;
constexpr int kEnhancedGrade = 2;
constexpr DWORD kSendIntervalMs = 500;
constexpr DWORD kReplyWaitMs = 3000;
constexpr int kProbeSends = 3;
constexpr int kMaxRelics = 256;

typedef Il2CppClass* (*class_from_type_t)(void* type);

// s2crelic and Relic.RelicManager are static classes: no self argument, fields in static storage.
GameHook hkSightData{ "", "Sight_logic", "get_SightData", 0 };
GameHook hkSetUpgrade{ "", "s2crelic", "GS2CSetUpgradeRelic", 1 };
GameHook hkAddRelic{ "", "s2crelic", "GS2CAddRelic", 1 };
GameHook hkEnableUpgrade{ "", "s2crelic", "GS2CEnableUpgradeRelic", 1 };

Il2CppMethod* s_send = nullptr;
Il2CppClass* s_dictClass = nullptr;
Il2CppMethod* s_dictCtor = nullptr;
Il2CppMethod* s_dictSet = nullptr;
void* s_equipField = nullptr;
void* s_sourceField = nullptr;
bool s_ready = false;

int s_relicIdOff = 0x10;
int s_gradeOff = 0x1c;
int s_blankOff = 0x38;

struct Layout {
    bool resolved = false;
    int dictEntries = 0x18;
    int dictCount = 0x20;
    int listItems = 0x10;
    int listSize = 0x18;
    int srcOpen = 0x10;
    int srcBan = 0x18;
    int srcUpgraded = 0x20;
};
Layout s_dict, s_list, s_src;

int s_sent[kMaxRelics];
int s_sentCount = 0;
int s_sendsSinceReply = 0;
volatile LONG s_replies = 0;
bool s_paused = false;
bool s_wasEnabled = false;
bool s_faultLogged = false;
DWORD s_lastSend = 0;

int OffsetOf(void* object, const char* name, const char* altName, int fallback) {
    Il2CppClass* klass = *(Il2CppClass**)object;
    void* field = il2cpp_class_get_field_from_name(klass, name);
    if (!field && altName) field = il2cpp_class_get_field_from_name(klass, altName);
    if (!field) {
        ModLog("[GFR Mod] relic: MISSING field %s.%s, keeping 0x%x\n", il2cpp_class_get_name(klass), name, fallback);
        return fallback;
    }
    return il2cpp_field_get_offset(field);
}

void ResolveDict(void* dict) {
    if (s_dict.resolved) return;
    s_dict.dictEntries = OffsetOf(dict, "_entries", "entries", s_dict.dictEntries);
    s_dict.dictCount = OffsetOf(dict, "_count", "count", s_dict.dictCount);
    s_dict.resolved = true;
}

void ResolveList(void* list) {
    if (s_list.resolved) return;
    s_list.listItems = OffsetOf(list, "_items", nullptr, s_list.listItems);
    s_list.listSize = OffsetOf(list, "_size", nullptr, s_list.listSize);
    s_list.resolved = true;
}

void ResolveSource(void* source) {
    if (s_src.resolved) return;
    s_src.srcOpen = OffsetOf(source, "isOpen", nullptr, s_src.srcOpen);
    s_src.srcBan = OffsetOf(source, "banRelicList", nullptr, s_src.srcBan);
    s_src.srcUpgraded = OffsetOf(source, "upgradeRelics", nullptr, s_src.srcUpgraded);
    s_src.resolved = true;
}

// Dictionary<int, reference>: entries are { int hash; int next; int key; T* value }, a free slot has hash < 0.
int DictEntries(void* dict, char*& first) {
    ResolveDict(dict);
    char* entries = *(char**)((char*)dict + s_dict.dictEntries);
    int count = *(int*)((char*)dict + s_dict.dictCount);
    if (!entries || count <= 0 || count > 4096) return 0;
    first = entries + 0x20;
    return count;
}

void* DictFind(void* dict, int key) {
    char* first = nullptr;
    int count = DictEntries(dict, first);
    for (int i = 0; i < count; i++) {
        char* entry = first + i * 24;
        if (*(int*)entry >= 0 && *(int*)(entry + 8) == key) return *(void**)(entry + 0x10);
    }
    return nullptr;
}

bool ListContains(void* list, int value) {
    if (!list) return false;
    ResolveList(list);
    char* items = *(char**)((char*)list + s_list.listItems);
    int size = *(int*)((char*)list + s_list.listSize);
    if (!items || size <= 0 || size > 4096) return false;
    int* data = (int*)(items + 0x20);
    for (int i = 0; i < size; i++)
        if (data[i] == value) return true;
    return false;
}

bool WasSent(int sid) {
    for (int i = 0; i < s_sentCount; i++)
        if (s_sent[i] == sid) return true;
    return false;
}

void ForgetSent() {
    s_sentCount = 0;
    s_sendsSinceReply = 0;
    s_paused = false;
}

bool Send(int sid) {
    Il2CppObject* dict = il2cpp_object_new(s_dictClass);
    if (!dict) return false;
    void* exception = nullptr;
    il2cpp_runtime_invoke(s_dictCtor, dict, nullptr, &exception);
    if (exception) return false;

    int flag = 1;
    void* setArgs[] = { &sid, &flag };
    il2cpp_runtime_invoke(s_dictSet, dict, setArgs, &exception);
    if (exception) return false;

    int type = kUpgradeSuitType;
    void* sendArgs[] = { dict, &type };
    il2cpp_runtime_invoke(s_send, nullptr, sendArgs, &exception);
    return exception == nullptr;
}

void Step() {
    void* equip = nullptr;
    il2cpp_field_static_get_value(s_equipField, &equip);
    char* first = nullptr;
    int count = equip ? DictEntries(equip, first) : 0;

    int held[kMaxRelics];
    int grades[kMaxRelics];
    int heldCount = 0;
    for (int i = 0; i < count && heldCount < kMaxRelics; i++) {
        char* entry = first + i * 24;
        void* relic = *(void**)(entry + 0x10);
        if (*(int*)entry < 0 || !relic) continue;
        if (*(bool*)((char*)relic + s_blankOff)) continue;
        held[heldCount] = *(int*)((char*)relic + s_relicIdOff);
        grades[heldCount] = *(int*)((char*)relic + s_gradeOff);
        heldCount++;
    }
    if (heldCount == 0) {
        static DWORD lastEmpty = 0;
        if (GetTickCount() - lastEmpty > 5000) {
            lastEmpty = GetTickCount();
            ModLog("[GFR Mod] relic: no scrolls read (equip=%p entries=%d)\n", equip, count);
        }
        ForgetSent();
        return;
    }

    // A scroll that left the bag may be asked for again when it comes back.
    int kept = 0;
    for (int i = 0; i < s_sentCount; i++) {
        for (int j = 0; j < heldCount; j++) {
            if (held[j] == s_sent[i]) { s_sent[kept++] = s_sent[i]; break; }
        }
    }
    s_sentCount = kept;

    DWORD now = GetTickCount();
    if (s_paused) return;
    if (s_sendsSinceReply >= kProbeSends && s_replies == 0) {
        if (now - s_lastSend < kReplyWaitMs) return;
        s_paused = true;
        ModLog("[GFR Mod] relic: logic ignored %d requests (no GS2CSetUpgradeRelic reply), pausing until re-enabled\n",
            s_sendsSinceReply);
        return;
    }

    void* sources = nullptr;
    il2cpp_field_static_get_value(s_sourceField, &sources);
    void* source = sources ? DictFind(sources, kUpgradeSuitType) : nullptr;
    bool open = false;
    void* banned = nullptr;
    void* upgraded = nullptr;
    if (source) {
        ResolveSource(source);
        open = *(bool*)((char*)source + s_src.srcOpen);
        banned = *(void**)((char*)source + s_src.srcBan);
        upgraded = *(void**)((char*)source + s_src.srcUpgraded);
    }

    int skippedGrade = 0, skippedSent = 0, skippedUpgraded = 0, skippedBanned = 0;
    for (int i = 0; i < heldCount; i++) {
        int sid = held[i];
        if (grades[i] >= kEnhancedGrade) { skippedGrade++; continue; }
        if (WasSent(sid)) { skippedSent++; continue; }
        if (ListContains(upgraded, sid)) { skippedUpgraded++; continue; }
        if (ListContains(banned, sid)) { skippedBanned++; continue; }
        if (s_sentCount >= kMaxRelics) return;

        bool ok = Send(sid);
        s_sent[s_sentCount++] = sid;
        s_sendsSinceReply++;
        s_lastSend = now;
        ModLog("[GFR Mod] relic: %s C2GSSetUpgradeRelic sid=%d grade=%d source=%s open=%d held=%d (skip: grade=%d sent=%d upgraded=%d banned=%d)\n",
            ok ? "sent" : "FAILED", sid, grades[i], !source ? "absent" : "present", open ? 1 : 0, heldCount,
            skippedGrade, skippedSent, skippedUpgraded, skippedBanned);
        return;
    }
    static DWORD lastAllSkip = 0;
    if (now - lastAllSkip > 5000 && heldCount > 0) {
        lastAllSkip = now;
        ModLog("[GFR Mod] relic: all %d scrolls skipped (grade=%d sent=%d upgraded=%d banned=%d) source=%s open=%d\n",
            heldCount, skippedGrade, skippedSent, skippedUpgraded, skippedBanned,
            !source ? "absent" : "present", source ? (open ? 1 : 0) : -1);
    }
}

// il2cpp strings are UTF-16: length at +0x10, characters at +0x14.
void StringToUtf8(void* str, char* out, int room) {
    out[0] = 0;
    if (!str) return;
    int len = *(int*)((char*)str + 0x10);
    if (len <= 0 || len > 2000) return;
    int written = WideCharToMultiByte(CP_UTF8, 0, (const wchar_t*)((char*)str + 0x14), len, out, room - 1, nullptr, nullptr);
    out[written > 0 ? written : 0] = 0;
}

int ListItems(void* list, void**& items) {
    if (!list) return 0;
    ResolveList(list);
    char* array = *(char**)((char*)list + s_list.listItems);
    int size = *(int*)((char*)list + s_list.listSize);
    if (!array || size <= 0 || size > 20000) return 0;
    items = (void**)(array + 0x20);
    return size;
}

// The game ships a GM console. This reports whether its command table is present in this build.
void DumpGMCommandsUnsafe() {
    auto manager = il2::Class(g_ImgCSharp, "GM", "GMManager");
    auto getInstance = il2::Method(manager, "GetInstance", 0);
    void* instance = getInstance ? il2::Invoke(getInstance, nullptr) : nullptr;
    ModLog("[GFR Mod] gmdump: GMManager class=%p instance=%p\n", manager, instance);
    if (!instance) return;

    int listOff = il2::FieldOffset(manager, "gmCommandList", 0x68);
    int tableOff = il2::FieldOffset(manager, "m_GMDataTable", 0xe8);
    void* table = *(void**)((char*)instance + tableOff);
    char* first = nullptr;
    int tableCount = table ? DictEntries(table, first) : 0;
    void** items = nullptr;
    int count = ListItems(*(void**)((char*)instance + listOff), items);
    ModLog("[GFR Mod] gmdump: gmCommandList=%d m_GMDataTable=%d\n", count, tableCount);

    char name[256], cmd[512], desc[512];
    for (int i = 0; i < count; i++) {
        void* entry = items[i];
        if (!entry) continue;
        StringToUtf8(*(void**)((char*)entry + 0x10), name, sizeof(name));
        StringToUtf8(*(void**)((char*)entry + 0x20), cmd, sizeof(cmd));
        StringToUtf8(*(void**)((char*)entry + 0x28), desc, sizeof(desc));
        ModLog("[GFR Mod] gmdump: [%d] name=%s | cmd=%s | desc=%s\n", i, name, cmd, desc);
    }
    for (int i = 0; i < tableCount; i++) {
        char* entry = first + i * 24;
        void* gmCmd = *(void**)(entry + 0x10);
        if (*(int*)entry < 0 || !gmCmd) continue;
        StringToUtf8(*(void**)((char*)gmCmd + 0x18), desc, sizeof(desc));
        void** orders = nullptr;
        int orderCount = ListItems(*(void**)((char*)gmCmd + 0x28), orders);
        cmd[0] = 0;
        if (orderCount > 0) StringToUtf8(orders[0], cmd, sizeof(cmd));
        ModLog("[GFR Mod] gmdump: table id=%d comment=%s | orders=%d first=%s\n", *(int*)((char*)gmCmd + 0x10), desc, orderCount, cmd);
    }
}

void DumpGMCommands() {
    __try {
        DumpGMCommandsUnsafe();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ModLog("[GFR Mod] gmdump: fault 0x%lx\n", GetExceptionCode());
    }
}

// Main thread only: the request goes straight into the game logic.
void Pump() {
    static int lastState = -1;
    int state = g_UpgradeRelics ? 1 : 0;
    if (state != lastState) {
        lastState = state;
        ModLog("[GFR Mod] relic: pump running, checkbox=%d ready=%d\n", state, s_ready ? 1 : 0);
        static bool dumped = false;
        if (state && !dumped) {
            dumped = true;
            DumpGMCommands();
        }
    }
    if (!g_UpgradeRelics) {
        s_wasEnabled = false;
        return;
    }
    if (!s_ready || g_ShuttingDown.load(std::memory_order_acquire)) return;
    if (!s_wasEnabled) {
        s_wasEnabled = true;
        ForgetSent();
        InterlockedExchange(&s_replies, 0);
    }
    DWORD now = GetTickCount();
    static DWORD lastStep = 0;
    if (now - lastStep < kSendIntervalMs) return;
    lastStep = now;

    __try {
        Step();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (!s_faultLogged) {
            s_faultLogged = true;
            ModLog("[GFR Mod] relic: fault 0x%lx while reading scrolls or sending\n", GetExceptionCode());
        }
    }
}

void* SightDataDetour(void* self, void* method) {
    hkSightData.Hit();
    void* result = hkSightData.Orig<void* (*)(void*, void*)>()(self, method);
    Pump();
    return result;
}

// The message is a struct passed by pointer: { int iType; List<{ int sid; int isUpgrade }>* lstRelic }.
void SetUpgradeDetour(void* msg, void* method) {
    hkSetUpgrade.Hit();
    InterlockedIncrement(&s_replies);
    s_sendsSinceReply = 0;
    __try {
        int type = *(int*)msg;
        void* list = *(void**)((char*)msg + 8);
        int size = 0, sid = 0, up = 0;
        if (list) {
            ResolveList(list);
            char* items = *(char**)((char*)list + s_list.listItems);
            size = *(int*)((char*)list + s_list.listSize);
            if (items && size > 0) {
                sid = *(int*)(items + 0x20);
                up = *(int*)(items + 0x24);
            }
        }
        ModLog("[GFR Mod] relic: logic replied GS2CSetUpgradeRelic type=%d entries=%d first sid=%d upgrade=%d\n",
            type, size, sid, up);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    hkSetUpgrade.Orig<void (*)(void*, void*)>()(msg, method);
}

// { int iWarrior; int iRelicSID; int iLevel; int iPos; int iValidRemove; int iRollNum; int iValidRecycle;
// int iForceDisable; int iNotifyType; int iPlaySource }
void AddRelicDetour(int* msg, void* method) {
    hkAddRelic.Hit();
    __try {
        ModLog("[GFR Mod] relic: GS2CAddRelic warrior=%d sid=%d level=%d pos=%d remove=%d roll=%d recycle=%d disable=%d notify=%d source=%d\n",
            msg[0], msg[1], msg[2], msg[3], msg[4], msg[5], msg[6], msg[7], msg[8], msg[9]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    hkAddRelic.Orig<void (*)(int*, void*)>()(msg, method);
}

// { int iType; int iIsOpen; List<int>* lstBanRelic }
void EnableUpgradeDetour(void* msg, void* method) {
    hkEnableUpgrade.Hit();
    __try {
        ModLog("[GFR Mod] relic: logic sent GS2CEnableUpgradeRelic type=%d open=%d\n", *(int*)msg, *(int*)((char*)msg + 4));
        if (*(int*)((char*)msg + 4) == 1) s_paused = false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    hkEnableUpgrade.Orig<void (*)(void*, void*)>()(msg, method);
}
}

void RelicUpgrade::Init() {
    auto net = il2::Class(g_ImgCSharp, "", "s2crelic");
    s_send = il2::Method(net, "C2GSSetUpgradeRelic", 2);

    auto classFromType = (class_from_type_t)GetProcAddress(g_GameAssembly, "il2cpp_class_from_type");
    if (s_send && classFromType && il2cpp_method_get_param) {
        if (void* dictType = il2cpp_method_get_param(s_send, 0)) s_dictClass = classFromType(dictType);
    }
    s_dictCtor = il2::Method(s_dictClass, ".ctor", 0);
    s_dictSet = il2::Method(s_dictClass, "set_Item", 2);

    if (auto manager = il2::Class(g_ImgCSharp, "Relic", "RelicManager")) {
        s_equipField = il2cpp_class_get_field_from_name(manager, "m_EquipRelic");
        s_sourceField = il2cpp_class_get_field_from_name(manager, "UpgradeRelicSource");
    }

    auto relic = il2::Class(g_ImgCSharp, "", "RelicObject");
    s_relicIdOff = il2::FieldOffset(relic, "RelicID", s_relicIdOff);
    s_gradeOff = il2::FieldOffset(relic, "m_curGrade", s_gradeOff);
    s_blankOff = il2::FieldOffset(relic, "<IsBlank>k__BackingField", s_blankOff);

    s_ready = s_send && s_dictClass && s_dictCtor && s_dictSet && s_equipField && s_sourceField && relic;
    ModLog("[GFR Mod] relic: %s send=%p dict=%p ctor=%p set=%p equip=%p source=%p\n",
        s_ready ? "ready" : "DISABLED, resolution failed", s_send, s_dictClass, s_dictCtor, s_dictSet, s_equipField, s_sourceField);

    // Scrolls are enhanced on the logic side (RelicLevelLookup in godmode.cpp). The request sender
    // above never worked, so its hooks stay uninstalled.
    AddHook(hkAddRelic, &AddRelicDetour);
}
