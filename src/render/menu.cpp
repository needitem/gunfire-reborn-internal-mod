#include "menu.h"
#include "dx11.h"
#include "../features/settings.h"
#include "../features/esp.h"
#include "imgui.h"
#include <cstdio>
#include <cmath>

void RenderMenu() {
    if (!g_ImGuiInitialized) return;

    ImGui::SetNextWindowPos(ImVec2(100, 100), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(340, 420), ImGuiCond_FirstUseEver);
    ImGui::Begin("GFR Mod [HOME]", &g_MenuVisible);

    if (ImGui::BeginTabBar("MainTabs")) {

        if (ImGui::BeginTabItem("Combat")) {
            ImGui::Checkbox("Silent Aim [F1]", &g_SilentAimEnabled);
            ImGui::Checkbox("Always Weak Hit [F8]", &g_AlwaysWeakHit);
            ImGui::Separator();
            ImGui::Checkbox("Fast Bullet [F6]", &g_FastBullet);
            if (g_FastBullet)
                ImGui::SliderFloat("Bullet Speed", &g_BulletSpeedMultiplier, 1.0f, 200.0f);
            ImGui::Checkbox("Rapid Fire [F10]", &g_RapidFire);
            ImGui::Separator();
            ImGui::Checkbox("No Recoil [F4]", &g_NoRecoil);
            ImGui::Checkbox("No Spread [F5]", &g_NoSpread);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Defense")) {
            ImGui::Checkbox("Godmode [F7]", &g_MaxDefense);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Resources")) {
            ImGui::Checkbox("Infinite Ammo [F2]", &g_InfiniteAmmo);
            ImGui::Checkbox("Infinite Grenade", &g_InfiniteGrenade);
            ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "Gold/Essence protected by Godmode");
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Movement")) {
            ImGui::Checkbox("Speed Boost [F3]", &g_SpeedBoost);
            if (g_SpeedBoost)
                ImGui::SliderInt("Speed", &g_BoostedSpeed, 500, 2000);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("ESP")) {
            ImGui::Checkbox("ESP Enabled", &g_ESPEnabled);
            ImGui::Checkbox("Show NPC (Shop/Smith/etc)", &g_ShowNPCESP);
            ImGui::Text("Secret Rooms, Treasure/Event Box, NPC");
            AcquireSRWLockShared(&g_ESPLock);
            ImGui::Text("Detected: %zu objects", g_ESPObjects.size());
            ReleaseSRWLockShared(&g_ESPLock);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Other")) {
            ImGui::Text("Mouse Wheel = Auto Pickup");
            ImGui::Text("END = Exit Mod");
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}

static ImU32 GetESPColor(ESPType type) {
    switch (type) {
    case ESPType::SecretWall:   return IM_COL32(135, 206, 250, 255);
    case ESPType::SecretPortal: return IM_COL32(218, 112, 214, 255);
    case ESPType::TreasureBox:  return IM_COL32(144, 238, 144, 255);
    case ESPType::EventBox:     return IM_COL32(255, 215, 0, 255);
    case ESPType::NPC:          return IM_COL32(173, 216, 230, 255);
    case ESPType::Unknown:      return IM_COL32(255, 255, 100, 255);
    default:                    return IM_COL32(200, 200, 200, 255);
    }
}

struct Extent { float x, y, z; };

static Extent GetESPExtent(ESPType type) {
    switch (type) {
    case ESPType::SecretWall:   return {2.0f, 1.5f, 0.5f};
    case ESPType::SecretPortal: return {1.0f, 1.5f, 1.0f};
    case ESPType::TreasureBox:  return {0.6f, 0.5f, 0.6f};
    case ESPType::EventBox:     return {0.8f, 0.8f, 0.8f};
    case ESPType::NPC:          return {0.5f, 1.0f, 0.5f};
    default:                    return {0.7f, 0.7f, 0.7f};
    }
}

void RenderESPOverlay() {
    if (!g_ImGuiInitialized || !g_pRenderTargetView) return;

    RECT rect;
    GetClientRect(g_GameWindow, &rect);
    int screenWidth = rect.right - rect.left;
    int screenHeight = rect.bottom - rect.top;

    if (screenWidth <= 0 || screenHeight <= 0) return;

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2((float)screenWidth, (float)screenHeight));
    ImGui::Begin("ESP Overlay", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground);

    ImDrawList* drawList = ImGui::GetWindowDrawList();

    constexpr int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7}
    };

    float viewProjection[16];
    bool haveMatrix = GetViewProjection(viewProjection);

    AcquireSRWLockShared(&g_ESPLock);
    size_t objCount = g_ESPObjects.size();
    for (const auto& obj : g_ESPObjects) {
        if (!haveMatrix) break;
        ImU32 color = GetESPColor(obj.type);
        Extent ext = GetESPExtent(obj.type);

        Vector3 corners[8] = {
            {obj.worldPos.x - ext.x, obj.worldPos.y - ext.y, obj.worldPos.z - ext.z},
            {obj.worldPos.x + ext.x, obj.worldPos.y - ext.y, obj.worldPos.z - ext.z},
            {obj.worldPos.x + ext.x, obj.worldPos.y + ext.y, obj.worldPos.z - ext.z},
            {obj.worldPos.x - ext.x, obj.worldPos.y + ext.y, obj.worldPos.z - ext.z},
            {obj.worldPos.x - ext.x, obj.worldPos.y - ext.y, obj.worldPos.z + ext.z},
            {obj.worldPos.x + ext.x, obj.worldPos.y - ext.y, obj.worldPos.z + ext.z},
            {obj.worldPos.x + ext.x, obj.worldPos.y + ext.y, obj.worldPos.z + ext.z},
            {obj.worldPos.x - ext.x, obj.worldPos.y + ext.y, obj.worldPos.z + ext.z},
        };

        Vector3 screen[8];
        bool visible[8];
        int visibleCount = 0;
        for (int i = 0; i < 8; i++) {
            visible[i] = ProjectToScreen(viewProjection, corners[i], screen[i], screenWidth, screenHeight);
            if (visible[i]) visibleCount++;
        }
        if (visibleCount == 0) continue;

        for (auto& e : edges) {
            if (visible[e[0]] && visible[e[1]]) {
                drawList->AddLine(
                    ImVec2(screen[e[0]].x, screen[e[0]].y),
                    ImVec2(screen[e[1]].x, screen[e[1]].y),
                    color, 2.0f);
            }
        }

        float maxY = -1.0f;
        float centerX = 0.0f;
        int centerCount = 0;
        for (int i = 0; i < 8; i++) {
            if (visible[i]) {
                if (screen[i].y > maxY) maxY = screen[i].y;
                centerX += screen[i].x;
                centerCount++;
            }
        }
        if (centerCount > 0) centerX /= centerCount;

        const char* label = obj.displayName.empty() ? "Object" : obj.displayName.c_str();
        char labelText[96];
        sprintf_s(labelText, "%s %.0fm", label, obj.distance);

        ImVec2 textSize = ImGui::CalcTextSize(labelText);
        float textX = centerX - textSize.x * 0.5f;
        float textY = maxY + 4.0f;

        drawList->AddText(ImVec2(textX + 1, textY + 1), IM_COL32(0, 0, 0, 200), labelText);
        drawList->AddText(ImVec2(textX, textY), IM_COL32(255, 255, 255, 255), labelText);
    }
    ReleaseSRWLockShared(&g_ESPLock);

    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2(10, 10));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##ESPInfo", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);

    ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "ESP");
    ImGui::SameLine();
    ImGui::Text("| %zu", objCount);

    ImGui::End();
}
