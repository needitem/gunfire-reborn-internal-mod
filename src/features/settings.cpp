#include "settings.h"
#include "logicmods.h"
#include "relicnames.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// Global settings
bool g_Running = true;
bool g_SilentAimEnabled = true;
bool g_InfiniteAmmo = true;
bool g_SpeedBoost = true;
bool g_NoRecoil = true;
bool g_NoSpread = true;
bool g_AlwaysWeakHit = true;
bool g_FastBullet = true;
bool g_ESPEnabled = true;
bool g_ShowNPCESP = true;
bool g_ESPSecretRoom = true;
bool g_ESPTreasureBox = true;
bool g_ESPEventBox = true;
bool g_MenuVisible = true;
bool g_InfiniteGrenade = true;
int g_AimLockAngle = 180;
bool g_NoDamageCap = false;
int g_LuckyMultiplier = 1;
float g_ExplosionRadiusMultiplier = 1.0f;
float g_PickupRangeMultiplier = 1.0f;
bool g_HitThroughWalls = false;
float g_WallHitAngle = 5.0f;
float g_AreaHitRadius = 0.0f;
float g_CritMultiplier = 1.0f;
bool g_ChooseAll = false;
bool g_IgnoreInvincible = false;
bool g_NoSpawnDelay = false;
float g_ElementMultiplier = 1.0f;
float g_MonsterHealthMultiplier = 1.0f;
bool g_FreeReroll = false;
bool g_EarlyArmory = false;
bool g_BanGlazed = false;
bool g_BanDeathDelay = false;
bool g_BanStreetVault = false;
bool g_PickRelics = false;
bool g_RelicPick[kMaxRelicPick] = {};
std::atomic<bool> g_GiveRelicsRequested{ false };
std::atomic<bool> g_KillRoomRequested{ false };
std::atomic<bool> g_SpawnAllRequested{ false };
std::atomic<bool> g_GiveBlessingsRequested{ false };
std::atomic<bool> g_RemoveBlessingsRequested{ false };
bool g_BlessingPick[kMaxBlessingPick] = {};
bool g_PickFusion = false;
bool g_TalentPick[kMaxTalentPick] = {};
bool g_FillGold = false;
bool g_FillGoldTotal = false;
bool g_FillEssence = false;
bool g_MaxDefense = true;
bool g_RapidFire = true;
bool g_AutoFire = true;
bool g_InfiniteJump = true;
bool g_UpgradeRelics = true;
bool g_MaxInscriptions = true;
int g_InscriptionCount = 6;
int g_FireIntervalMs = 80;
int g_AutoFireIntervalMs = 40;
float g_BulletSpeedMultiplier = 100.0f;
int g_OriginalSpeed = 0;
int g_BoostedSpeed = 1000;
float g_OriginalJumpHeight = 0.0f;
float g_BoostedJumpHeight = 1.3f;

// Thread safety
std::atomic<bool> g_ShuttingDown(false);
std::atomic<bool> g_HooksInstalled(false);
std::atomic<bool> g_PhysicalFire(false);
SRWLOCK g_TargetLock = SRWLOCK_INIT;
SRWLOCK g_ESPLock = SRWLOCK_INIT;
SRWLOCK g_MatrixLock = SRWLOCK_INIT;

namespace {
struct Setting {
    const char* name;
    bool* flag;
    int* number;
    float* real;
    float low;
    float high;
};

// Limits match the menu sliders, so a hand-edited file cannot push a value out of range.
const Setting kSettings[] = {
    { "SilentAim", &g_SilentAimEnabled },
    { "AimLockAngle", nullptr, &g_AimLockAngle, nullptr, 1.0f, 180.0f },
    { "AlwaysWeakHit", &g_AlwaysWeakHit },
    { "FastBullet", &g_FastBullet },
    { "BulletSpeed", nullptr, nullptr, &g_BulletSpeedMultiplier, 1.0f, 200.0f },
    { "RapidFire", &g_RapidFire },
    { "ShotIntervalMs", nullptr, &g_FireIntervalMs, nullptr, 20.0f, 500.0f },
    { "NoRecoil", &g_NoRecoil },
    { "NoSpread", &g_NoSpread },
    { "Godmode", &g_MaxDefense },
    { "InfiniteAmmo", &g_InfiniteAmmo },
    { "InfiniteGrenade", &g_InfiniteGrenade },
    { "EnhanceScrolls", &g_UpgradeRelics },
    { "WeaponInscriptions", &g_MaxInscriptions },
    { "InscriptionCount", nullptr, &g_InscriptionCount, nullptr, 0.0f, 6.0f },
    { "LuckyMultiplier", nullptr, &g_LuckyMultiplier, nullptr, 1.0f, 1000000.0f },
    { "ChooseAll", &g_ChooseAll },
    { "IgnoreInvincible", &g_IgnoreInvincible },
    { "NoSpawnDelay", &g_NoSpawnDelay },
    { "NoDamageCap", &g_NoDamageCap },
    { "ElementMultiplier", nullptr, nullptr, &g_ElementMultiplier, 1.0f, 20.0f },
    { "ExplosionRadiusMultiplier", nullptr, nullptr, &g_ExplosionRadiusMultiplier, 1.0f, 15.0f },
    { "CritMultiplier", nullptr, nullptr, &g_CritMultiplier, 1.0f, 100.0f },
    { "PickupRangeMultiplier", nullptr, nullptr, &g_PickupRangeMultiplier, 1.0f, 100.0f },
    { "HitThroughWalls", &g_HitThroughWalls },
    { "WallHitAngle", nullptr, nullptr, &g_WallHitAngle, 1.0f, 45.0f },
    { "AreaHitRadius", nullptr, nullptr, &g_AreaHitRadius, 0.0f, 100.0f },
    { "MonsterHealthMultiplier", nullptr, nullptr, &g_MonsterHealthMultiplier, 0.1f, 1000.0f },
    { "FreeReroll", &g_FreeReroll },
    { "EarlyArmory", &g_EarlyArmory },
    { "BanGlazed", &g_BanGlazed },
    { "BanDeathDelay", &g_BanDeathDelay },
    { "BanStreetVault", &g_BanStreetVault },
    { "PickRelics", &g_PickRelics },
    { "PickFusion", &g_PickFusion },
    { "InfiniteJump", &g_InfiniteJump },
    { "SpeedBoost", &g_SpeedBoost },
    { "Speed", nullptr, &g_BoostedSpeed, nullptr, 500.0f, 2000.0f },
    { "ESP", &g_ESPEnabled },
    { "ESPShowNPC", &g_ShowNPCESP },
    { "ESPSecretRoom", &g_ESPSecretRoom },
    { "ESPTreasureBox", &g_ESPTreasureBox },
    { "ESPEventBox", &g_ESPEventBox },
    { "MenuVisible", &g_MenuVisible },
};

std::string s_settingsPath;
std::string s_savedText;

// Selections are stored as id lists, so they survive a reordered or extended table.
template <class IdAt>
std::string IdList(const bool* picked, int count, IdAt idAt) {
    std::string list;
    for (int i = 0; i < count; i++) {
        if (!picked[i]) continue;
        if (!list.empty()) list += ',';
        list += std::to_string(idAt(i));
    }
    return list;
}

template <class IdAt>
void ApplyIdList(const char* value, bool* picked, int count, IdAt idAt) {
    for (int i = 0; i < count; i++) picked[i] = false;
    for (const char* at = value; *at;) {
        int id = atoi(at);
        for (int i = 0; i < count; i++) {
            if (idAt(i) == id) picked[i] = true;
        }
        at = strchr(at, ',');
        if (!at) break;
        at++;
    }
}

std::string Serialize() {
    std::string text;
    char line[96];
    for (const Setting& s : kSettings) {
        if (s.flag) snprintf(line, sizeof(line), "%s=%d\n", s.name, *s.flag ? 1 : 0);
        else if (s.number) snprintf(line, sizeof(line), "%s=%d\n", s.name, *s.number);
        else snprintf(line, sizeof(line), "%s=%.3f\n", s.name, *s.real);
        text += line;
    }
    text += "Relics=" + IdList(g_RelicPick, kRelicNameCount, [](int i) { return kRelicNames[i].id; }) + "\n";
    text += "Talents=" + IdList(g_TalentPick, LogicMods::kTalentCount, [](int i) { return LogicMods::kTalents[i].id; }) + "\n";
    return text;
}

void Apply(const char* name, const char* value) {
    if (!strcmp(name, "Relics")) {
        ApplyIdList(value, g_RelicPick, kRelicNameCount, [](int i) { return kRelicNames[i].id; });
        return;
    }
    if (!strcmp(name, "Talents")) {
        ApplyIdList(value, g_TalentPick, LogicMods::kTalentCount, [](int i) { return LogicMods::kTalents[i].id; });
        return;
    }
    for (const Setting& s : kSettings) {
        if (strcmp(s.name, name)) continue;
        if (s.flag) { *s.flag = atoi(value) != 0; return; }
        float v = (float)atof(value);
        if (v < s.low) v = s.low;
        if (v > s.high) v = s.high;
        if (s.number) *s.number = (int)v;
        else *s.real = v;
        return;
    }
}
}

void LoadSettings(const char* path) {
    s_settingsPath = path;
    FILE* file = nullptr;
    if (fopen_s(&file, path, "r") == 0 && file) {
        char line[4096];
        while (fgets(line, sizeof(line), file)) {
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            Apply(line, eq + 1);
        }
        fclose(file);
    }
    s_savedText = Serialize();
}

void SaveSettingsIfChanged() {
    if (s_settingsPath.empty()) return;
    std::string text = Serialize();
    if (text == s_savedText) return;
    FILE* file = nullptr;
    if (fopen_s(&file, s_settingsPath.c_str(), "w") != 0 || !file) return;
    fputs(text.c_str(), file);
    fclose(file);
    s_savedText = text;
}
