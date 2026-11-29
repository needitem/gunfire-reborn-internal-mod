#include "features.h"
#include "settings.h"
#include "../render/dx11.h"

// Semi-automatic weapons fire once per click, so while the real button is held the mod releases and
// presses it again. The window procedure tracks the real button; injected events carry kAutoFireTag.
namespace {
bool s_releasedByMod = false;
DWORD s_lastSwitch = 0;

void SendButton(bool down) {
    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    input.mi.dwExtraInfo = kAutoFireTag;
    SendInput(1, &input, sizeof(input));
    s_releasedByMod = !down;
}

// The game hides the cursor only while the player controls the hero, so a visible cursor means a
// menu, shop or other UI is open and clicks must stay untouched.
bool InGameplay() {
    CURSORINFO info = { sizeof(info) };
    return GetCursorInfo(&info) && !(info.flags & CURSOR_SHOWING);
}

// One shot takes a release and a press, so each switch gets half the weapon's Rapid Fire cooldown when
// that is shorter than the configured interval. The game needs a frame to see each state.
constexpr int kMinSwitchMs = 17;
DWORD SwitchIntervalMs() {
    int interval = g_AutoFireIntervalMs;
    int cooldown = Aimbot::RapidFireCooldownMs();
    if (cooldown > 0 && cooldown / 2 < interval) interval = cooldown / 2;
    return (DWORD)(interval < kMinSwitchMs ? kMinSwitchMs : interval);
}
}

void AutoFire::Tick() {
    bool held = g_PhysicalFire.load(std::memory_order_relaxed);
    bool active = g_AutoFire && held && !g_MenuVisible && g_GameWindow &&
        GetForegroundWindow() == g_GameWindow && InGameplay();
    if (!active) {
        // The real release already reached the game; only a still-held button needs pressing back.
        if (s_releasedByMod && held) SendButton(true);
        s_releasedByMod = false;
        return;
    }
    DWORD now = GetTickCount();
    if (now - s_lastSwitch < SwitchIntervalMs()) return;
    s_lastSwitch = now;
    SendButton(s_releasedByMod);
}

void AutoFire::Shutdown() {
    if (s_releasedByMod && g_PhysicalFire.load()) SendButton(true);
    s_releasedByMod = false;
}
