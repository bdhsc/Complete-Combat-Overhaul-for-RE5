// "Réactions des ennemis" (Parade's sub-tab; user, 2026-11-29): for every enemy of the game and every one of its attacks (a Majini's by
// the weapon it holds, the projectiles by their kind), what the parry makes it do and the knife's durability it costs, with one choice
// for each of three parries - Wesker's guard (RE7), the knife parry, the knife parry made with one of RE9's axes in hand.
// parry_reactions.cpp holds the table (its catalogue, the rows met, DataDir\parry_reactions.txt, the sub-tab); parry.cpp asks it at
// each parry (ParryAttack) and plays what it says.
#pragma once

#include <cstdint>

namespace features::parry_reactions {

enum Use { kRe7 = 0, kKnife = 1, kAxe = 2, kUses = 3 };

enum class Kind : uint8_t {
    Default,         // the parry as without the table (the "Réactions par défaut" options)
    Taken,           // "Coup pris": the parry fails, the blow lands
    Ignored,         // "Ignoré": parried (no damage for the player), the enemy does not react
    AxeCounter,      // "Contre à la hache": RE9's axe counter (a Majini, an axe in hand)
    MajiniState,     // ForceMajiniState(value): a reaction with its melee prompt
    Flinch,          // the arm hit without prompt (LightFlinch)
    RecoilNoPrompt,  // the recoil 0x7E with no prompt for either player
    BlowOff,         // blown off (MajiniBlowOff)
    HeadStagger,     // the head stagger (DmgHead 0x6D)
    Action,          // Request(value): an action of its table by its index
    ActionClass,     // Request() of the action whose class is `cls` without its family's part (ActionIs)
    ChainsawLegs,    // the chainsaw Majini's hit then its leg stagger
    WeskerCounter,   // Wesker's native counter (0x34): it takes player 1 when he is its target
};

struct Reaction {
    const char* code;   // kept in the file ("default", "state:9", "act:1C", "cls:DmgS"...)
    const char* label;  // French (translated where shown)
    Kind kind;
    int value;
    const char* cls;
};

// The durability cost at the slider's top, "casse l'arme" (user, 2026-11-29: "the top of the slider reaches a break: the attack always
// breaks the weapon unless its durability is infinite"): the parry wears it past its durability (an indestructible one never).
constexpr int kCostBreak = 3001;

struct Plan {
    const Reaction* reaction = nullptr;  // nullptr = the default
    int cost = -1;                       // durability units, -1 = the default, kCostBreak = broken
    int damage = 0;                      // 0 = the default, 1 = dealt, 2 = none
    bool Is(Kind k) const { return reaction ? reaction->kind == k : k == Kind::Default; }
};

// The settings of the blow `attacker` makes for the parry `use` (melee: an enemy of the list, else a projectile or an object). `action`
// is the attack when it is not the enemy's current one yet (a request being decided), -1 otherwise. `record`: a parry - the row is
// added when new (its motion variants too) and shown as the last one parried.
Plan PlanFor(uintptr_t attacker, bool melee, int action, int use, bool record);

// An action class without its family's part is `key` (cEm82ActDmgS and cEm8cActDmgS are both "DmgS").
bool ActionIs(const char* actionClass, const char* key);

void DrawTab();
void Register();  // its file loaded at start

}  // namespace features::parry_reactions
