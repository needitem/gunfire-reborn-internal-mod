# Gunfire Reborn Mod

A DLL injection mod for Gunfire Reborn with various gameplay enhancements.

## Features

Open the menu with **HOME**; every option is there, and the ones with a hotkey are marked. **END** unloads the mod.

Options marked *(host/solo)* change the game's logic, which runs on the host: they work when you host or play alone, and then apply to the whole run. Each of them shows its state under the option (waiting / applied / not found). The menu groups every tab the same way, under the headers "Anywhere" and "Host / solo only".

**Combat**
- **F1** Silent Aim: locks shots onto weak points, with an adjustable lock angle
- **F8** Always Weak Hit
- **F6** Fast Bullet, **F4** No Recoil, **F5** No Spread
- Shoot Through Walls: a shot that ends on terrain also hits the monster nearest to the crosshair
- Area Hit: a shot that hits a monster also hits every monster within the chosen radius (as a guest, up to the weapon's own pierce count)
- **F10** Rapid Fire *(host/solo)*
- Lucky Shot multiplier, Crit Damage multiplier, Explosion Radius multiplier, Element Damage multiplier *(host/solo)*
- No Damage Cap *(host/solo)*

**Defense**
- **F7** Godmode *(host/solo)*

**Resources**
- **F2** Infinite Ammo, Infinite Grenade
- Fill Gold / Fill Essence *(host/solo)*
- Enhance Scrolls: every scroll is the enhanced form, from pickups, rewards and merchants *(host/solo)*
- Weapon Inscriptions: up to six, one Gemini plus exclusive ones first and rare ones in the rest *(host/solo)*

**Run** *(host/solo)*
- Blessing Reroll on every layer, free
- Take All: scroll choices, the Ascension goblet and event boxes let you take every option
- Monster HP multiplier
- Arsenal in Act 1
- Never roll selected challenges or the Act 3 street-fight vault
- Pick Scroll Drops, Pick Ascension Fusion
- Give Ticked Scrolls Now: puts the ticked scrolls into your inventory on the spot
- Blessings (by id): give or remove blessings without the blessing NPC, with no limit of three
- Spawn All Waves: every waiting wave of the current room appears at once
- Kill Monsters In Room: kills every monster of the room except bosses
- Ignore Invincibility, No Spawn Delay

**Movement**
- **F3** Speed Boost and higher jump, Infinite Jump

**ESP**
- Secret rooms (the unopened rift, walls, portals), treasure chests, event chests and NPCs, each with its own switch
- **Middle Mouse Button** pulls every dropped item to you
- Pickup Range multiplier (up to x100) for drops collected on contact: gold, essence, ammunition

Settings are saved to `gfr_mod.ini` next to the DLL.

The game's logic keeps its own cheat check on gold, essence, speed and invincibility and marks a run it flags in the end-of-run statistics; the mod does nothing about that.

### After a game update

The logic-side options find their targets by name inside the game's embedded Python. When one stays at "not found", see the maintenance notes at the top of `src/features/logicmods.cpp`; the tools to dump and read the current logic are in `tools/logicdump/`.

## Build

```bash
cmake -S . -B build
cmake --build build --config Release
```

## Usage

1. Build the project.
2. Place `Injector.exe` and `InternalAimbot.dll` in the same folder.
3. Run `Injector.exe` while Gunfire Reborn is running.
4. Injector checks latest GitHub release and updates `InternalAimbot.dll` automatically when a newer tag exists.
5. DLL is injected automatically after update check.

## Version and Release

- Local bundled version is managed in `VERSION` and compiled into Injector as `GFR_MOD_VERSION`.
- Injector stores last downloaded tag in `InternalAimbot.version` next to the executable.
- Auto-update target is fixed to `needitem/gunfire-reborn-internal-mod` latest release asset `InternalAimbot.dll`.
- Release publishing is handled by `.github/workflows/release.yml` on `v*` tags and uploads `build/Release/InternalAimbot.dll` and `build/Release/Injector.exe`.

## Requirements

- Windows 10/11
- Visual Studio 2019+ or CMake
- Gunfire Reborn (Steam version)

## Dependencies

- [MinHook](https://github.com/TsudaKageyu/minhook) - API hooking library
- [Dear ImGui](https://github.com/ocornut/imgui) - GUI library (optional)

## Disclaimer

For educational purposes only. Use at your own risk.
