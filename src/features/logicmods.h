#pragma once

// Features that edit the game logic's Python objects from a worker thread: damage caps, blessing
// rerolls, scroll drops, Ascension Fusion candidates, challenge bans, the early arsenal and the
// hero's invincibility bit. Each one keeps what it replaced and puts it back when switched off.
namespace LogicMods {
void Init();
void Shutdown();

enum Feature { Caps, Reroll, Relics, Fusion, Challenges, Armory, GodBit, Elements, Monsters, FreeAmmo, Luck, ShopRelics, Gemini, ChooseAll, Radius, Crit, Immunity, SpawnDelay, LogicCall, Pierce, FeatureCount };
const char* Status(Feature feature);
// True while the logic itself creates every scroll enhanced.
bool AddRelicPatched();

struct Talent {
    int id;
    int hero;
    const char* name;
};
extern const Talent kTalents[];
extern const int kTalentCount;
const char* HeroName(int hero);
}

// Weak-point auto lock through the game's own SetAutoLock. Tick runs on the game's main thread.
namespace WeakLock {
void Tick();
void Shutdown();
const char* Status();
}
