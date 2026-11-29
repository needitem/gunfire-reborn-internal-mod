#pragma once
#include <atomic>
#include <Windows.h>

// Global settings
extern bool g_Running;
extern bool g_SilentAimEnabled;
extern bool g_InfiniteAmmo;
extern bool g_SpeedBoost;
extern bool g_NoRecoil;
extern bool g_NoSpread;
extern bool g_AlwaysWeakHit;
extern bool g_FastBullet;
extern bool g_ESPEnabled;
extern bool g_ShowNPCESP;
extern bool g_MenuVisible;
extern bool g_InfiniteGrenade;
extern bool g_InfiniteGold;
extern bool g_InfiniteEssence;
extern bool g_MaxDefense;
extern bool g_RapidFire;
extern bool g_AutoFire;
extern bool g_InfiniteJump;
extern bool g_UpgradeRelics;
extern bool g_MaxInscriptions;
extern int g_InscriptionCount;
extern int g_FireIntervalMs;

// Cooldown a weapon gets under Rapid Fire: the fixed interval, unless the weapon is already faster.
inline float RapidFireCooldown(float original) {
    float fixed = g_FireIntervalMs / 1000.0f;
    return g_RapidFire && fixed > 0.0f && fixed < original ? fixed : original;
}
extern int g_AutoFireIntervalMs;
extern float g_BulletSpeedMultiplier;
extern int g_OriginalSpeed;
extern int g_BoostedSpeed;
extern float g_OriginalJumpHeight;
extern float g_BoostedJumpHeight;

// Menu settings are kept in a text file next to the DLL. Load once at start; SaveSettingsIfChanged is cheap
// enough to call from the mod loop and writes only when a value differs from the file.
void LoadSettings(const char* path);
void SaveSettingsIfChanged();

// Thread safety
extern std::atomic<bool> g_ShuttingDown;
extern std::atomic<bool> g_HooksInstalled;
extern std::atomic<bool> g_PhysicalFire;
constexpr ULONG_PTR kAutoFireTag = 0x47465241;
extern SRWLOCK g_TargetLock;
extern SRWLOCK g_ESPLock;
extern SRWLOCK g_MatrixLock;
