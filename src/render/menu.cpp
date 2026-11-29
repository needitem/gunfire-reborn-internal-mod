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
            if (g_RapidFire)
                ImGui::SliderInt("Shot Interval ms", &g_FireIntervalMs, 20, 500);
            // Auto Fire is disabled: Rapid Fire covers it, so it is not needed.
            // ImGui::Checkbox("Auto Fire (hold LMB)", &g_AutoFire);
            // if (g_AutoFire)
            //     ImGui::SliderInt("Click Interval ms", &g_AutoFireIntervalMs, 15, 150);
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
            ImGui::Checkbox("Infinite Gold", &g_InfiniteGold);
            ImGui::Checkbox("Infinite Essence", &g_InfiniteEssence);
            ImGui::Checkbox("Enhance Scrolls", &g_UpgradeRelics);
            ImGui::Checkbox("Weapon Inscriptions (Gemini + exclusive first)", &g_MaxInscriptions);
            if (g_MaxInscriptions)
                ImGui::SliderInt("Inscription Count", &g_InscriptionCount, 0, 5);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Movement")) {
            ImGui::Checkbox("Infinite Jump", &g_InfiniteJump);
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

    float viewProjection[16];
    bool haveMatrix = GetViewProjection(viewProjection);

    AcquireSRWLockShared(&g_ESPLock);
    size_t objCount = g_ESPObjects.size();
    for (const auto& obj : g_ESPObjects) {
        if (!haveMatrix) break;
        ImU32 color = GetESPColor(obj.type);
        Vector3 screen;
        if (!ProjectToScreen(viewProjection, obj.worldPos, screen, screenWidth, screenHeight)) continue;
        float centerX = screen.x;
        float maxY = screen.y;

        const char* label = obj.displayName.empty() ? "Object" : obj.displayName.c_str();
        char labelText[160];
        _snprintf_s(labelText, sizeof(labelText), _TRUNCATE, "%s %.0fm", label, obj.distance);

        ImVec2 textSize = ImGui::CalcTextSize(labelText);
        float textX = centerX - textSize.x * 0.5f;
        float textY = maxY - textSize.y * 0.5f;

        drawList->AddText(ImVec2(textX + 1, textY + 1), IM_COL32(0, 0, 0, 200), labelText);
        drawList->AddText(ImVec2(textX, textY), color, labelText);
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
