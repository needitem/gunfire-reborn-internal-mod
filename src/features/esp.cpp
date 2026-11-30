#include "esp.h"
#include "settings.h"
#include "../core/log.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

std::vector<ESPObject> g_ESPObjects;
float g_ViewMatrix[16] = {0};
bool g_ViewMatrixValid = false;

namespace {
Il2CppMethod* g_ObjectGetNameMethod = nullptr;
bool g_ObjectGetNameMethodResolved = false;

struct FightTypeRuntime {
    bool resolvedFromGame = false;
    bool fallbackLogged = false;
    DWORD lastResolveAttemptMs = 0;
    bool hasNpcEvent = false;
    int npcEvent = 0;
    std::vector<int> rewardTypes;
    std::vector<int> serviceNpcTypes;
} g_FightTypeRuntime;

bool ContainsFightType(const std::vector<int>& values, int fightType) {
    for (int value : values) {
        if (value == fightType) return true;
    }
    return false;
}

bool TryReadFightTypeField(Il2CppClass* fightTypeClass, const char* fieldName, int* outValue) {
    if (!fightTypeClass || !fieldName || !outValue || !il2cpp_class_get_field_from_name || !il2cpp_field_static_get_value) {
        return false;
    }

    void* field = il2cpp_class_get_field_from_name(fightTypeClass, fieldName);
    if (!field) return false;

    __try {
        int value = 0;
        il2cpp_field_static_get_value(field, &value);
        *outValue = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

Il2CppClass* FindFightTypeClassByFields(Il2CppImage* imgCSharp) {
    if (!imgCSharp || !il2cpp_image_get_class_count || !il2cpp_image_get_class || !il2cpp_class_get_field_from_name) {
        return nullptr;
    }

    size_t classCount = il2cpp_image_get_class_count(imgCSharp);
    for (size_t i = 0; i < classCount; i++) {
        Il2CppClass* klass = nullptr;
        __try {
            klass = il2cpp_image_get_class(imgCSharp, i);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            klass = nullptr;
        }
        if (!klass) continue;

        // Signature field from FightType enum in current dump.
        if (il2cpp_class_get_field_from_name(klass, "NWARRIOR_NPC_EVENT")) {
            return klass;
        }
    }

    return nullptr;
}

void ResolveFightTypesFromGame() {
    if (g_FightTypeRuntime.resolvedFromGame) return;

    DWORD now = GetTickCount();
    if (g_FightTypeRuntime.lastResolveAttemptMs != 0 &&
        (now - g_FightTypeRuntime.lastResolveAttemptMs) < 2000) {
        return;
    }
    g_FightTypeRuntime.lastResolveAttemptMs = now;

    Il2CppImage* imgCSharp = FindImage("Assembly-CSharp");
    if (!imgCSharp || !il2cpp_class_from_name) {
        if (!g_FightTypeRuntime.fallbackLogged) {
            ModLog("[GFR Mod] FightType resolver: Assembly-CSharp not ready, dynamic mapping deferred\n");
            g_FightTypeRuntime.fallbackLogged = true;
        }
        return;
    }

    Il2CppClass* fightTypeClass = il2cpp_class_from_name(imgCSharp, "", "FightType");
    if (!fightTypeClass) {
        // Some dumps show this enum as ServerDefine.FightType.
        fightTypeClass = il2cpp_class_from_name(imgCSharp, "ServerDefine", "FightType");
    }
    if (!fightTypeClass) {
        // Some IL2CPP builds expose nested/qualified names in the type name field.
        fightTypeClass = il2cpp_class_from_name(imgCSharp, "", "ServerDefine.FightType");
    }
    if (!fightTypeClass) {
        fightTypeClass = FindFightTypeClassByFields(imgCSharp);
    }
    if (!fightTypeClass) {
        if (!g_FightTypeRuntime.fallbackLogged) {
            ModLog("[GFR Mod] FightType resolver: enum class not found, dynamic mapping deferred\n");
            g_FightTypeRuntime.fallbackLogged = true;
        }
        return;
    }

    g_FightTypeRuntime.hasNpcEvent = false;
    g_FightTypeRuntime.rewardTypes.clear();
    g_FightTypeRuntime.serviceNpcTypes.clear();

    int resolvedCount = 0;

    int npcEventValue = 0;
    if (TryReadFightTypeField(fightTypeClass, "NWARRIOR_NPC_EVENT", &npcEventValue)) {
        resolvedCount++;
        g_FightTypeRuntime.npcEvent = npcEventValue;
        g_FightTypeRuntime.hasNpcEvent = true;
    }

    const std::array<const char*, 12> rewardNames = {
        "NWARRIOR_NPC_ITEMBOX",
        "NWARRIOR_NPC_PASSBOX",
        "NWARRIOR_NPC_GOLDENCUP",
        "NWARRIOR_NPC_LOCKEDBOX",
        "NWARRIOR_NPC_MAGICBOX",
        "NWARRIOR_NPC_INITBOX",
        "NWARRIOR_NPC_ROOMCHALLENGE",
        "NWARRIOR_NPC_LIMITGOLDENCUP",
        "NWARRIOR_NPC_RAREGOLDENCUP",
        "NWARRIOR_NPC_EXCHANGEGOLDENCUP",
        "NWARRIOR_NPC_RELICROLLBOX",
        "NWARRIOR_NPC_RELICLOTTERY"
    };
    for (size_t i = 0; i < rewardNames.size(); i++) {
        int value = 0;
        if (TryReadFightTypeField(fightTypeClass, rewardNames[i], &value)) {
            resolvedCount++;
            g_FightTypeRuntime.rewardTypes.push_back(value);
        }
    }

    const std::array<const char*, 12> serviceNpcNames = {
        "NWARRIOR_NPC_SHOP",
        "NWARRIOR_NPC_SMITH",
        "NWARRIOR_NPC_CAMPFIRE",
        "NWARRIOR_NPC_BENEDICTION",
        "NWARRIOR_NPC_GSCASHSHOP",
        "NWARRIOR_NPC_RELIC",
        "NWARRIOR_NPC_WEAPONSTORE",
        "NWARRIOR_NPC_TASKNPC",
        "NWARRIOR_NPC_PETSHOP",
        "NWARRIOR_NPC_WANDSHOP",
        "NWARRIOR_NPC_DICESHOP",
        "NWARRIOR_NPC_S7SHOP"
    };
    for (size_t i = 0; i < serviceNpcNames.size(); i++) {
        int value = 0;
        if (TryReadFightTypeField(fightTypeClass, serviceNpcNames[i], &value)) {
            resolvedCount++;
            g_FightTypeRuntime.serviceNpcTypes.push_back(value);
        }
    }

    g_FightTypeRuntime.resolvedFromGame = (resolvedCount > 0);
    if (g_FightTypeRuntime.resolvedFromGame) {
        g_FightTypeRuntime.fallbackLogged = false;
        } else {
        if (!g_FightTypeRuntime.fallbackLogged) {
            ModLog("[GFR Mod] FightType resolver: no enum values loaded, dynamic mapping unavailable\n");
            g_FightTypeRuntime.fallbackLogged = true;
        }
    }
}

bool IsNpcFightTypeCategory(int fightType) {
    return (fightType & 0xFF000000) == 0x02000000;
}

bool IsSecretWallSid(int sid, int fightType) {
    if (!IsNpcFightTypeCategory(fightType)) return false;
    return sid >= 1015 && sid <= 1060 &&
           sid != SID_SECRET_PORTAL && sid != SID_SECRET_PORTAL_2 && sid != SID_SECRET_PORTAL_3;
}

bool IsSecretPortalSid(int sid, int fightType) {
    if (!IsNpcFightTypeCategory(fightType)) return false;
    return sid == SID_SECRET_PORTAL || sid == SID_SECRET_PORTAL_2 || sid == SID_SECRET_PORTAL_3;
}

// The entrance to a treasure room before it is opened is not an NPC but a smashable build object
// (WARRIOR_BUILD, 0x10000000): the logic's BuildSmashAction for these ids creates the hidden portal
// when the rift is broken (cl_wardata/w3001/build: SmashObstacleCreateTransfer).
// After a game update, list the current ids from a logic dump (see the top of logicmods.cpp):
//   fn.py <dir> --refs SmashObstacleCreateTransfer     -> BuildSmashAction<id> is one rift each
//   heapcode.py <dir> glob WARRIOR_BUILD               -> the build category bit
// Only cl_wardata\w3001 was loaded in the dump these came from; another game mode may keep its own
// build table under a different w<number> package.
bool IsTreasureRiftBuild(int sid, int fightType) {
    if ((fightType & 0xFF000000) != 0x10000000) return false;
    return sid == 1015 || sid == 1016 || sid == 1026 || sid == 1044 || sid == 1045;
}

bool IsRewardNpcFightType(int fightType) {
    ResolveFightTypesFromGame();
    return ContainsFightType(g_FightTypeRuntime.rewardTypes, fightType);
}

bool IsServiceNpcFightType(int fightType) {
    ResolveFightTypesFromGame();
    return ContainsFightType(g_FightTypeRuntime.serviceNpcTypes, fightType);
}

int GetNpcEventFightType() {
    ResolveFightTypesFromGame();
    return g_FightTypeRuntime.hasNpcEvent ? g_FightTypeRuntime.npcEvent : -1;
}

const char* GetTypeFallbackName(ESPType type) {
    switch (type) {
    case ESPType::SecretWall: return "\xEB\xB9\x84\xEB\xB0\x80\xEB\xB0\xA9";
    case ESPType::SecretPortal: return "\xEB\xB9\x84\xEB\xB0\x80\xEB\xB0\xA9\x20\xED\x8F\xAC\xED\x83\x88";
    case ESPType::TreasureBox: return "\xEB\xB3\xB4\xEB\xAC\xBC\xEC\x83\x81\xEC\x9E\x90";
    case ESPType::EventBox: return "\xEC\x9D\xB4\xEB\xB2\xA4\xED\x8A\xB8";
    case ESPType::NPC: return "\x4E\x50\x43";
    case ESPType::Unknown: return "\xEC\x98\xA4\xEB\xB8\x8C\xEC\xA0\x9D\xED\x8A\xB8";
    default: return "\xEC\x98\xA4\xEB\xB8\x8C\xEC\xA0\x9D\xED\x8A\xB8";
    }
}

bool IsNumericLikeName(const char* text) {
    if (!text || !text[0]) return true;

    // If name is like "12345" or "12345(Clone)" treat as non-meaningful.
    char buf[128];
    strncpy_s(buf, sizeof(buf), text, _TRUNCATE);
    char* clonePos = strstr(buf, "(Clone)");
    if (clonePos) {
        *clonePos = '\0';
    }

    bool hasDigit = false;
    for (int i = 0; buf[i]; i++) {
        char c = buf[i];
        if (c >= '0' && c <= '9') {
            hasDigit = true;
            continue;
        }
        if (c == ' ' || c == '_' || c == '-' || c == '.') {
            continue;
        }
        return false;
    }
    return hasDigit;
}

void ResolveObjectGetNameMethod() {
    if (g_ObjectGetNameMethodResolved) return;
    g_ObjectGetNameMethodResolved = true;

    if (!il2cpp_class_from_name || !il2cpp_class_get_method_from_name) return;

    Il2CppImage* imgCore = FindImage("UnityEngine.CoreModule");
    if (!imgCore) return;

    Il2CppClass* objectClass = il2cpp_class_from_name(imgCore, "UnityEngine", "Object");
    if (!objectClass) return;

    g_ObjectGetNameMethod = il2cpp_class_get_method_from_name(objectClass, "get_name", 0);
}

bool TryIl2CppStringToAnsi(Il2CppObject* strObj, char* outBuf, size_t outBufSize) {
    if (!strObj || !outBuf || outBufSize < 2) return false;
    outBuf[0] = '\0';

    __try {
        // IL2CPP String layout: [object header 0x10] [int32 length @ 0x10] [wchar_t[] chars @ 0x14]
        int len = *(int*)((char*)strObj + 0x10);
        if (len <= 0) return false;
        wchar_t* chars = (wchar_t*)((char*)strObj + 0x14);

        int maxChars = (int)outBufSize - 1;
        if (len > maxChars) len = maxChars;

        for (int i = 0; i < len; i++) {
            wchar_t wc = chars[i];
            if (wc >= 32 && wc <= 126) {
                outBuf[i] = (char)wc;
            } else if (wc == 9 || wc == 10 || wc == 13) {
                outBuf[i] = ' ';
            } else {
                outBuf[i] = '?';
            }
        }
        outBuf[len] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBuf[0] = '\0';
        return false;
    }
}

struct NameOffsets {
    bool resolved = false;
    int npcCom = 0xd0;
    int modelData = 0x40;
    int name = 0x10;
} s_nameOff;

// The model table holds the developers' Chinese name; it is also the key of the language table.
Il2CppObject* ReadTableName(Il2CppObject* playerObj) {
    if (!s_nameOff.resolved) {
        s_nameOff.resolved = true;
        s_nameOff.npcCom = il2::FieldOffset(il2::Class(g_ImgCSharp, "", "NewPlayerObject"), "NPCOPCom", s_nameOff.npcCom);
        s_nameOff.modelData = il2::FieldOffset(il2::Class(g_ImgCSharp, "OCNpc", "OCNpcBase"), "MonsterModelData", s_nameOff.modelData);
        s_nameOff.name = il2::FieldOffset(il2::Class(g_ImgCSharp, "DataHelper", "modeldataclass"), "Name", s_nameOff.name);
    }
    __try {
        auto npcCom = *(char**)((char*)playerObj + s_nameOff.npcCom);
        if (!npcCom) return nullptr;
        auto modelData = *(char**)(npcCom + s_nameOff.modelData);
        if (!modelData) return nullptr;
        return *(Il2CppObject**)(modelData + s_nameOff.name);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// The model table marks secret-room objects with the word for "hidden".
bool HasHiddenName(Il2CppObject* playerObj) {
    Il2CppObject* str = ReadTableName(playerObj);
    __try {
        if (!str) return false;
        int len = *(int*)((char*)str + 0x10);
        if (len < 2 || len > 64) return false;
        const wchar_t* chars = (const wchar_t*)((char*)str + 0x14);
        for (int i = 0; i + 1 < len; i++) {
            if (chars[i] == 0x9690 && chars[i + 1] == 0x85CF) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

bool StringToUtf8(Il2CppObject* str, char* utf8, int size) {
    __try {
        if (!str) return false;
        int len = *(int*)((char*)str + 0x10);
        if (len <= 0 || len > 64) return false;
        int written = WideCharToMultiByte(CP_UTF8, 0, (wchar_t*)((char*)str + 0x14), len, utf8, size - 1, nullptr, nullptr);
        if (written <= 0) return false;
        utf8[written] = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct Translator {
    bool resolved = false;
    Il2CppMethod* instance = nullptr;
    Il2CppMethod* fromChinese = nullptr;
} s_translator;

// The game keeps its texts keyed by the Chinese original; this is the lookup its own UI uses.
Il2CppObject* Translate(Il2CppObject* text) {
    if (!s_translator.resolved) {
        s_translator.resolved = true;
        auto data = il2::Class(g_ImgCSharp, "DataHelper", "MultilanguageData");
        s_translator.instance = il2::Method(data, "get_Instance", 0);
        s_translator.fromChinese = il2::Method(data, "GetCurTextForChinese", 1);
    }
    if (!s_translator.instance || !s_translator.fromChinese) return text;
    auto data = il2::Invoke(s_translator.instance, nullptr);
    if (!data) return text;
    void* args[] = { text };
    auto result = il2::Invoke(s_translator.fromChinese, data, args);
    return result ? result : text;
}

// True when the text still holds Chinese ideographs and no Hangul, i.e. no translation was found.
bool IsUntranslated(Il2CppObject* str) {
    __try {
        if (!str) return true;
        int len = *(int*)((char*)str + 0x10);
        if (len <= 0 || len > 64) return true;
        const wchar_t* chars = (const wchar_t*)((char*)str + 0x14);
        bool ideograph = false;
        for (int i = 0; i < len; i++) {
            if (chars[i] >= 0xAC00 && chars[i] <= 0xD7A3) return false;
            ideograph |= chars[i] >= 0x4E00 && chars[i] <= 0x9FFF;
        }
        return ideograph;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

bool ReadGameName(Il2CppObject* playerObj, char* utf8, int size) {
    Il2CppObject* raw = ReadTableName(playerObj);
    if (!raw) return false;
    Il2CppObject* shown = Translate(raw);
    if (IsUntranslated(shown)) return false;
    if (!StringToUtf8(shown, utf8, size)) return false;
    // Translated texts can carry TextMeshPro markup such as <font=...>.
    char* write = utf8;
    bool inTag = false;
    for (const char* read = utf8; *read; read++) {
        if (*read == '<') inTag = true;
        else if (*read == '>' && inTag) inTag = false;
        else if (!inTag) *write++ = *read;
    }
    *write = 0;
    return write != utf8;
}

// answered is false when the game could not be asked, so the caller retries instead of caching.
std::string BuildESPName(Il2CppObject* playerObj, Il2CppObject* obj, ESPType type, bool& answered) {
    answered = false;
    char gameName[256];
    if (ReadGameName(playerObj, gameName, sizeof(gameName))) {
        answered = true;
        return gameName;
    }
    // Prefab names are developer identifiers, so an untranslated object shows its category instead.
    answered = true;
    return GetTypeFallbackName(type);
}
} // namespace

bool GetViewProjection(float out[16]) {
    AcquireSRWLockShared(&g_MatrixLock);
    bool valid = g_ViewMatrixValid;
    if (valid) memcpy(out, g_ViewMatrix, sizeof(g_ViewMatrix));
    ReleaseSRWLockShared(&g_MatrixLock);
    return valid;
}

bool ProjectToScreen(const float* m, const Vector3& worldPos, Vector3& screenPos, int screenWidth, int screenHeight) {
    float clipX = worldPos.x * m[0] + worldPos.y * m[4] + worldPos.z * m[8] + m[12];
    float clipY = worldPos.x * m[1] + worldPos.y * m[5] + worldPos.z * m[9] + m[13];
    float clipW = worldPos.x * m[3] + worldPos.y * m[7] + worldPos.z * m[11] + m[15];

    if (clipW < 0.1f) return false;
    
    float ndcX = clipX / clipW;
    float ndcY = clipY / clipW;
    
    screenPos.x = (screenWidth * 0.5f) * (1.0f + ndcX);
    screenPos.y = (screenHeight * 0.5f) * (1.0f - ndcY);
    screenPos.z = clipW;
    
    return true;
}

void MultiplyMatrix(const float* a, const float* b, float* result) {
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            result[i * 4 + j] = 
                a[i * 4 + 0] * b[0 * 4 + j] +
                a[i * 4 + 1] * b[1 * 4 + j] +
                a[i * 4 + 2] * b[2 * 4 + j] +
                a[i * 4 + 3] * b[3 * 4 + j];
        }
    }
}

void UpdateViewMatrix() {
    // Only the overlay projects with this matrix.
    if (!g_ESPEnabled) {
        if (g_ViewMatrixValid) {
            AcquireSRWLockExclusive(&g_MatrixLock);
            g_ViewMatrixValid = false;
            ReleaseSRWLockExclusive(&g_MatrixLock);
        }
        return;
    }

    if (!g_GetMainCameraComDirect || !g_GetWorldToCameraMatrix || !g_GetProjectionMatrix) {
        AcquireSRWLockExclusive(&g_MatrixLock);
        g_ViewMatrixValid = false;
        ReleaseSRWLockExclusive(&g_MatrixLock);
        return;
    }

    void* camera = g_GetMainCameraComDirect();
    if (!camera) {
        AcquireSRWLockExclusive(&g_MatrixLock);
        g_ViewMatrixValid = false;
        ReleaseSRWLockExclusive(&g_MatrixLock);
        return;
    }

    Matrix4x4 viewMatrix = {0}, projMatrix = {0};

    __try {
        g_GetWorldToCameraMatrix(camera, &viewMatrix);
        g_GetProjectionMatrix(camera, &projMatrix);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        AcquireSRWLockExclusive(&g_MatrixLock);
        g_ViewMatrixValid = false;
        ReleaseSRWLockExclusive(&g_MatrixLock);
        return;
    }

    float vpMatrix[16];
    MultiplyMatrix(viewMatrix.m, projMatrix.m, vpMatrix);
    
    AcquireSRWLockExclusive(&g_MatrixLock);
    memcpy(g_ViewMatrix, vpMatrix, sizeof(g_ViewMatrix));
    g_ViewMatrixValid = true;
    ReleaseSRWLockExclusive(&g_MatrixLock);
}

DWORD s_lastValidMainCtrl = 0;

namespace {
}

namespace {
// The tracked objects are static scenery, so the dictionary scan runs far below the tick rate.
constexpr DWORD kScanIntervalMs = 100;
DWORD s_lastScan = 0;
bool s_scanPaused = false;

// Names resolved by the previous scan. An entry lives only while its object keeps showing up, so a
// reused address cannot inherit a stale name for long.
struct NameEntry {
    void* trans;
    int sid;
    int fightType;
    ESPType type;
    std::string name;
};
std::vector<NameEntry> s_names;
std::vector<NameEntry> s_nextNames;

const std::string* FindCachedName(void* trans, int sid, int fightType, ESPType type) {
    for (const auto& e : s_names) {
        if (e.trans == trans && e.sid == sid && e.fightType == fightType && e.type == type) return &e.name;
    }
    return nullptr;
}
}

int GetScanCapacity(Il2CppObject* entries, int dictCount) {
    __try {
        int capacity = *(int*)((char*)entries + 0x18);
        if (capacity > 0 && capacity <= 2000) return capacity < 500 ? capacity : 500;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    int fallback = dictCount + 50;
    return fallback < 500 ? fallback : 500;
}

void UpdateESPObjects() {
    if (!g_PlayerDictField || !g_MainCtrlField || !g_GetPositionInjected) {
        return;
    }

    // The list is only read by the overlay and by the menu's object counter.
    DWORD scanNow = GetTickCount();
    if (!g_ESPEnabled && !g_MenuVisible) {
        if (!s_scanPaused) {
            s_scanPaused = true;
            s_names.clear();
            AcquireSRWLockExclusive(&g_ESPLock);
            g_ESPObjects.clear();
            ReleaseSRWLockExclusive(&g_ESPLock);
        }
        return;
    }
    if (s_scanPaused) {
        s_scanPaused = false;
    } else if (scanNow - s_lastScan < kScanIntervalMs) {
        return;
    }
    s_lastScan = scanNow;

    int mainCtrl = 0;
    il2cpp_field_static_get_value(g_MainCtrlField, &mainCtrl);
    if (mainCtrl == 0) {
        DWORD now = GetTickCount();
        if (s_lastValidMainCtrl != 0 && (now - s_lastValidMainCtrl) > 500) {
            AcquireSRWLockExclusive(&g_ESPLock);
            g_ESPObjects.clear();
            ReleaseSRWLockExclusive(&g_ESPLock);
            s_names.clear();
            s_lastValidMainCtrl = 0;
        }
        return;
    }
    s_lastValidMainCtrl = GetTickCount();

    Il2CppObject* playerDict = nullptr;
    il2cpp_field_static_get_value(g_PlayerDictField, &playerDict);
    if (!playerDict) {
        AcquireSRWLockExclusive(&g_ESPLock);
        g_ESPObjects.clear();
        ReleaseSRWLockExclusive(&g_ESPLock);
        s_names.clear();
        return;
    }

    auto entries = *(Il2CppObject**)((char*)playerDict + 0x18);
    int dictCount = *(int*)((char*)playerDict + 0x20);
    if (!entries || dictCount <= 0 || dictCount > 2000) {
        AcquireSRWLockExclusive(&g_ESPLock);
        g_ESPObjects.clear();
        ReleaseSRWLockExclusive(&g_ESPLock);
        s_names.clear();
        return;
    }

    int scanCount = GetScanCapacity(entries, dictCount);

    std::vector<ESPObject> newObjects;
    newObjects.reserve(s_names.size() + 8);
    s_nextNames.clear();
    Vector3 playerPos = {0, 0, 0};
    for (int i = 0; i < scanCount; i++) {
        char* entryBase = (char*)entries + 0x20 + i * 24;
        int hashCode = *(int*)entryBase;
        if (hashCode < 0) continue;

        int key = *(int*)(entryBase + 0x8);
        if (key != mainCtrl) continue;

        auto playerObj = *(Il2CppObject**)(entryBase + 0x10);
        if (!playerObj) continue;

        auto playerTrans = *(Il2CppObject**)((char*)playerObj + g_Off.gameTrans);
        if (playerTrans) {
            g_GetPositionInjected(playerTrans, &playerPos);
        }
        break;
    }

    for (int i = 0; i < scanCount; i++) {
        char* entryBase = (char*)entries + 0x20 + i * 24;
        int hashCode = *(int*)entryBase;
        if (hashCode < 0) continue;

        auto playerObj = *(Il2CppObject**)(entryBase + 0x10);
        if (!playerObj) continue;

        int fightType = *(int*)((char*)playerObj + g_Off.fightType);
        int sid = *(int*)((char*)playerObj + g_Off.sid);

        bool isRift = IsTreasureRiftBuild(sid, fightType);
        if (!isRift && !IsNpcFightTypeCategory(fightType)) continue;

        bool hidden = !isRift && HasHiddenName(playerObj);
        bool isSecretPortal = !isRift && IsSecretPortalSid(sid, fightType) && hidden;
        bool isSecretWall = isRift || (hidden && !isSecretPortal);
        bool isTreasureBox = !isRift && IsRewardNpcFightType(fightType);
        bool isEventBox = !isRift && (fightType == GetNpcEventFightType());
        bool isGenericNpc = !isRift && g_ShowNPCESP && IsServiceNpcFightType(fightType);

        auto gameTrans = *(Il2CppObject**)((char*)playerObj + g_Off.gameTrans);
        if (!gameTrans) continue;

        ESPType type;
        if (isSecretWall) type = ESPType::SecretWall;
        else if (isSecretPortal) type = ESPType::SecretPortal;
        else if (isTreasureBox) type = ESPType::TreasureBox;
        else if (isEventBox) type = ESPType::EventBox;
        else if (isGenericNpc) type = ESPType::NPC;
        else {
            type = ESPType::Unknown;
        }

        if (type == ESPType::Unknown && !g_ShowNPCESP) continue;
        if ((type == ESPType::SecretWall || type == ESPType::SecretPortal) && !g_ESPSecretRoom) continue;
        if (type == ESPType::TreasureBox && !g_ESPTreasureBox) continue;
        if (type == ESPType::EventBox && !g_ESPEventBox) continue;

        Vector3 pos;
        g_GetPositionInjected(gameTrans, &pos);

        ESPObject obj;
        obj.worldPos = pos;
        obj.type = type;
        if (isRift) {
            // A build object has no NPC table entry to take a name from.
            obj.displayName = "\xEB\xB3\xB4\xEB\xAC\xBC\xEB\xB0\xA9\x20\xEA\xB7\xA0\xEC\x97\xB4";
        } else if (const std::string* cached = FindCachedName(gameTrans, sid, fightType, type)) {
            obj.displayName = *cached;
            s_nextNames.push_back({ gameTrans, sid, fightType, type, *cached });
        } else {
            bool answered = false;
            obj.displayName = BuildESPName(playerObj, gameTrans, type, answered);
            if (answered) s_nextNames.push_back({ gameTrans, sid, fightType, type, obj.displayName });
        }

        float dx = pos.x - playerPos.x;
        float dy = pos.y - playerPos.y;
        float dz = pos.z - playerPos.z;
        obj.distance = sqrtf(dx*dx + dy*dy + dz*dz);

        newObjects.push_back(std::move(obj));
    }
    s_names.swap(s_nextNames);

    AcquireSRWLockExclusive(&g_ESPLock);
    g_ESPObjects = std::move(newObjects);
    ReleaseSRWLockExclusive(&g_ESPLock);
}
