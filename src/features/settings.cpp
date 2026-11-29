#include "settings.h"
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
bool g_MenuVisible = true;
bool g_InfiniteGrenade = true;
bool g_InfiniteGold = true;
bool g_InfiniteEssence = true;
bool g_MaxDefense = true;
bool g_RapidFire = true;
bool g_AutoFire = true;
bool g_InfiniteJump = true;
bool g_UpgradeRelics = true;
bool g_MaxInscriptions = true;
int g_InscriptionCount = 4;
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
    { "InfiniteGold", &g_InfiniteGold },
    { "InfiniteEssence", &g_InfiniteEssence },
    { "EnhanceScrolls", &g_UpgradeRelics },
    { "WeaponInscriptions", &g_MaxInscriptions },
    { "InscriptionCount", nullptr, &g_InscriptionCount, nullptr, 0.0f, 5.0f },
    { "InfiniteJump", &g_InfiniteJump },
    { "SpeedBoost", &g_SpeedBoost },
    { "Speed", nullptr, &g_BoostedSpeed, nullptr, 500.0f, 2000.0f },
    { "ESP", &g_ESPEnabled },
    { "ESPShowNPC", &g_ShowNPCESP },
    { "MenuVisible", &g_MenuVisible },
};

std::string s_settingsPath;
std::string s_savedText;

std::string Serialize() {
    std::string text;
    char line[96];
    for (const Setting& s : kSettings) {
        if (s.flag) snprintf(line, sizeof(line), "%s=%d\n", s.name, *s.flag ? 1 : 0);
        else if (s.number) snprintf(line, sizeof(line), "%s=%d\n", s.name, *s.number);
        else snprintf(line, sizeof(line), "%s=%.3f\n", s.name, *s.real);
        text += line;
    }
    return text;
}

void Apply(const char* name, const char* value) {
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
        char line[128];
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
