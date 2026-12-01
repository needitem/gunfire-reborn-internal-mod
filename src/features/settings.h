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
// ESP categories; NPC also covers unclassified interactable objects.
extern bool g_ESPSecretRoom;
extern bool g_ESPTreasureBox;
extern bool g_ESPEventBox;
extern bool g_MenuVisible;
extern bool g_InfiniteGrenade;
// One-shot requests from the menu: the logic hook fills the amount on its next read and clears them.
extern bool g_FillGold;
extern bool g_FillGoldTotal;
extern bool g_FillEssence;
// Half-angle of the cone around the crosshair in which Silent Aim locks onto a weak point.
extern int g_AimLockAngle;
extern bool g_MaxDefense;
// Logic edits (logicmods.cpp).
extern bool g_NoDamageCap;
// Scroll choices and the Ascension goblet always offer "take all".
extern bool g_ChooseAll;
// Damage ignores invincibility states (monsters and heroes alike).
extern bool g_IgnoreInvincible;
// Monster groups appear as soon as they are triggered.
extern bool g_NoSpawnDelay;
// Every shot is a Lucky Shot at this damage multiplier; 1 leaves the game alone.
extern int g_LuckyMultiplier;
// Multiplier on the explosion radius of weapons that explode; 1 leaves them alone.
extern float g_ExplosionRadiusMultiplier;
// Hit report (features/hitreport.cpp): radius in metres, 0 is off; angle in degrees from the crosshair.
extern float g_PickupRangeMultiplier;
extern bool g_HitThroughWalls;
extern float g_WallHitAngle;
extern float g_AreaHitRadius;
// Multiplier on the held weapons' critical damage value; 1 leaves it alone.
extern float g_CritMultiplier;
// Multiplier on the element-versus-health-type damage factors; 1 leaves them alone.
extern float g_ElementMultiplier;
// Multiplier on monster health, armor and shield; applies to monsters created after the change.
extern float g_MonsterHealthMultiplier;
extern bool g_FreeReroll;
extern bool g_EarlyArmory;
extern bool g_BanGlazed;
extern bool g_BanDeathDelay;
extern bool g_BanStreetVault;
// Scroll and Ascension selections, indexed like kRelicNames and LogicMods::kTalents.
constexpr int kMaxRelicPick = 256;
constexpr int kMaxTalentPick = 32;
extern bool g_PickRelics;
extern bool g_RelicPick[kMaxRelicPick];
// Set by the menu, taken by the logic worker: one call into the logic each (logic/pycall.h).
extern std::atomic<bool> g_GiveRelicsRequested;
extern std::atomic<bool> g_KillRoomRequested;
extern std::atomic<bool> g_SpawnAllRequested;
extern std::atomic<bool> g_GiveBlessingsRequested;
extern std::atomic<bool> g_RemoveBlessingsRequested;
// Indexed like kBlessings (blessingids.h).
constexpr int kMaxBlessingPick = 160;
extern bool g_BlessingPick[kMaxBlessingPick];
extern bool g_PickFusion;
extern bool g_TalentPick[kMaxTalentPick];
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
