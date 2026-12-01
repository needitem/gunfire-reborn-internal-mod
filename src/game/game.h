#pragma once
#include <cstdint>
#include "../il2cpp/il2cpp.h"

struct Vector3 {
    float x, y, z;
};

struct Matrix4x4 {
    float m[16];
};

// NewPlayerObject field offsets. Defaults are from an old build; InitGame re-reads them from metadata.
struct GameOffsets {
    int objectId = 0x20;
    int sid = 0x24;
    int playerProp = 0x48;
    int fightType = 0x7c;
    int gameTrans = 0x88;
    int dropOpCom = 0xd0;
    int bodyPartCom = 0x160;
};
extern GameOffsets g_Off;

constexpr int SID_SECRET_WALL = 1015;
constexpr int SID_SECRET_WALL_2 = 1016;
constexpr int SID_SECRET_WALL_3 = 1026;
constexpr int SID_SECRET_WALL_4 = 1044;
constexpr int SID_SECRET_WALL_5 = 1045;
constexpr int SID_SECRET_PORTAL = 1017;
constexpr int SID_SECRET_PORTAL_2 = 1019;
constexpr int SID_SECRET_PORTAL_3 = 1057;

typedef void (*GetPositionInjected_t)(void* transform, Vector3* ret);
typedef void (*SetPositionInjected_t)(void* transform, Vector3* value);
typedef void (*GetMatrix_t)(void* camera, Matrix4x4* ret);
typedef void* (*GetMainCameraComDirect_t)();

extern Il2CppImage* g_ImgCSharp;
extern Il2CppImage* g_ImgCore;
extern void* g_MainCtrlField;
extern void* g_PlayerDictField;
extern GetPositionInjected_t g_GetPositionInjected;
extern SetPositionInjected_t g_SetPositionInjected;
extern GetMatrix_t g_GetWorldToCameraMatrix;
extern GetMatrix_t g_GetProjectionMatrix;
extern GetMainCameraComDirect_t g_GetMainCameraComDirect;

bool InitGame();

int GetMainCtrlId();
Il2CppObject* GetLocalPlayer();
Il2CppObject* GetPlayerProp(void* playerObject);
bool IsLocalPlayer(void* playerObject);
Il2CppObject* GetMonsters();
// False for a monster a shot is wasted on: dead, petrified, or invincible (the last one counts as a
// target again while Ignore Invincibility is on). Uses the game's own NewPlayerObject checks.
bool IsShootable(Il2CppObject* monster);

bool GetCameraRay(Vector3& pos, Vector3& forward);
bool GetTransformPosition(void* transform, Vector3& out);

void SetPlayerSpeed(Il2CppObject* localPlayer, int speed);
int GetPlayerSpeed(Il2CppObject* localPlayer);
void SetJumpHeight(Il2CppObject* localPlayer, float height);
void SetRelicChooseAllCount(Il2CppObject* localPlayer, int count);
void ClearRelicChooseAllCount(Il2CppObject* localPlayer, int written);
float GetJumpHeight(Il2CppObject* localPlayer);
void AutoPickup();


