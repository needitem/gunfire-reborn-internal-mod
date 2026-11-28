#pragma once
#include <cstdint>
#include "../il2cpp/il2cpp.h"

// Vector3 structure
struct Vector3 {
    float x, y, z;
};

// Matrix4x4 structure
struct Matrix4x4 {
    float m[16];
};

// Offsets
constexpr size_t OFFSET_PLAYERCOM = 0x128;
constexpr size_t OFFSET_CURWEAPONASSLOT = 0x68;
constexpr size_t OFFSET_FSTASOBJ = 0x50;
constexpr size_t OFFSET_RELOADCOM = 0x10;
constexpr size_t OFFSET_ITEMPROP = 0x18;
constexpr size_t OFFSET_PLAYERPROP = 0x48;
constexpr size_t OFFSET_BODYPARTCOM = 0x160;
constexpr size_t OFFSET_GAMETRANS = 0x88;
constexpr size_t OFFSET_DROPOPCOM = 0xd0;
constexpr size_t OFFSET_SID = 0x24;
constexpr size_t OFFSET_FIGHTTYPE = 0x7c;

// All methods are resolved at runtime via IL2CPP API (no hardcoded RVAs)

// FightType values
constexpr int FIGHTTYPE_OBSTACLE_NORMAL = 0x10000021;
constexpr int FIGHTTYPE_NPC_ITEMBOX = 0x02000001;
constexpr int FIGHTTYPE_NPC_TRANSFER = 0x02000002;
constexpr int FIGHTTYPE_NPC_SHOP = 0x02000003;
constexpr int FIGHTTYPE_NPC_PASSBOX = 0x02000004;
constexpr int FIGHTTYPE_NPC_GOLDENCUP = 0x02000005;
constexpr int FIGHTTYPE_NPC_LOCKEDBOX = 0x02000006;
constexpr int FIGHTTYPE_NPC_SMITH = 0x02000007;
constexpr int FIGHTTYPE_NPC_MAGICBOX = 0x02000008;
constexpr int FIGHTTYPE_NPC_EVENT = 0x02000009;
constexpr int FIGHTTYPE_NPC_CAMPFIRE = 0x0200000A;
constexpr int FIGHTTYPE_NPC_INITBOX = 0x0200000B;
constexpr int FIGHTTYPE_NPC_ELEVATOR = 0x0200000C;
constexpr int FIGHTTYPE_NPC_CAR = 0x0200000D;
constexpr int FIGHTTYPE_NPC_CANNON = 0x0200000E;
constexpr int FIGHTTYPE_NPC_REFRESH = 0x0200000F;
constexpr int FIGHTTYPE_NPC_ROOMCHALLENGE = 0x02000010;
constexpr int FIGHTTYPE_NPC_BENEDICTION = 0x02000011;
constexpr int FIGHTTYPE_NPC_GSCASHSHOP = 0x02000012;
constexpr int FIGHTTYPE_NPC_TRANSFERPOS = 0x02000013;
constexpr int FIGHTTYPE_NPC_LIMITGOLDENCUP = 0x02000014;
constexpr int FIGHTTYPE_NPC_CONNECTTRANSFER = 0x02000015;
constexpr int FIGHTTYPE_NPC_RAREGOLDENCUP = 0x02000016;
constexpr int FIGHTTYPE_NPC_RELIC = 0x02000017;
constexpr int FIGHTTYPE_NPC_WEAPONSTORE = 0x02000018;
constexpr int FIGHTTYPE_NPC_TASKNPC = 0x02000019;
constexpr int FIGHTTYPE_NPC_EXCHANGEGOLDENCUP = 0x0200001A;
constexpr int FIGHTTYPE_NPC_HOOKROPE = 0x0200001B;
constexpr int FIGHTTYPE_NPC_PETSHOP = 0x0200001C;
constexpr int FIGHTTYPE_NPC_RELICROLLBOX = 0x0200001D;
constexpr int FIGHTTYPE_NPC_RELICLOTTERY = 0x0200001E;
constexpr int FIGHTTYPE_NPC_WANDSHOP = 0x0200001F;
constexpr int FIGHTTYPE_NPC_DICESHOP = 0x02000020;
constexpr int FIGHTTYPE_NPC_S7SHOP = 0x02000021;
// Legacy alias kept for compatibility with existing code.
constexpr int FIGHTTYPE_NPC_TREASUREBOX = FIGHTTYPE_NPC_ROOMCHALLENGE;
constexpr int SID_SECRET_WALL = 1015;
constexpr int SID_SECRET_WALL_2 = 1016;
constexpr int SID_SECRET_WALL_3 = 1026;
constexpr int SID_SECRET_WALL_4 = 1044;
constexpr int SID_SECRET_WALL_5 = 1045;
constexpr int SID_SECRET_PORTAL = 1017;
constexpr int SID_SECRET_PORTAL_2 = 1019;
constexpr int SID_SECRET_PORTAL_3 = 1057;

// Function pointer types
typedef void (*GetPositionInjected_t)(void* transform, Vector3* ret);
typedef void (*SetPositionInjected_t)(void* transform, Vector3* value);
typedef void (*GetMatrix_t)(void* camera, Matrix4x4* ret);
typedef void* (*GetMainCameraComDirect_t)();
typedef int (*GetWarCash_t)(void* playerProp);
typedef void (*SetWarCash_t)(void* playerProp, int value);
typedef void* (*GetPlayerProp_t)(int pid);

// Cached methods
extern Il2CppMethod* g_GetMonsters;
extern Il2CppMethod* g_GetPlayer;
extern Il2CppMethod* g_GetMaxBullet;
extern Il2CppMethod* g_GetCurBullet;
extern Il2CppMethod* g_SetCurBullet;
extern Il2CppMethod* g_SetClientCurBullet;
extern Il2CppMethod* g_GetMaxPFBullet;
extern Il2CppMethod* g_GetCurPFBullet;
extern Il2CppMethod* g_SetCurPFBullet;
extern Il2CppMethod* g_GetSpeed;
extern Il2CppMethod* g_SetSpeed;
extern Il2CppMethod* g_GetJumpHeight;
extern Il2CppMethod* g_SetJumpHeight;
extern Il2CppMethod* g_OneGPU;
extern Il2CppMethod* g_StartGPU;
extern Il2CppMethod* g_GetWeakTrans;
extern Il2CppMethod* g_GetPosition;
extern Il2CppMethod* g_GetTransform;
extern Il2CppMethod* g_GetForward;
extern Il2CppMethod* g_GetMainCameraCom;
extern Il2CppMethod* g_ListGetCount;
extern Il2CppMethod* g_ListGetItem;
extern Il2CppMethod* g_SetNoCostBullet;

// Cached classes/fields
extern Il2CppClass* g_NewPlayerManager;
extern Il2CppClass* g_NewItemProp;
extern Il2CppClass* g_PlayerProp;
extern Il2CppClass* g_DropManager;
extern Il2CppClass* g_OCBodyPart;
extern Il2CppClass* g_GMStateManager;
extern void* g_MainCtrlField;
extern void* g_PlayerDictField;

// Direct function pointers
extern GetPositionInjected_t g_GetPositionInjected;
extern SetPositionInjected_t g_SetPositionInjected;
extern GetMatrix_t g_GetWorldToCameraMatrix;
extern GetMatrix_t g_GetProjectionMatrix;
extern GetMainCameraComDirect_t g_GetMainCameraComDirect;
extern GetWarCash_t g_GetWarCash;
extern SetWarCash_t g_SetWarCash;
extern GetPlayerProp_t g_GetPlayerPropFunc;

// Game functions
bool InitGame();
Il2CppObject* GetLocalPlayer();
Il2CppObject* GetCurrentWeaponItemProp(Il2CppObject* localPlayer);
void RefillAmmo(Il2CppObject* itemProp);
void SetPlayerSpeed(Il2CppObject* localPlayer, int speed);
int GetPlayerSpeed(Il2CppObject* localPlayer);
void SetJumpHeight(Il2CppObject* localPlayer, float height);
float GetJumpHeight(Il2CppObject* localPlayer);
void AutoPickup();

// Infinite ammo hook
extern void* g_GetNoCostBulletAddr;
typedef bool (*GetNoCostBullet_t)(void* thisPtr, const void* method);
extern GetNoCostBullet_t g_OriginalGetNoCostBullet;
bool HookedGetNoCostBullet(void* thisPtr, const void* method);

// Bullet setter hooks for stronger infinite ammo enforcement
extern void* g_SetCurBulletAddr;
extern void* g_SetClientCurBulletAddr;
extern void* g_SetCurPFBulletAddr;
typedef void (*SetBulletValue_t)(void* thisPtr, int value, const void* method);
extern SetBulletValue_t g_OriginalSetCurBullet;
extern SetBulletValue_t g_OriginalSetClientCurBullet;
extern SetBulletValue_t g_OriginalSetCurPFBullet;
void HookedSetCurBullet(void* thisPtr, int value, const void* method);
void HookedSetClientCurBullet(void* thisPtr, int value, const void* method);
void HookedSetCurPFBullet(void* thisPtr, int value, const void* method);

// No Cooldown hook
extern void* g_ReturnNocdAddr;
typedef bool (*ReturnNocd_t)(void* thisPtr, const void* method);
extern ReturnNocd_t g_OriginalReturnNocd;
bool HookedReturnNocd(void* thisPtr, const void* method);

// Infinite Grenades hook
extern void* g_TriggerThrowSkillAddr;
typedef bool (*TriggerThrowSkill_t)(void* thisPtr, const void* method);
extern TriggerThrowSkill_t g_OriginalTriggerThrowSkill;
bool HookedTriggerThrowSkill(void* thisPtr, const void* method);

// Weakness targeting
void* GetBestWeaknessTrans(void* bodyPartCom);

// Weakness hit hack types
typedef void (*CartoonDataSetSkilllRay_t)(void* thisPtr, void* rayHit);
typedef void (*CartoonDataPacketSkillRay_t)(void* thisPtr, void* basenet, void* lsthit);
typedef void (*SClientHitInfoCtor_t)(void* thisPtr, int vitid, void* luago, void* tran, bool islife,
    Vector3* hitPos, Vector3* hitNormal, void* hitTrans, Vector3* hforward, void* hpart, void* spart);

extern CartoonDataSetSkilllRay_t g_OriginalCartoonDataSetSkilllRay;
extern CartoonDataPacketSkillRay_t g_OriginalCartoonDataPacketSkillRay;
extern SClientHitInfoCtor_t g_OriginalSClientHitInfoCtor;

extern void* g_CartoonDataSetSkilllRayAddr;
extern void* g_CartoonDataPacketSkillRayAddr;
extern void* g_SClientHitInfoCtorAddr;

extern void* g_WeaknessString;
extern void* g_SpecialWeaknessString;

// Reload hook - HeroAttackCtrl.OnReloadBullet
typedef bool (*OnReloadBullet_t)(void* thisPtr, int weaponid, void* reason);
extern OnReloadBullet_t g_OriginalOnReloadBullet;
extern void* g_OnReloadBulletAddr;
bool HookedOnReloadBullet(void* thisPtr, int weaponid, void* reason);

// Reload callback used by infinite ammo
typedef void (*OnReloadBulletCallBack_t)(void* thisPtr, int weaponid, bool flag);
extern OnReloadBulletCallBack_t g_OnReloadBulletCallBack;
extern void* g_OnReloadBulletCallBackAddr;

// Godmode hooks - PlayerProp.set_HP/set_Shield/set_Armor
// IsIgnoredamage is inlined (no function prologue at RVA), so we hook the property setters instead
typedef void (*SetPropInt64_t)(void* thisPtr, int64_t value, const void* method);
extern SetPropInt64_t g_OriginalSetHP;
extern SetPropInt64_t g_OriginalSetShield;
extern SetPropInt64_t g_OriginalSetArmor;
extern void* g_SetHPAddr;
extern void* g_SetShieldAddr;
extern void* g_SetArmorAddr;
void HookedSetHP(void* thisPtr, int64_t value, const void* method);
void HookedSetShield(void* thisPtr, int64_t value, const void* method);
void HookedSetArmor(void* thisPtr, int64_t value, const void* method);

// Anti-cheat bypass hooks
typedef bool (*GetIsReport_t)(void* thisPtr, const void* method);
extern GetIsReport_t g_OriginalGetIsReport;
extern void* g_GetIsReportAddr;
bool HookedGetIsReport(void* thisPtr, const void* method);

typedef void (*EPInit_t)(void* thisPtr, void* epcb, void* sccb, const void* method);
extern EPInit_t g_OriginalEPInit;
extern void* g_EPInitAddr;
void HookedEPInit(void* thisPtr, void* epcb, void* sccb, const void* method);

typedef void (*EPVoidMethod_t)(void* thisPtr, const void* method);
extern EPVoidMethod_t g_OriginalEPLoginIn;
extern EPVoidMethod_t g_OriginalEPOnServerLogin;
extern void* g_EPLoginInAddr;
extern void* g_EPOnServerLoginAddr;
void HookedEPLoginIn(void* thisPtr, const void* method);
void HookedEPOnServerLogin(void* thisPtr, const void* method);

typedef void (*EPAddScanRule_t)(void* thisPtr, void* str1, void* str2, const void* method);
extern EPAddScanRule_t g_OriginalEPAddScanRule;
extern void* g_EPAddScanRuleAddr;
void HookedEPAddScanRule(void* thisPtr, void* str1, void* str2, const void* method);
