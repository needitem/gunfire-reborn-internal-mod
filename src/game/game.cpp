#include "game.h"
#include "../features/norecoil.h"
#include "../features/aimbot.h"
#include "../features/settings.h"
#include <cstdio>

extern void ModLog(const char* fmt, ...);

// Helper: resolve a method's native pointer via IL2CPP API
// MethodInfo struct has methodPointer as its first field (offset 0)
static void* ResolveMethodPtr(Il2CppImage* img, const char* ns, const char* className, const char* methodName, int paramCount) {
    if (!img) {
        ModLog("[GFR Mod] Image null for %s.%s\n", ns, className);
        return nullptr;
    }
    auto klass = il2cpp_class_from_name(img, ns, className);
    if (!klass) {
        ModLog("[GFR Mod] Class not found: %s.%s\n", ns, className);
        return nullptr;
    }
    auto method = il2cpp_class_get_method_from_name(klass, methodName, paramCount);
    if (!method) {
        ModLog("[GFR Mod] Method not found: %s.%s.%s(%d)\n", ns, className, methodName, paramCount);
        return nullptr;
    }
    // Try il2cpp_method_get_pointer first, fallback to reading MethodInfo.methodPointer directly
    void* ptr = nullptr;
    if (il2cpp_method_get_pointer) {
        ptr = il2cpp_method_get_pointer(method);
    }
    if (!ptr) {
        // MethodInfo.methodPointer is at offset 0
        ptr = *(void**)method;
    }
    if (!ptr) {
        ModLog("[GFR Mod] Failed to get pointer: %s.%s.%s\n", ns, className, methodName);
    }
    return ptr;
}

// Cached methods
Il2CppMethod* g_GetMonsters = nullptr;
Il2CppMethod* g_GetPlayer = nullptr;
Il2CppMethod* g_GetMaxBullet = nullptr;
Il2CppMethod* g_GetCurBullet = nullptr;
Il2CppMethod* g_SetCurBullet = nullptr;
Il2CppMethod* g_SetClientCurBullet = nullptr;
Il2CppMethod* g_GetMaxPFBullet = nullptr;
Il2CppMethod* g_GetCurPFBullet = nullptr;
Il2CppMethod* g_SetCurPFBullet = nullptr;
Il2CppMethod* g_GetSpeed = nullptr;
Il2CppMethod* g_SetSpeed = nullptr;
Il2CppMethod* g_GetJumpHeight = nullptr;
Il2CppMethod* g_SetJumpHeight = nullptr;
Il2CppMethod* g_OneGPU = nullptr;
Il2CppMethod* g_StartGPU = nullptr;
Il2CppMethod* g_GetWeakTrans = nullptr;
Il2CppMethod* g_GetPosition = nullptr;
Il2CppMethod* g_GetTransform = nullptr;
Il2CppMethod* g_GetForward = nullptr;
Il2CppMethod* g_GetMainCameraCom = nullptr;
Il2CppMethod* g_ListGetCount = nullptr;
Il2CppMethod* g_ListGetItem = nullptr;
Il2CppMethod* g_SetNoCostBullet = nullptr;

// Cached classes/fields
Il2CppClass* g_NewPlayerManager = nullptr;
Il2CppClass* g_NewItemProp = nullptr;
Il2CppClass* g_PlayerProp = nullptr;
Il2CppClass* g_DropManager = nullptr;
Il2CppClass* g_OCBodyPart = nullptr;
Il2CppClass* g_GMStateManager = nullptr;
void* g_MainCtrlField = nullptr;
void* g_PlayerDictField = nullptr;

// Direct function pointers
GetPositionInjected_t g_GetPositionInjected = nullptr;
SetPositionInjected_t g_SetPositionInjected = nullptr;
GetMatrix_t g_GetWorldToCameraMatrix = nullptr;
GetMatrix_t g_GetProjectionMatrix = nullptr;
GetMainCameraComDirect_t g_GetMainCameraComDirect = nullptr;
GetWarCash_t g_GetWarCash = nullptr;
SetWarCash_t g_SetWarCash = nullptr;
GetPlayerProp_t g_GetPlayerPropFunc = nullptr;

// Godmode hook addresses
void* g_IsIgnoredamageAddr = nullptr;
void* g_SetHPAddr = nullptr;
void* g_SetShieldAddr = nullptr;
void* g_SetArmorAddr = nullptr;
void* g_SkillCDIsZeroAddr = nullptr;
void* g_PropChangeAddr = nullptr;
void* g_GetSkillReadyAddr = nullptr;
void* g_HeroShiftReadyAddr = nullptr;
void* g_HeroSkillReadyAddr = nullptr;

// Godmode methods (used by TickGodmode and PropChange hook)
Il2CppMethod* g_GetMaxHP = nullptr;
Il2CppMethod* g_SetHP = nullptr;
Il2CppMethod* g_GetMaxShield = nullptr;
Il2CppMethod* g_SetShield = nullptr;
Il2CppMethod* g_GetMaxArmor = nullptr;
Il2CppMethod* g_SetArmor = nullptr;
static Il2CppMethod* g_SetNoCostBulletMethod = nullptr;
static Il2CppMethod* g_SetNocdMethod = nullptr;
static Il2CppMethod* g_SetInvincible = nullptr;
static Il2CppMethod* g_CoolDownClearAll = nullptr;
static Il2CppMethod* g_CoolDownGetInstance = nullptr;
static Il2CppClass* g_NewPlayerObject = nullptr;
static Il2CppMethod* g_SetDebugStatus = nullptr;
static Il2CppMethod* g_GetDebugStatus = nullptr;

// DebugState enum values (read at runtime from il2cpp metadata)
static int g_DebugNopfcd = 0;
static int g_DebugNodie = 0;
static int g_DebugNocostbullet = 0;
static int g_DebugWudi = 0;
static int g_DebugAllFlags = 0;
static bool g_DebugEnumResolved = false;

// ========== COMPREHENSIVE METADATA DUMPER ==========
// Dumps ALL classes, methods, and fields from Assembly-CSharp to a file

static void DumpClassToFile(FILE* f, Il2CppClass* klass, int depth) {
    if (!klass || !f) return;

    const char* className = il2cpp_class_get_name ? il2cpp_class_get_name(klass) : "???";
    const char* ns = il2cpp_class_get_namespace ? il2cpp_class_get_namespace(klass) : "";

    // Print class header with namespace
    if (ns && ns[0])
        fprintf(f, "%*sclass %s.%s", depth * 2, "", ns, className);
    else
        fprintf(f, "%*sclass %s", depth * 2, "", className);

    // Print parent class
    if (il2cpp_class_get_parent) {
        Il2CppClass* parent = il2cpp_class_get_parent(klass);
        if (parent && parent != klass) {
            const char* parentName = il2cpp_class_get_name ? il2cpp_class_get_name(parent) : "???";
            fprintf(f, " : %s", parentName);
        }
    }
    fprintf(f, " {\n");

    // Dump fields
    if (il2cpp_class_get_fields && il2cpp_field_get_name) {
        void* fiter = nullptr;
        void* field;
        while ((field = il2cpp_class_get_fields(klass, &fiter)) != nullptr) {
            const char* fname = il2cpp_field_get_name(field);
            if (!fname) continue;
            const char* ftypeName = "?";
            if (il2cpp_field_get_type && il2cpp_type_get_name) {
                void* ftype = il2cpp_field_get_type(field);
                if (ftype) {
                    const char* tn = il2cpp_type_get_name(ftype);
                    if (tn) ftypeName = tn;
                }
            }
            size_t offset = il2cpp_field_get_offset ? il2cpp_field_get_offset(field) : 0;
            fprintf(f, "%*s  [0x%zx] %s %s;\n", depth * 2, "", offset, ftypeName, fname);
        }
    }

    // Dump methods
    if (il2cpp_class_get_methods && il2cpp_method_get_name) {
        void* miter = nullptr;
        void* method;
        while ((method = il2cpp_class_get_methods(klass, &miter)) != nullptr) {
            const char* mname = il2cpp_method_get_name(method);
            if (!mname) continue;

            // Return type
            const char* retTypeName = "void";
            if (il2cpp_method_get_return_type && il2cpp_type_get_name) {
                void* retType = il2cpp_method_get_return_type(method);
                if (retType) {
                    const char* rtn = il2cpp_type_get_name(retType);
                    if (rtn) retTypeName = rtn;
                }
            }

            int paramCount = il2cpp_method_get_param_count ? il2cpp_method_get_param_count(method) : 0;

            // Method pointer
            void* ptr = nullptr;
            if (il2cpp_method_get_pointer) ptr = il2cpp_method_get_pointer((Il2CppMethod*)method);
            if (!ptr) ptr = *(void**)method;

            fprintf(f, "%*s  %s %s(", depth * 2, "", retTypeName, mname);

            // Parameter types
            if (il2cpp_method_get_param && il2cpp_type_get_name && paramCount > 0) {
                for (int p = 0; p < paramCount; p++) {
                    void* paramType = il2cpp_method_get_param(method, p);
                    const char* ptn = "?";
                    if (paramType) {
                        const char* tn = il2cpp_type_get_name(paramType);
                        if (tn) ptn = tn;
                    }
                    if (p > 0) fprintf(f, ", ");
                    fprintf(f, "%s", ptn);
                }
            } else if (paramCount > 0) {
                fprintf(f, "%d params", paramCount);
            }

            fprintf(f, ") // RVA: 0x%llx\n", ptr ? (unsigned long long)((uintptr_t)ptr - (uintptr_t)g_GameAssembly) : 0ULL);
        }
    }

    fprintf(f, "%*s}\n\n", depth * 2, "");
}

static void DumpAllMetadata() {
    if (!il2cpp_image_get_class_count || !il2cpp_image_get_class) {
        printf("[GFR Mod] Metadata dump: missing il2cpp_image_get_class_count/get_class APIs\n");
        return;
    }

    auto imgCSharp = FindImage("Assembly-CSharp");
    if (!imgCSharp) {
        printf("[GFR Mod] Metadata dump: Assembly-CSharp not found\n");
        return;
    }

    // Write dump to game directory
    const char* dumpPath = "gfr_metadata_dump.txt";
    FILE* f = fopen(dumpPath, "w");
    if (!f) {
        // Try desktop
        dumpPath = "C:\\Users\\th072\\Desktop\\gfr_metadata_dump.txt";
        f = fopen(dumpPath, "w");
    }
    if (!f) {
        printf("[GFR Mod] Metadata dump: failed to open output file\n");
        return;
    }

    size_t classCount = il2cpp_image_get_class_count(imgCSharp);
    printf("[GFR Mod] Metadata dump: %zu classes in Assembly-CSharp\n", classCount);
    fprintf(f, "// GFR Metadata Dump - Assembly-CSharp\n");
    fprintf(f, "// Total classes: %zu\n\n", classCount);

    for (size_t i = 0; i < classCount; i++) {
        __try {
            Il2CppClass* klass = il2cpp_image_get_class(imgCSharp, i);
            if (!klass) continue;
            DumpClassToFile(f, klass, 0);
        } __except(EXCEPTION_EXECUTE_HANDLER) {
            fprintf(f, "// [ERROR] Exception dumping class index %zu\n\n", i);
        }
    }

    fclose(f);
    printf("[GFR Mod] Metadata dump complete: %s (%zu classes)\n", dumpPath, classCount);
}

bool InitGame() {
    auto imgCSharp = FindImage("Assembly-CSharp");
    auto imgCore = FindImage("UnityEngine.CoreModule");
    if (!imgCSharp || !imgCore) {
        ModLog("[GFR Mod] InitGame: CRITICAL images not found CSharp=%p Core=%p\n", imgCSharp, imgCore);
        return false;
    }
    ModLog("[GFR Mod] InitGame: found %zu assemblies\n", (size_t)0);
    ModLog("[GFR Mod] InitGame: images OK CSharp=%p Core=%p\n", imgCSharp, imgCore);

    g_NewPlayerManager = il2cpp_class_from_name(imgCSharp, "", "NewPlayerManager");
    g_NewItemProp = il2cpp_class_from_name(imgCSharp, "", "NewItemProp");
    g_PlayerProp = il2cpp_class_from_name(imgCSharp, "", "PlayerProp");
    g_DropManager = il2cpp_class_from_name(imgCSharp, "", "DropManager");
    g_OCBodyPart = il2cpp_class_from_name(imgCSharp, "", "OCBodyPart");
    auto Transform = il2cpp_class_from_name(imgCore, "UnityEngine", "Transform");

    ModLog("[GFR Mod] Classes: NPM=%p NIP=%p PP=%p DM=%p OCB=%p Tr=%p\n",
        (void*)g_NewPlayerManager, (void*)g_NewItemProp, (void*)g_PlayerProp,
        (void*)g_DropManager, (void*)g_OCBodyPart, (void*)Transform);
    if (!g_NewPlayerManager) {
        ModLog("[GFR Mod] InitGame: NewPlayerManager not found!\n");
        return false;
    }

    g_GetMonsters = il2cpp_class_get_method_from_name(g_NewPlayerManager, "GetMonsters", 0);
    g_GetPlayer = il2cpp_class_get_method_from_name(g_NewPlayerManager, "GetPlayer", 1);

    if (g_NewItemProp) {
        g_GetMaxBullet = il2cpp_class_get_method_from_name(g_NewItemProp, "get_MaxBullet", 0);
        g_GetCurBullet = il2cpp_class_get_method_from_name(g_NewItemProp, "get_CurBullet", 0);
        g_SetCurBullet = il2cpp_class_get_method_from_name(g_NewItemProp, "set_CurBullet", 1);
        g_SetClientCurBullet = il2cpp_class_get_method_from_name(g_NewItemProp, "set_ClientCurBullet", 1);
        g_GetMaxPFBullet = il2cpp_class_get_method_from_name(g_NewItemProp, "get_MaxPFBullet", 0);
        g_GetCurPFBullet = il2cpp_class_get_method_from_name(g_NewItemProp, "get_CurPFBullet", 0);
        g_SetCurPFBullet = il2cpp_class_get_method_from_name(g_NewItemProp, "set_CurPFBullet", 1);
    }

    if (g_PlayerProp) {
        g_GetSpeed = il2cpp_class_get_method_from_name(g_PlayerProp, "get_Speed", 0);
        g_SetSpeed = il2cpp_class_get_method_from_name(g_PlayerProp, "set_Speed", 1);
        g_GetJumpHeight = il2cpp_class_get_method_from_name(g_PlayerProp, "get_JumpHeight", 0);
        g_SetJumpHeight = il2cpp_class_get_method_from_name(g_PlayerProp, "set_JumpHeight", 1);
    }

    if (g_DropManager) {
        g_OneGPU = il2cpp_class_get_method_from_name(g_DropManager, "OneGPU", 0);
        g_StartGPU = il2cpp_class_get_method_from_name(g_DropManager, "StartGPU", 1);
    }

    if (g_OCBodyPart) {
        g_GetWeakTrans = il2cpp_class_get_method_from_name(g_OCBodyPart, "GetWeakTrans", 1);
        if (!g_GetWeakTrans && il2cpp_class_get_methods && il2cpp_method_get_name && il2cpp_method_get_param_count) {
            ModLog("[GFR Mod] GetWeakTrans: class_get_method_from_name failed, enumerating methods...\n");
            void* miter = nullptr;
            void* method;
            while ((method = il2cpp_class_get_methods(g_OCBodyPart, &miter)) != nullptr) {
                const char* mname = il2cpp_method_get_name(method);
                if (mname && strcmp(mname, "GetWeakTrans") == 0) {
                    int pc = il2cpp_method_get_param_count(method);
                    ModLog("[GFR Mod] Found OCBodyPart.GetWeakTrans with %d params\n", pc);
                    if (pc == 1) {
                        g_GetWeakTrans = (Il2CppMethod*)method;
                        break;
                    }
                }
            }
            if (!g_GetWeakTrans) {
                Il2CppClass* parent = il2cpp_class_get_parent ? il2cpp_class_get_parent(g_OCBodyPart) : nullptr;
                while (parent && !g_GetWeakTrans) {
                    const char* pname = il2cpp_class_get_name ? il2cpp_class_get_name(parent) : "?";
                    ModLog("[GFR Mod] Searching parent class: %s\n", pname);
                    miter = nullptr;
                    while ((method = il2cpp_class_get_methods(parent, &miter)) != nullptr) {
                        const char* mname = il2cpp_method_get_name(method);
                        if (mname && strcmp(mname, "GetWeakTrans") == 0 && il2cpp_method_get_param_count(method) == 1) {
                            g_GetWeakTrans = (Il2CppMethod*)method;
                            ModLog("[GFR Mod] Found GetWeakTrans on parent %s\n", pname);
                            break;
                        }
                    }
                    parent = il2cpp_class_get_parent(parent);
                }
            }
        }
        ModLog("[GFR Mod] GetWeakTrans final: %p\n", (void*)g_GetWeakTrans);
    }

    if (Transform) {
        g_GetPosition = il2cpp_class_get_method_from_name(Transform, "get_position", 0);
        g_GetForward = il2cpp_class_get_method_from_name(Transform, "get_forward", 0);
    }

    auto Component = il2cpp_class_from_name(imgCore, "UnityEngine", "Component");
    if (Component) {
        g_GetTransform = il2cpp_class_get_method_from_name(Component, "get_transform", 0);
    }

    auto CameraManager = il2cpp_class_from_name(imgCSharp, "", "CameraManager");
    if (CameraManager) {
        g_GetMainCameraCom = il2cpp_class_get_method_from_name(CameraManager, "get_MainCameraCom", 0);
    }

    if (il2cpp_class_get_field_from_name && g_NewPlayerManager) {
        g_MainCtrlField = il2cpp_class_get_field_from_name(g_NewPlayerManager, "MainCtrl");
        g_PlayerDictField = il2cpp_class_get_field_from_name(g_NewPlayerManager, "PlayerDict");
    }

    g_GMStateManager = il2cpp_class_from_name(imgCSharp, "", "GMStateManager");
    if (g_GMStateManager) {
        g_SetNoCostBulletMethod = il2cpp_class_get_method_from_name(g_GMStateManager, "SetNoCostBullet", 1);
        g_SetNocdMethod = il2cpp_class_get_method_from_name(g_GMStateManager, "SetNocd", 1);
        ModLog("[GFR Mod] GMState: SetNoCostBullet=%p SetNocd=%p\n", (void*)g_SetNoCostBulletMethod, (void*)g_SetNocdMethod);
    }

    g_NewPlayerObject = il2cpp_class_from_name(imgCSharp, "", "NewPlayerObject");
    if (g_NewPlayerObject) {
        g_SetInvincible = il2cpp_class_get_method_from_name(g_NewPlayerObject, "SetInvincible", 1);
        g_IsIgnoredamageAddr = ResolveMethodPtr(imgCSharp, "", "NewPlayerObject", "IsIgnoredamage", 0);
        ModLog("[GFR Mod] NewPlayerObject: SetInvincible=%p IsIgnoredamage=%p\n", (void*)g_SetInvincible, g_IsIgnoredamageAddr);
    }
    // Godmode hooks: prevent HP/Shield/Armor decrease
    g_SetHPAddr = ResolveMethodPtr(imgCSharp, "", "PlayerProp", "set_HP", 1);
    g_SetShieldAddr = ResolveMethodPtr(imgCSharp, "", "PlayerProp", "set_Shield", 1);
    g_SetArmorAddr = ResolveMethodPtr(imgCSharp, "", "PlayerProp", "set_Armor", 1);
    ModLog("[GFR Mod] Godmode hooks: set_HP=%p set_Shield=%p set_Armor=%p\n", g_SetHPAddr, g_SetShieldAddr, g_SetArmorAddr);

    // No cooldown: hook SkillCDIsZero to always return true
    g_SkillCDIsZeroAddr = ResolveMethodPtr(imgCSharp, "", "CoolDownManager", "SkillCDIsZero", 1);
    ModLog("[GFR Mod] NoCooldown: SkillCDIsZero=%p\n", g_SkillCDIsZeroAddr);

    // PropChange hook (large method, hookable - catches all server property changes)
    g_PropChangeAddr = ResolveMethodPtr(imgCSharp, "", "NewPlayerObject", "PropChange", 1);
    ModLog("[GFR Mod] PropChange=%p\n", g_PropChangeAddr);

    // CoolDownManager: resolve ClearAll and singleton getter for direct cooldown clearing
    auto cdmClass = il2cpp_class_from_name(imgCSharp, "", "CoolDownManager");
    if (cdmClass) {
        g_CoolDownGetInstance = il2cpp_class_get_method_from_name(cdmClass, "get_Get", 0);
        g_CoolDownClearAll = il2cpp_class_get_method_from_name(cdmClass, "ClearAll", 0);
        g_GetSkillReadyAddr = ResolveMethodPtr(imgCSharp, "", "CoolDownManager", "GetSkillReady", 2);
        g_HeroShiftReadyAddr = ResolveMethodPtr(imgCSharp, "", "CoolDownManager", "HeroShiftReady", 1);
        g_HeroSkillReadyAddr = ResolveMethodPtr(imgCSharp, "", "CoolDownManager", "HeroSkillReady", 0);
        ModLog("[GFR Mod] CoolDownManager: getInstance=%p ClearAll=%p GetSkillReady=%p HeroShiftReady=%p HeroSkillReady=%p\n",
            (void*)g_CoolDownGetInstance, (void*)g_CoolDownClearAll,
            g_GetSkillReadyAddr, g_HeroShiftReadyAddr, g_HeroSkillReadyAddr);
    }

    // Unity engine function pointers (direct call, not runtime_invoke)
    g_GetPositionInjected = (GetPositionInjected_t)ResolveMethodPtr(imgCore, "UnityEngine", "Transform", "get_position_Injected", 1);
    g_SetPositionInjected = (SetPositionInjected_t)ResolveMethodPtr(imgCore, "UnityEngine", "Transform", "set_position_Injected", 1);
    g_GetWorldToCameraMatrix = (GetMatrix_t)ResolveMethodPtr(imgCore, "UnityEngine", "Camera", "get_worldToCameraMatrix_Injected", 1);
    g_GetProjectionMatrix = (GetMatrix_t)ResolveMethodPtr(imgCore, "UnityEngine", "Camera", "get_projectionMatrix_Injected", 1);

    // Game function pointers (direct call, not runtime_invoke)
    g_GetMainCameraComDirect = (GetMainCameraComDirect_t)ResolveMethodPtr(imgCSharp, "", "CameraManager", "get_MainCameraCom", 0);
    g_GetWarCash = (GetWarCash_t)ResolveMethodPtr(imgCSharp, "", "PlayerProp", "get_WarCash", 0);
    g_SetWarCash = (SetWarCash_t)ResolveMethodPtr(imgCSharp, "", "PlayerProp", "set_WarCash", 1);
    g_GetPlayerPropFunc = (GetPlayerProp_t)ResolveMethodPtr(imgCSharp, "", "NewObjectCache", "GetPlayerProp", 1);

    // Godmode methods (via runtime_invoke)
    if (g_PlayerProp) {
        g_GetMaxHP = il2cpp_class_get_method_from_name(g_PlayerProp, "get_HPMax", 0);
        g_SetHP = il2cpp_class_get_method_from_name(g_PlayerProp, "set_HP", 1);
        g_GetMaxShield = il2cpp_class_get_method_from_name(g_PlayerProp, "get_ShieldMax", 0);
        g_SetShield = il2cpp_class_get_method_from_name(g_PlayerProp, "set_Shield", 1);
        g_GetMaxArmor = il2cpp_class_get_method_from_name(g_PlayerProp, "get_ArmorMax", 0);
        g_SetArmor = il2cpp_class_get_method_from_name(g_PlayerProp, "set_Armor", 1);
        g_SetDebugStatus = il2cpp_class_get_method_from_name(g_PlayerProp, "set_DebugStatus", 1);
        g_GetDebugStatus = il2cpp_class_get_method_from_name(g_PlayerProp, "get_DebugStatus", 0);
        ModLog("[GFR Mod] Godmode: MaxHP=%p SetHP=%p MaxShield=%p SetShield=%p MaxArmor=%p SetArmor=%p\n",
            (void*)g_GetMaxHP, (void*)g_SetHP, (void*)g_GetMaxShield,
            (void*)g_SetShield, (void*)g_GetMaxArmor, (void*)g_SetArmor);
        ModLog("[GFR Mod] DebugStatus: get=%p set=%p\n", (void*)g_GetDebugStatus, (void*)g_SetDebugStatus);
    }

    // Read DebugState enum values from il2cpp metadata at runtime
    auto debugStateClass = il2cpp_class_from_name(imgCSharp, "ServerDefine", "DebugState");
    if (debugStateClass && il2cpp_class_get_fields && il2cpp_field_get_name && il2cpp_field_static_get_value) {
        void* fiter = nullptr;
        void* field;
        while ((field = il2cpp_class_get_fields(debugStateClass, &fiter)) != nullptr) {
            const char* fname = il2cpp_field_get_name(field);
            if (!fname || strcmp(fname, "value__") == 0) continue;
            int val = 0;
            __try {
                il2cpp_field_static_get_value(field, &val);
            } __except(EXCEPTION_EXECUTE_HANDLER) { continue; }
            ModLog("[GFR Mod] DebugState.%s = %d (0x%x)\n", fname, val, val);
            if (strstr(fname, "NOPFCD")) g_DebugNopfcd = val;
            else if (strstr(fname, "NODIE")) g_DebugNodie = val;
            else if (strstr(fname, "NOCOSTBULLET")) g_DebugNocostbullet = val;
            else if (strstr(fname, "WUDI")) g_DebugWudi = val;
        }
        g_DebugAllFlags = g_DebugNopfcd | g_DebugNodie | g_DebugNocostbullet | g_DebugWudi;
        g_DebugEnumResolved = (g_DebugAllFlags != 0);
        ModLog("[GFR Mod] DebugState resolved: NOPFCD=%d NODIE=%d NOCOST=%d WUDI=%d ALL=0x%x\n",
            g_DebugNopfcd, g_DebugNodie, g_DebugNocostbullet, g_DebugWudi, g_DebugAllFlags);
    } else {
        ModLog("[GFR Mod] DebugState: class not found or APIs missing (class=%p)\n", (void*)debugStateClass);
    }
    if (!g_DebugEnumResolved) {
        // Fallback: try common [Flags] enum pattern
        g_DebugNopfcd = 1; g_DebugNodie = 2; g_DebugNocostbullet = 4; g_DebugWudi = 8;
        g_DebugAllFlags = 0xF;
        ModLog("[GFR Mod] DebugState: using fallback bit flags 1,2,4,8\n");
    }

    // No recoil: resolve recoil methods
    g_CameraCtrlRecoilAddr = ResolveMethodPtr(imgCSharp, "", "CameraCtrl", "Recoil", 0);
    g_SightLogicRecoilAddr = ResolveMethodPtr(imgCSharp, "", "Sight_logic", "Recoil", 0);
    g_SightLogicBulletRecoilAddr = ResolveMethodPtr(imgCSharp, "", "Sight_logic", "BulletRecoil", 0);
    g_WeaponMotionCtrlApplyRecoilAddr = ResolveMethodPtr(imgCSharp, "", "WeaponMotionCtrl", "ApplyRecoil", 0);
    g_GetCurDisAddr = ResolveMethodPtr(imgCSharp, "", "Sight_logic", "GetCurDis", 0);
    g_GetCurBulletTraceRadiusAddr = ResolveMethodPtr(imgCSharp, "", "Sight_logic", "GetCurBulletTraceRadius", 0);
    ModLog("[GFR Mod] NoRecoil: CamRecoil=%p SightRecoil=%p BulletRecoil=%p MotionRecoil=%p CurDis=%p BulletTrace=%p\n",
        g_CameraCtrlRecoilAddr, g_SightLogicRecoilAddr, g_SightLogicBulletRecoilAddr,
        g_WeaponMotionCtrlApplyRecoilAddr, g_GetCurDisAddr, g_GetCurBulletTraceRadiusAddr);

    // Aimbot: resolve EnableCtrl/Enable on SkillBolt.RayCastCartoon
    g_EnableCtrlAddr = ResolveMethodPtr(imgCSharp, "SkillBolt", "RayCastCartoon", "EnableCtrl", 16);
    g_EnableAddr = ResolveMethodPtr(imgCSharp, "SkillBolt", "RayCastCartoon", "Enable", 14);
    ModLog("[GFR Mod] Aimbot: EnableCtrl=%p Enable=%p\n", g_EnableCtrlAddr, g_EnableAddr);

    ModLog("[GFR Mod] InitGame final: GetMonsters=%p GetWeakTrans=%p GetPosition=%p\n",
        (void*)g_GetMonsters, (void*)g_GetWeakTrans, (void*)g_GetPosition);
    if (!g_GetMonsters || !g_GetWeakTrans || !g_GetPosition) {
        ModLog("[GFR Mod] InitGame WARNING: some methods missing, continuing anyway\n");
    }
    return true;
}

Il2CppObject* GetLocalPlayer() {
    if (!g_NewPlayerManager || !g_GetPlayer || !il2cpp_field_static_get_value || !g_MainCtrlField)
        return nullptr;

    int mainCtrl = 0;
    il2cpp_field_static_get_value(g_MainCtrlField, &mainCtrl);
    if (mainCtrl == 0) return nullptr;

    void* args[] = { &mainCtrl };
    return il2cpp_runtime_invoke(g_GetPlayer, nullptr, args, nullptr);
}

Il2CppObject* GetCurrentWeaponItemProp(Il2CppObject* localPlayer) {
    if (!localPlayer) return nullptr;

    static bool chainDbg = false;

    auto playerCom = *(Il2CppObject**)((char*)localPlayer + OFFSET_PLAYERCOM);
    if (!playerCom) { if (!chainDbg) { ModLog("[GFR Mod] WeaponChain: playerCom NULL @ 0x%zx\n", OFFSET_PLAYERCOM); chainDbg = true; } return nullptr; }

    auto curWeaponSlot = *(Il2CppObject**)((char*)playerCom + OFFSET_CURWEAPONASSLOT);
    if (!curWeaponSlot) { if (!chainDbg) { ModLog("[GFR Mod] WeaponChain: curWeaponSlot NULL @ 0x%zx\n", OFFSET_CURWEAPONASSLOT); chainDbg = true; } return nullptr; }

    auto fstASObj = *(Il2CppObject**)((char*)curWeaponSlot + OFFSET_FSTASOBJ);
    if (!fstASObj) { if (!chainDbg) { ModLog("[GFR Mod] WeaponChain: fstASObj NULL @ 0x%zx\n", OFFSET_FSTASOBJ); chainDbg = true; } return nullptr; }

    auto reloadCom = *(Il2CppObject**)((char*)fstASObj + OFFSET_RELOADCOM);
    if (!reloadCom) { if (!chainDbg) { ModLog("[GFR Mod] WeaponChain: reloadCom NULL @ 0x%zx\n", OFFSET_RELOADCOM); chainDbg = true; } return nullptr; }

    auto itemProp = *(Il2CppObject**)((char*)reloadCom + OFFSET_ITEMPROP);
    if (!chainDbg && itemProp) { ModLog("[GFR Mod] WeaponChain OK: com=%p slot=%p fst=%p reload=%p item=%p\n", playerCom, curWeaponSlot, fstASObj, reloadCom, itemProp); chainDbg = true; }
    return itemProp;
}

void RefillAmmo(Il2CppObject* itemProp) {
    if (!itemProp) return;

    if (g_GetMaxBullet) {
        auto maxBulletObj = il2cpp_runtime_invoke(g_GetMaxBullet, itemProp, nullptr, nullptr);
        if (maxBulletObj) {
            int maxBullet = *(int*)il2cpp_object_unbox(maxBulletObj);
            if (maxBullet > 0) {
                void* args[] = { &maxBullet };
                if (g_SetCurBullet)
                    il2cpp_runtime_invoke(g_SetCurBullet, itemProp, args, nullptr);
                if (g_SetClientCurBullet)
                    il2cpp_runtime_invoke(g_SetClientCurBullet, itemProp, args, nullptr);
            }
        }
    }

    if (g_GetMaxPFBullet && g_SetCurPFBullet) {
        auto maxPFBulletObj = il2cpp_runtime_invoke(g_GetMaxPFBullet, itemProp, nullptr, nullptr);
        if (maxPFBulletObj) {
            int maxPFBullet = *(int*)il2cpp_object_unbox(maxPFBulletObj);
            if (maxPFBullet > 0) {
                void* pfArgs[] = { &maxPFBullet };
                il2cpp_runtime_invoke(g_SetCurPFBullet, itemProp, pfArgs, nullptr);
            }
        }
    }
}

void SetPlayerSpeed(Il2CppObject* localPlayer, int speed) {
    if (!localPlayer || !g_SetSpeed) return;

    auto playerProp = *(Il2CppObject**)((char*)localPlayer + OFFSET_PLAYERPROP);
    if (!playerProp) return;

    void* args[] = { &speed };
    il2cpp_runtime_invoke(g_SetSpeed, playerProp, args, nullptr);
}

int GetPlayerSpeed(Il2CppObject* localPlayer) {
    if (!localPlayer || !g_GetSpeed) return 500;

    auto playerProp = *(Il2CppObject**)((char*)localPlayer + OFFSET_PLAYERPROP);
    if (!playerProp) return 500;

    auto result = il2cpp_runtime_invoke(g_GetSpeed, playerProp, nullptr, nullptr);
    if (result) return *(int*)il2cpp_object_unbox(result);
    return 500;
}

void SetJumpHeight(Il2CppObject* localPlayer, float height) {
    if (!localPlayer || !g_SetJumpHeight) return;

    auto playerProp = *(Il2CppObject**)((char*)localPlayer + OFFSET_PLAYERPROP);
    if (!playerProp) return;

    void* args[] = { &height };
    il2cpp_runtime_invoke(g_SetJumpHeight, playerProp, args, nullptr);
}

float GetJumpHeight(Il2CppObject* localPlayer) {
    if (!localPlayer || !g_GetJumpHeight) return 1.0f;

    auto playerProp = *(Il2CppObject**)((char*)localPlayer + OFFSET_PLAYERPROP);
    if (!playerProp) return 1.0f;

    auto result = il2cpp_runtime_invoke(g_GetJumpHeight, playerProp, nullptr, nullptr);
    if (result) return *(float*)il2cpp_object_unbox(result);
    return 1.0f;
}

void AutoPickup() {
    if (!g_PlayerDictField || !g_MainCtrlField || !g_GetPositionInjected || !g_SetPositionInjected)
        return;

    if (g_ShuttingDown.load(std::memory_order_acquire)) return;

    __try {
        int mainCtrl = 0;
        il2cpp_field_static_get_value(g_MainCtrlField, &mainCtrl);
        if (mainCtrl == 0) return;

        Il2CppObject* playerDict = nullptr;
        il2cpp_field_static_get_value(g_PlayerDictField, &playerDict);
        if (!playerDict) return;

        auto entries = *(Il2CppObject**)((char*)playerDict + 0x18);
        int dictCount = *(int*)((char*)playerDict + 0x20);
        if (!entries || dictCount <= 0 || dictCount > 500) return;

        int scanCount = dictCount + 50;
        if (scanCount > 500) scanCount = 500;

        Il2CppObject* playerTrans = nullptr;
        for (int i = 0; i < scanCount; i++) {
            char* entryBase = (char*)entries + 0x20 + i * 24;
            int hashCode = *(int*)entryBase;
            if (hashCode < 0) continue;

            int key = *(int*)(entryBase + 0x8);
            if (key != mainCtrl) continue;

            auto playerObj = *(Il2CppObject**)(entryBase + 0x10);
            if (!playerObj) continue;

            playerTrans = *(Il2CppObject**)((char*)playerObj + OFFSET_GAMETRANS);
            break;
        }

        if (!playerTrans) return;

        Vector3 playerPos;
        g_GetPositionInjected(playerTrans, &playerPos);
        Vector3 targetPos = { playerPos.x, playerPos.y + 0.5f, playerPos.z };

        for (int i = 0; i < scanCount; i++) {
            char* entryBase = (char*)entries + 0x20 + i * 24;
            int hashCode = *(int*)entryBase;
            if (hashCode < 0) continue;

            auto playerObj = *(Il2CppObject**)(entryBase + 0x10);
            if (!playerObj) continue;

            auto dropCom = *(Il2CppObject**)((char*)playerObj + OFFSET_DROPOPCOM);
            if (!dropCom) continue;

            auto gameTrans = *(Il2CppObject**)((char*)playerObj + OFFSET_GAMETRANS);
            if (!gameTrans) continue;

            g_SetPositionInjected(gameTrans, &targetPos);
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        // Scene transition can invalidate object pointers for a few frames.
    }
}


// Get best weakness transform by reading OCBodyPart fields directly
void* GetBestWeaknessTrans(void* bodyPartCom) {
    if (!bodyPartCom) return nullptr;
    __try {
        // headWeak at 0x50 (best for headshots)
        auto headWeak = *(void**)((char*)bodyPartCom + 0x50);
        if (headWeak) return headWeak;
        // selfWeak at 0x40
        auto selfWeak = *(void**)((char*)bodyPartCom + 0x40);
        if (selfWeak) return selfWeak;
        // effectWeak at 0x48
        auto effectWeak = *(void**)((char*)bodyPartCom + 0x48);
        if (effectWeak) return effectWeak;
        // headCenter at 0x60
        auto headCenter = *(void**)((char*)bodyPartCom + 0x60);
        if (headCenter) return headCenter;
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}

void TickGodmode(Il2CppObject* localPlayer) {
    if (!localPlayer) return;
    static bool godDbg = false;
    static int diagCount = 0;

    __try {
        auto playerProp = *(Il2CppObject**)((char*)localPlayer + OFFSET_PLAYERPROP);
        if (!playerProp) {
            if (!godDbg) ModLog("[GFR Mod] Godmode: playerProp NULL at offset 0x%zx\n", OFFSET_PLAYERPROP);
            godDbg = true;
            return;
        }

        // Primary: set DebugStatus with all debug flags
        if (g_SetDebugStatus) {
            int flags = g_DebugAllFlags;
            void* args[] = { &flags };
            void* exc = nullptr;
            il2cpp_runtime_invoke(g_SetDebugStatus, playerProp, args, (void**)&exc);
            if (!godDbg) {
                ModLog("[GFR Mod] Godmode: set_DebugStatus(0x%x) on %p exc=%p\n", flags, playerProp, exc);
            }
        }

        // Diagnostic: read back DebugStatus to verify it was set
        if (g_GetDebugStatus && diagCount < 3) {
            diagCount++;
            void* exc = nullptr;
            auto result = il2cpp_runtime_invoke(g_GetDebugStatus, playerProp, nullptr, (void**)&exc);
            if (result && !exc) {
                int curStatus = *(int*)il2cpp_object_unbox(result);
                ModLog("[GFR Mod] Godmode readback: DebugStatus=%d (0x%x) wanted=0x%x\n",
                    curStatus, curStatus, g_DebugAllFlags);
            } else {
                ModLog("[GFR Mod] Godmode readback: failed result=%p exc=%p\n", result, exc);
            }
        }

        // Freeze HP/Shield/Armor at max every tick
        if (g_GetMaxHP && g_SetHP) {
            auto maxObj = il2cpp_runtime_invoke(g_GetMaxHP, playerProp, nullptr, nullptr);
            if (maxObj) {
                int64_t maxVal = *(int64_t*)il2cpp_object_unbox(maxObj);
                if (!godDbg) ModLog("[GFR Mod] Godmode: HPMax=%lld\n", maxVal);
                void* args[] = { &maxVal };
                il2cpp_runtime_invoke(g_SetHP, playerProp, args, nullptr);
            }
        }
        if (g_GetMaxShield && g_SetShield) {
            void* exc = nullptr;
            auto maxObj = il2cpp_runtime_invoke(g_GetMaxShield, playerProp, nullptr, (void**)&exc);
            if (maxObj && !exc) {
                int64_t maxVal = *(int64_t*)il2cpp_object_unbox(maxObj);
                if (!godDbg) ModLog("[GFR Mod] Godmode: ShieldMax=%lld\n", maxVal);
                void* args[] = { &maxVal };
                il2cpp_runtime_invoke(g_SetShield, playerProp, args, nullptr);
            } else if (!godDbg) {
                ModLog("[GFR Mod] Godmode: ShieldMax failed result=%p exc=%p\n", maxObj, exc);
            }
        }
        if (g_GetMaxArmor && g_SetArmor) {
            void* exc = nullptr;
            auto maxObj = il2cpp_runtime_invoke(g_GetMaxArmor, playerProp, nullptr, (void**)&exc);
            if (maxObj && !exc) {
                int64_t maxVal = *(int64_t*)il2cpp_object_unbox(maxObj);
                if (!godDbg) ModLog("[GFR Mod] Godmode: ArmorMax=%lld\n", maxVal);
                void* args[] = { &maxVal };
                il2cpp_runtime_invoke(g_SetArmor, playerProp, args, nullptr);
            } else if (!godDbg) {
                ModLog("[GFR Mod] Godmode: ArmorMax failed result=%p exc=%p\n", maxObj, exc);
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if (!godDbg) ModLog("[GFR Mod] Godmode EXCEPTION\n");
    }
    godDbg = true;
}

void ApplyNoCostBullet(bool enable) {
    if (!g_SetNoCostBulletMethod) return;
    __try {
        bool val = enable;
        void* args[] = { &val };
        il2cpp_runtime_invoke(g_SetNoCostBulletMethod, nullptr, args, nullptr);
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] SetNoCostBullet(%d)\n", enable ? 1 : 0); logged = true; }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}

void ApplyNocd(bool enable) {
    if (!g_SetNocdMethod) return;
    __try {
        bool val = enable;
        void* args[] = { &val };
        il2cpp_runtime_invoke(g_SetNocdMethod, nullptr, args, nullptr);
        static bool logged = false;
        if (!logged) { ModLog("[GFR Mod] SetNocd(%d)\n", enable ? 1 : 0); logged = true; }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}

void ApplyClearCooldowns() {
    if (!g_CoolDownGetInstance || !g_CoolDownClearAll) return;
    __try {
        auto instance = il2cpp_runtime_invoke(g_CoolDownGetInstance, nullptr, nullptr, nullptr);
        if (instance) {
            il2cpp_runtime_invoke(g_CoolDownClearAll, instance, nullptr, nullptr);
            static bool logged = false;
            if (!logged) { ModLog("[GFR Mod] CoolDownManager.ClearAll() OK\n"); logged = true; }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}
