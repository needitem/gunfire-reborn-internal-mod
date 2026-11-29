#include "settings.h"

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
