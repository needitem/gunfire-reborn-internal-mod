#include "menu.h"
#include "dx11.h"
#include "../features/settings.h"
#include "../features/esp.h"
#include "../features/logicmods.h"
#include "../features/relicnames.h"
#include "imgui.h"
#include <cstdio>
#include <cmath>
#include <cstring>

static void StatusLine(const char* text) {
    ImGui::TextDisabled("  %s", text);
}

// A scroll list is long, so it is filtered by name and can be narrowed to the ticked ones.
static void RenderScrollPicker() {
    static char filter[48] = "";
    static bool onlyPicked = false;
    static const char* const kQuality[] = { "하급", "중급", "상급", "저주" };
    ImGui::InputText("Search", filter, sizeof(filter));
    ImGui::SameLine();
    ImGui::Checkbox("Picked only", &onlyPicked);
    ImGui::BeginChild("ScrollList", ImVec2(0, 220), true);
    for (int i = 0; i < kRelicNameCount && i < kMaxRelicPick; i++) {
        const RelicName& relic = kRelicNames[i];
        if (onlyPicked && !g_RelicPick[i]) continue;
        if (filter[0] && !strstr(relic.name, filter)) continue;
        char label[96];
        _snprintf_s(label, sizeof(label), _TRUNCATE, "%s (%s)%s##relic%d", relic.name, kQuality[relic.quality & 3],
            relic.dropable ? "" : " *", relic.id);
        ImGui::Checkbox(label, &g_RelicPick[i]);
    }
    ImGui::EndChild();
    ImGui::TextDisabled("* not in ordinary drop tables; co-op and season scrolls never drop solo");
}

// Monster health moves in fixed steps; the slider picks a step and the saved value is the multiplier.
static void RenderMonsterHealthSlider() {
    static const float kSteps[] = { 0.1f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f };
    const int count = sizeof(kSteps) / sizeof(kSteps[0]);
    int step = 0;
    for (int i = 1; i < count; i++) {
        if (fabsf(kSteps[i] - g_MonsterHealthMultiplier) < fabsf(kSteps[step] - g_MonsterHealthMultiplier)) step = i;
    }
    char label[16];
    _snprintf_s(label, sizeof(label), _TRUNCATE, kSteps[step] < 1.0f ? "x%.1f" : "x%.0f", kSteps[step]);
    if (ImGui::SliderInt("Monster HP", &step, 0, count - 1, label)) g_MonsterHealthMultiplier = kSteps[step];
}

static void RenderFusionPicker() {
    int hero = 0;
    for (int i = 0; i < LogicMods::kTalentCount && i < kMaxTalentPick; i++) {
        const LogicMods::Talent& talent = LogicMods::kTalents[i];
        if (talent.hero != hero) {
            hero = talent.hero;
            ImGui::TextDisabled("%s", LogicMods::HeroName(hero));
        }
        char label[96];
        _snprintf_s(label, sizeof(label), _TRUNCATE, "%s##talent%d", talent.name, talent.id);
        ImGui::Checkbox(label, &g_TalentPick[i]);
    }
}

void RenderMenu() {
    if (!g_ImGuiInitialized) return;

    ImGui::SetNextWindowPos(ImVec2(100, 100), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(340, 420), ImGuiCond_FirstUseEver);
    ImGui::Begin("GFR Mod [HOME]", &g_MenuVisible);

    if (ImGui::BeginTabBar("MainTabs")) {

        if (ImGui::BeginTabItem("Combat")) {
            ImGui::Checkbox("Silent Aim [F1] (weak-point lock)", &g_SilentAimEnabled);
            if (g_SilentAimEnabled) {
                ImGui::SliderInt("Lock Angle", &g_AimLockAngle, 1, 180);
                StatusLine(WeakLock::Status());
            }
            ImGui::Checkbox("Always Weak Hit [F8]", &g_AlwaysWeakHit);
            ImGui::SliderFloat("Element Damage x", &g_ElementMultiplier, 1.0f, 20.0f, "%.1f");
            if (g_ElementMultiplier > 1.0f) StatusLine(LogicMods::Status(LogicMods::Elements));
            ImGui::SliderFloat("Explosion Radius x", &g_ExplosionRadiusMultiplier, 1.0f, 15.0f, "%.1f");
            if (g_ExplosionRadiusMultiplier > 1.0f) StatusLine(LogicMods::Status(LogicMods::Radius));
            ImGui::SliderFloat("Crit Damage x", &g_CritMultiplier, 1.0f, 100.0f, "%.1f");
            if (g_CritMultiplier > 1.0f) StatusLine(LogicMods::Status(LogicMods::Crit));
            ImGui::Checkbox("No Damage Cap", &g_NoDamageCap);
            if (g_NoDamageCap) StatusLine(LogicMods::Status(LogicMods::Caps));
            {
                // The slider covers 1-10; the box beside it takes any multiplier and is not limited to that range.
                int slider = g_LuckyMultiplier > 10 ? 10 : g_LuckyMultiplier;
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::SliderInt("##luckslider", &slider, 1, 10, g_LuckyMultiplier > 10 ? "10+" : "%d")) g_LuckyMultiplier = slider;
                ImGui::SameLine();
                ImGui::SetNextItemWidth(110.0f);
                int typed = g_LuckyMultiplier;
                if (ImGui::InputInt("Lucky Shot x (always)", &typed, 0, 0)) g_LuckyMultiplier = typed < 1 ? 1 : typed > 1000000 ? 1000000 : typed;
            }
            if (g_LuckyMultiplier > 1) StatusLine(LogicMods::Status(LogicMods::Luck));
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
            if (g_MaxDefense) StatusLine(LogicMods::Status(LogicMods::GodBit));
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Resources")) {
            ImGui::Checkbox("Infinite Ammo [F2]", &g_InfiniteAmmo);
            if (g_InfiniteAmmo) StatusLine(LogicMods::Status(LogicMods::FreeAmmo));
            ImGui::Checkbox("Infinite Grenade", &g_InfiniteGrenade);
            if (ImGui::Button("Fill Gold (99999)")) g_FillGold = g_FillGoldTotal = true;
            ImGui::SameLine();
            if (ImGui::Button("Fill Essence (99999)")) g_FillEssence = true;
            ImGui::Checkbox("Enhance Scrolls", &g_UpgradeRelics);
            if (g_UpgradeRelics) StatusLine(LogicMods::Status(LogicMods::ShopRelics));
            ImGui::Checkbox("Weapon Inscriptions (Gemini + exclusive first)", &g_MaxInscriptions);
            if (g_MaxInscriptions)
                ImGui::SliderInt("Inscription Count", &g_InscriptionCount, 0, 6);
            if (g_MaxInscriptions) StatusLine(LogicMods::Status(LogicMods::Gemini));
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Run")) {
            ImGui::Checkbox("Blessing Reroll (every layer, free)", &g_FreeReroll);
            if (g_FreeReroll) StatusLine(LogicMods::Status(LogicMods::Reroll));
            ImGui::Checkbox("Take All (scroll choices, Ascension goblet, event boxes)", &g_ChooseAll);
            if (g_ChooseAll) StatusLine(LogicMods::Status(LogicMods::ChooseAll));
            RenderMonsterHealthSlider();
            if (g_MonsterHealthMultiplier != 1.0f) StatusLine(LogicMods::Status(LogicMods::Monsters));
            ImGui::Checkbox("Arsenal in Act 1 (two saves)", &g_EarlyArmory);
            if (g_EarlyArmory) StatusLine(LogicMods::Status(LogicMods::Armory));
            ImGui::Separator();
            ImGui::Text("Never roll:");
            ImGui::Checkbox("Glazed Barrier challenge", &g_BanGlazed);
            ImGui::Checkbox("Death Delay challenge", &g_BanDeathDelay);
            ImGui::Checkbox("Act 3 street-fight vault", &g_BanStreetVault);
            if (g_BanGlazed || g_BanDeathDelay || g_BanStreetVault) StatusLine(LogicMods::Status(LogicMods::Challenges));
            ImGui::Separator();
            ImGui::Checkbox("Pick Scroll Drops", &g_PickRelics);
            if (g_PickRelics) {
                StatusLine(LogicMods::Status(LogicMods::Relics));
                RenderScrollPicker();
            }
            ImGui::Separator();
            ImGui::Checkbox("Pick Ascension Fusion (6+ from other heroes)", &g_PickFusion);
            if (g_PickFusion) {
                StatusLine(LogicMods::Status(LogicMods::Fusion));
                RenderFusionPicker();
            }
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
            ImGui::Checkbox("Secret Room (rift, wall, portal)", &g_ESPSecretRoom);
            ImGui::Checkbox("Treasure Chest", &g_ESPTreasureBox);
            ImGui::Checkbox("Event Chest", &g_ESPEventBox);
            ImGui::Checkbox("NPC (Shop/Smith/etc)", &g_ShowNPCESP);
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
