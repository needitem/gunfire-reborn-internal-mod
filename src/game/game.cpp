#include <cmath>
#include "game.h"
#include "../core/log.h"
#include "../features/settings.h"

GameOffsets g_Off;
Il2CppImage* g_ImgCSharp = nullptr;
Il2CppImage* g_ImgCore = nullptr;
void* g_MainCtrlField = nullptr;
void* g_PlayerDictField = nullptr;
GetPositionInjected_t g_GetPositionInjected = nullptr;
SetPositionInjected_t g_SetPositionInjected = nullptr;
GetMatrix_t g_GetWorldToCameraMatrix = nullptr;
GetMatrix_t g_GetProjectionMatrix = nullptr;
GetMainCameraComDirect_t g_GetMainCameraComDirect = nullptr;

namespace {
Il2CppMethod* s_GetPlayer = nullptr;
Il2CppMethod* s_GetMonsters = nullptr;
Il2CppMethod* s_IsLive = nullptr;
Il2CppMethod* s_IsPetrified = nullptr;
Il2CppMethod* s_IsIgnoreDamage = nullptr;
Il2CppMethod* s_GetSpeed = nullptr;
Il2CppMethod* s_SetSpeed = nullptr;
Il2CppMethod* s_GetChooseAll = nullptr;
Il2CppMethod* s_SetChooseAll = nullptr;
Il2CppMethod* s_GetJumpHeight = nullptr;
Il2CppMethod* s_SetJumpHeight = nullptr;
Il2CppMethod* s_GetMainCameraCom = nullptr;
Il2CppMethod* s_GetTransform = nullptr;
Il2CppMethod* s_GetPosition = nullptr;
Il2CppMethod* s_GetForward = nullptr;
}

bool InitGame() {
    g_ImgCSharp = FindImage("Assembly-CSharp");
    g_ImgCore = FindImage("UnityEngine.CoreModule");
    if (!g_ImgCSharp || !g_ImgCore) {
        ModLog("[GFR Mod] InitGame: images not found CSharp=%p Core=%p\n", g_ImgCSharp, g_ImgCore);
        return false;
    }

    auto playerManager = il2::Class(g_ImgCSharp, "", "NewPlayerManager");
    if (!playerManager) return false;
    s_GetPlayer = il2::Method(playerManager, "GetPlayer", 1);
    s_GetMonsters = il2::Method(playerManager, "GetMonsters", 0);
    g_MainCtrlField = il2cpp_class_get_field_from_name(playerManager, "MainCtrl");
    g_PlayerDictField = il2cpp_class_get_field_from_name(playerManager, "PlayerDict");

    auto playerObject = il2::Class(g_ImgCSharp, "", "NewPlayerObject");
    s_IsLive = il2::Method(playerObject, "IsLive", 0);
    s_IsPetrified = il2::Method(playerObject, "IsPetrochemical", 0);
    s_IsIgnoreDamage = il2::Method(playerObject, "IsIgnoredamage", 0);
    g_Off.objectId = il2::FieldOffset(playerObject, "ObjectID", g_Off.objectId);
    g_Off.sid = il2::FieldOffset(playerObject, "SID", g_Off.sid);
    g_Off.playerProp = il2::FieldOffset(playerObject, "playerProp", g_Off.playerProp);
    g_Off.fightType = il2::FieldOffset(playerObject, "FightType", g_Off.fightType);
    g_Off.gameTrans = il2::FieldOffset(playerObject, "gameTrans", g_Off.gameTrans);
    g_Off.dropOpCom = il2::FieldOffset(playerObject, "DropOPCom", g_Off.dropOpCom);
    g_Off.bodyPartCom = il2::FieldOffset(playerObject, "BodyPartCom", g_Off.bodyPartCom);

    auto playerProp = il2::Class(g_ImgCSharp, "", "PlayerProp");
    s_GetSpeed = il2::Method(playerProp, "get_Speed", 0);
    s_SetSpeed = il2::Method(playerProp, "set_Speed", 1);
    s_GetChooseAll = il2::Method(playerProp, "get_RelicChooseAllCnt", 0);
    s_SetChooseAll = il2::Method(playerProp, "set_RelicChooseAllCnt", 1);
    s_GetJumpHeight = il2::Method(playerProp, "get_JumpHeight", 0);
    s_SetJumpHeight = il2::Method(playerProp, "set_JumpHeight", 1);

    auto transform = il2::Class(g_ImgCore, "UnityEngine", "Transform");
    s_GetPosition = il2::Method(transform, "get_position", 0);
    s_GetForward = il2::Method(transform, "get_forward", 0);
    s_GetTransform = il2::Method(il2::Class(g_ImgCore, "UnityEngine", "Component"), "get_transform", 0);
    s_GetMainCameraCom = il2::Method(il2::Class(g_ImgCSharp, "", "CameraManager"), "get_MainCameraCom", 0);

    g_GetPositionInjected = (GetPositionInjected_t)il2::Resolve(g_ImgCore, "UnityEngine", "Transform", "get_position_Injected", 1);
    g_SetPositionInjected = (SetPositionInjected_t)il2::Resolve(g_ImgCore, "UnityEngine", "Transform", "set_position_Injected", 1);
    g_GetWorldToCameraMatrix = (GetMatrix_t)il2::Resolve(g_ImgCore, "UnityEngine", "Camera", "get_worldToCameraMatrix_Injected", 1);
    g_GetProjectionMatrix = (GetMatrix_t)il2::Resolve(g_ImgCore, "UnityEngine", "Camera", "get_projectionMatrix_Injected", 1);
    g_GetMainCameraComDirect = (GetMainCameraComDirect_t)il2::Resolve(g_ImgCSharp, "", "CameraManager", "get_MainCameraCom", 0);

    return s_GetPlayer && g_MainCtrlField;
}

int GetMainCtrlId() {
    int mainCtrl = 0;
    if (g_MainCtrlField) il2cpp_field_static_get_value(g_MainCtrlField, &mainCtrl);
    return mainCtrl;
}

Il2CppObject* GetLocalPlayer() {
    int mainCtrl = GetMainCtrlId();
    if (mainCtrl == 0) return nullptr;
    void* args[] = { &mainCtrl };
    return il2::Invoke(s_GetPlayer, nullptr, args);
}

Il2CppObject* GetPlayerProp(void* playerObject) {
    return playerObject ? *(Il2CppObject**)((char*)playerObject + g_Off.playerProp) : nullptr;
}

bool IsLocalPlayer(void* playerObject) {
    int mainCtrl = GetMainCtrlId();
    return playerObject && mainCtrl != 0 && *(int*)((char*)playerObject + g_Off.objectId) == mainCtrl;
}

Il2CppObject* GetMonsters() {
    return il2::Invoke(s_GetMonsters, nullptr);
}

// A check the game no longer has (renamed method) leaves the monster shootable.
bool IsShootable(Il2CppObject* monster) {
    if (!monster) return false;
    bool live = true, petrified = false, invincible = false;
    if (s_IsLive) il2::Get(s_IsLive, monster, live);
    if (s_IsPetrified) il2::Get(s_IsPetrified, monster, petrified);
    if (s_IsIgnoreDamage && !g_IgnoreInvincible) il2::Get(s_IsIgnoreDamage, monster, invincible);
    return live && !petrified && !invincible;
}

bool GetCameraRay(Vector3& pos, Vector3& forward) {
    auto camera = il2::Invoke(s_GetMainCameraCom, nullptr);
    if (!camera) return false;
    auto transform = il2::Invoke(s_GetTransform, camera);
    if (!transform) return false;
    return il2::Get(s_GetPosition, transform, pos) && il2::Get(s_GetForward, transform, forward);
}

// The direct icall skips a reflection invoke and a boxed Vector3 per call; the aimbot asks once per monster per tick.
bool GetTransformPosition(void* transform, Vector3& out) {
    if (!transform) return false;
    if (!g_GetPositionInjected) return il2::Get(s_GetPosition, transform, out);
    __try {
        g_GetPositionInjected(transform, &out);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SetPlayerSpeed(Il2CppObject* localPlayer, int speed) {
    if (auto prop = GetPlayerProp(localPlayer)) il2::Set(s_SetSpeed, prop, speed);
}

int GetPlayerSpeed(Il2CppObject* localPlayer) {
    int speed = 500;
    if (auto prop = GetPlayerProp(localPlayer)) il2::Get(s_GetSpeed, prop, speed);
    return speed;
}

// The scroll choice screen offers "take all" from the client's own copy of the hero's charge count
// (PlayerProp.RelicChooseAllCnt), which the logic only sends when the count is changed. The logic
// side is made to read 99 in logicmods.cpp (Take All); this keeps the client's copy in step, or the
// chest just closes after one pick.
void SetRelicChooseAllCount(Il2CppObject* localPlayer, int count) {
    auto prop = GetPlayerProp(localPlayer);
    if (!prop || !s_GetChooseAll || !s_SetChooseAll) return;
    int current = 0;
    if (il2::Get(s_GetChooseAll, prop, current) && current < count) il2::Set(s_SetChooseAll, prop, count);
}

// Puts the client's copy back when Take All is switched off, if it still holds what was written.
void ClearRelicChooseAllCount(Il2CppObject* localPlayer, int written) {
    auto prop = GetPlayerProp(localPlayer);
    if (!prop || !s_GetChooseAll || !s_SetChooseAll) return;
    int current = 0;
    if (il2::Get(s_GetChooseAll, prop, current) && current == written) il2::Set(s_SetChooseAll, prop, 0);
}

void SetJumpHeight(Il2CppObject* localPlayer, float height) {
    if (auto prop = GetPlayerProp(localPlayer)) il2::Set(s_SetJumpHeight, prop, height);
}

float GetJumpHeight(Il2CppObject* localPlayer) {
    float height = 1.0f;
    if (auto prop = GetPlayerProp(localPlayer)) il2::Get(s_GetJumpHeight, prop, height);
    return height;
}

// Teleports every dropped item onto the player.
void AutoPickup() {
    if (!g_PlayerDictField || !g_GetPositionInjected || !g_SetPositionInjected) return;
    if (g_ShuttingDown.load(std::memory_order_acquire)) return;

    __try {
        int mainCtrl = GetMainCtrlId();
        if (mainCtrl == 0) return;

        Il2CppObject* playerDict = nullptr;
        il2cpp_field_static_get_value(g_PlayerDictField, &playerDict);
        if (!playerDict) return;

        auto entries = *(Il2CppObject**)((char*)playerDict + 0x18);
        int dictCount = *(int*)((char*)playerDict + 0x20);
        if (!entries || dictCount <= 0 || dictCount > 2000) return;

        int scanCount = dictCount + 50;
        __try { int cap = *(int*)((char*)entries + 0x18); if (cap > 0 && cap <= 2000) scanCount = cap; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (scanCount > 500) scanCount = 500;

        Il2CppObject* playerTrans = nullptr;
        for (int i = 0; i < scanCount; i++) {
            char* entry = (char*)entries + 0x20 + i * 24;
            if (*(int*)entry < 0 || *(int*)(entry + 0x8) != mainCtrl) continue;
            auto obj = *(Il2CppObject**)(entry + 0x10);
            if (!obj) continue;
            playerTrans = *(Il2CppObject**)((char*)obj + g_Off.gameTrans);
            break;
        }
        if (!playerTrans) return;

        Vector3 playerPos;
        g_GetPositionInjected(playerTrans, &playerPos);

        // Items that are not picked up on contact (weapons, scrolls) stay where they are put. Dropped
        // on one point they pile up, and a pile of overlapping objects is what made the game stutter
        // after a few uses. So an item already within reach is left alone, and the rest are laid out
        // on a spiral around the player, each on its own spot.
        constexpr float kReach = 3.5f;
        constexpr float kFirstRing = 1.2f;
        constexpr float kRingStep = 0.35f;
        constexpr float kGoldenAngle = 2.39996323f;
        int placed = 0;
        for (int i = 0; i < scanCount; i++) {
            char* entry = (char*)entries + 0x20 + i * 24;
            if (*(int*)entry < 0) continue;
            auto obj = *(Il2CppObject**)(entry + 0x10);
            if (!obj || !*(Il2CppObject**)((char*)obj + g_Off.dropOpCom)) continue;
            auto gameTrans = *(Il2CppObject**)((char*)obj + g_Off.gameTrans);
            if (!gameTrans) continue;
            Vector3 at;
            g_GetPositionInjected(gameTrans, &at);
            float dx = at.x - playerPos.x, dy = at.y - playerPos.y, dz = at.z - playerPos.z;
            if (dx * dx + dz * dz < kReach * kReach && dy > -2.0f && dy < 3.0f) continue;
            float radius = kFirstRing + kRingStep * sqrtf((float)placed);
            float angle = kGoldenAngle * (float)placed;
            Vector3 targetPos = { playerPos.x + radius * cosf(angle), playerPos.y + 0.5f, playerPos.z + radius * sinf(angle) };
            g_SetPositionInjected(gameTrans, &targetPos);
            placed++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Scene transitions invalidate object pointers for a few frames.
    }
}
