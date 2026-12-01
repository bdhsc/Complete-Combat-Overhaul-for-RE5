// "Réactions des ennemis" (user, 2026-11-29: "every enemy parries the same way today and every attack gets the same reaction, but for a few
// like the Executioner: put everything about the enemies' reactions in a Parade sub-tab, and for every enemy and every type of enemy attack
// let me choose the reaction it causes and the durability points it costs - three lists of reactions, the RE7 parry, the knife parry and the
// knife parry made with the axe"; then "every enemy of the game: the dogs, the Reapers, the lickers, the Majini by the weapon they carry,
// the projectiles, Wesker, Jill, the Ndesu with its attacks, the Uroboros, the U-8 - every type of enemy with all their attacks").
//
// A row is an enemy family (the unit classes that share their actions) x one of its attacks (the class of the action it plays at the blow,
// read in its action table: cEm20ActAtkTate is the Executioner's downward blow), for the Majini also x the weapon in its hand (+0x1B6C);
// the projectiles by their unit class. The catalogue below lists every family and every attack of the game's own classes (the DTI export
// re5_dti_classes.tsv, 2026-11-29); an attack met that it does not list is added when parried. An attack whose blows play several motions
// gets a row per motion once two were met (its variants: the Executioner's combos, a Majini's swings), each settable on its own.
// Each row holds, for the three parries, a reaction, a durability cost and the riposte's damage; "Par défaut" takes the next row up (the
// variant's attack, the weapon's "Toutes ses attaques", the same attack with any weapon, the family's "Toutes ses attaques"), then the
// parry's own rules (the "Réactions par défaut" options).
#include "features/parry_reactions.hpp"

#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/i18n.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "ui/sliders.hpp"

#include <imgui.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace features {
const char* UnitClassName(uintptr_t object);           // parry.cpp: its DTI class name
const char* ActionClass(uintptr_t unit, int action);   // parry.cpp: the class of a unit's action `action`
bool IsMajiniEnemy(uintptr_t enemy);                   // parry.cpp: a Majini (cEm10 actions)
float KnifeParryWearNormal();                          // knife_icon.cpp: the knife parry's wear (Durabilité du couteau)

namespace parry_reactions {
namespace {

// ---- The reactions ----
const Reaction kCommon[] = {
    { "default", N_("Par défaut"), Kind::Default, 0, nullptr },
    { "taken", N_("Coup pris (la parade échoue, dégâts reçus)"), Kind::Taken, 0, nullptr },
    { "ignored", N_("Ignoré (paré, l'ennemi ne réagit pas)"), Kind::Ignored, 0, nullptr },
};
const Reaction kAxeCounter = { "axe", N_("Contre à la hache (RE9)"), Kind::AxeCounter, 0, nullptr };

// A Majini: its short reactions, then every reaction with its melee prompt (ForceMajiniState's, the names of the other lists).
const Reaction kMajini[] = {
    { "hit", N_("Coup reçu (sursaut, sans prompt)"), Kind::Flinch, 0, nullptr },
    { "recoil", N_("Recul sans prompt"), Kind::RecoilNoPrompt, 0, nullptr },
    { "blowoff", N_("Projeté"), Kind::BlowOff, 0, nullptr },
    { "headstagger", N_("Tête touchée (head stagger)"), Kind::HeadStagger, 0, nullptr },
    { "state:0", N_("Head flash"), Kind::MajiniState, 0, nullptr },
    { "state:1", N_("Recul + head flash"), Kind::MajiniState, 1, nullptr },
    { "state:2", N_("Arm"), Kind::MajiniState, 2, nullptr },
    { "state:3", N_("Leg"), Kind::MajiniState, 3, nullptr },
    { "state:4", N_("Finisher"), Kind::MajiniState, 4, nullptr },
    { "state:5", N_("Recul + Arm (Arm Front de face, Arm Back de dos)"), Kind::MajiniState, 5, nullptr },
    { "state:6", N_("Recul + Arm Front (natif : head flash de dos)"), Kind::MajiniState, 6, nullptr },
    { "state:7", N_("Recul + Leg (Leg Front de face, Leg Back de dos)"), Kind::MajiniState, 7, nullptr },
    { "state:8", N_("Recul + Leg Front (de face comme de dos)"), Kind::MajiniState, 8, nullptr },
    { "state:9", N_("Bras + head flash (Arm Back de dos)"), Kind::MajiniState, 9, nullptr },
    { "state:10", N_("Bras + Arm (Arm Front de face, Arm Back de dos)"), Kind::MajiniState, 10, nullptr },
    { "state:11", N_("Bras + Leg (Leg Front de face, Leg Back de dos)"), Kind::MajiniState, 11, nullptr },
    { "state:12", N_("Bras + Leg Front (de face comme de dos)"), Kind::MajiniState, 12, nullptr },
    { "state:13", N_("Bras + Finisher"), Kind::MajiniState, 13, nullptr },
    { "state:14", N_("Genou + head flash (Arm Back de dos)"), Kind::MajiniState, 14, nullptr },
    { "state:15", N_("Genou + Arm (Arm Front de face, Arm Back de dos)"), Kind::MajiniState, 15, nullptr },
    { "state:16", N_("Genou + Leg (Leg Front de face, Leg Back de dos)"), Kind::MajiniState, 16, nullptr },
    { "state:17", N_("Genou + Leg Front (de face comme de dos)"), Kind::MajiniState, 17, nullptr },
    { "state:18", N_("Genou + Finisher"), Kind::MajiniState, 18, nullptr },
    { "state:19", N_("Chute (tir dans la jambe en courant)"), Kind::MajiniState, 19, nullptr },
};
// Their action indices read live in their tables (parry.cpp's lists), else an action by its class.
const Reaction kExecutioner[] = {
    { "act:1C", N_("À genoux (ouvre un corps à corps)"), Kind::Action, 0x1C, nullptr },
    { "act:02", N_("Recul d'un pas"), Kind::Action, 0x02, nullptr },
    { "act:1D", N_("Coup reçu (avec du sang)"), Kind::Action, 0x1D, nullptr },
    { "cls:DmgSpin", N_("Pivote (DmgSpin)"), Kind::ActionClass, 0, "DmgSpin" },
    { "cls:DmgCombo", N_("Coup reçu en série (DmgCombo)"), Kind::ActionClass, 0, "DmgCombo" },
};
const Reaction kChainsaw[] = {
    { "act:19", N_("Head stagger"), Kind::Action, 0x19, nullptr },
    { "legs", N_("Vacille (jambes)"), Kind::ChainsawLegs, 0, nullptr },
    { "act:1B", N_("Corps à corps (ouvre un prompt)"), Kind::Action, 0x1B, nullptr },
    { "act:17", N_("Coup reçu"), Kind::Action, 0x17, nullptr },
};
const Reaction kReaper[] = {
    { "act:18", N_("Dégâts 1 (Damage 0x18 : à genoux, point faible ouvert)"), Kind::Action, 0x18, nullptr },
    { "act:19", N_("Dégâts 2 (Damage 0x19)"), Kind::Action, 0x19, nullptr },
    { "act:1A", N_("Dégâts 3 (Damage 0x1A)"), Kind::Action, 0x1A, nullptr },
    { "act:21", N_("Projeté (Blown 0x21)"), Kind::Action, 0x21, nullptr },
    { "act:23", N_("Explose, mortel (Disrupted 0x23)"), Kind::Action, 0x23, nullptr },
    { "act:1E", N_("Interrompu 1 (Abort 0x1E)"), Kind::Action, 0x1E, nullptr },
    { "act:1F", N_("Interrompu 2 (Abort 0x1F)"), Kind::Action, 0x1F, nullptr },
    { "act:20", N_("Interrompu 3 (Abort 0x20)"), Kind::Action, 0x20, nullptr },
    { "act:03", N_("Chute (Fall 0x03)"), Kind::Action, 0x03, nullptr },
};
const Reaction kWesker[] = {
    { "act:62", N_("Coup reçu (ouvre un corps à corps)"), Kind::Action, 0x62, nullptr },
    { "act:68", N_("Sonné (ouvre le combo)"), Kind::Action, 0x68, nullptr },
    { "wcounter", N_("Contre natif (il tombe)"), Kind::WeskerCounter, 0x34, nullptr },
    { "cls:Guard", N_("Se protège (Guard)"), Kind::ActionClass, 0, "Guard" },
};
const Reaction kWeskerVolcano[] = {
    { "cls:DmgS", N_("Coup reçu"), Kind::ActionClass, 0, "DmgS" },
    { "cls:DmgCore", N_("Cœur touché"), Kind::ActionClass, 0, "DmgCore" },
    { "cls:DmgDrill", N_("Coup reçu (foreuse)"), Kind::ActionClass, 0, "DmgDrill" },
};
const Reaction kJill1[] = {
    { "cls:DmgNormalU", N_("Coup reçu (haut)"), Kind::ActionClass, 0, "DmgNormalU" },
    { "cls:DmgNormalM", N_("Coup reçu (milieu)"), Kind::ActionClass, 0, "DmgNormalM" },
    { "cls:DmgBlowS", N_("Repoussée (près)"), Kind::ActionClass, 0, "DmgBlowS" },
    { "cls:DmgBlowL", N_("Repoussée (loin)"), Kind::ActionClass, 0, "DmgBlowL" },
    { "cls:DmgKnockDown", N_("Au sol"), Kind::ActionClass, 0, "DmgKnockDown" },
    { "cls:DmgGuard", N_("Se protège"), Kind::ActionClass, 0, "DmgGuard" },
};
const Reaction kJill2[] = {
    { "act:59", N_("Sonnée (ouvre la projection)"), Kind::Action, 0x59, nullptr },
    { "act:5B", N_("Sonnée courte"), Kind::Action, 0x5B, nullptr },
    { "act:45", N_("Coup reçu"), Kind::Action, 0x45, nullptr },
    { "act:49", N_("Repoussée"), Kind::Action, 0x49, nullptr },
    { "act:4B", N_("Au sol"), Kind::Action, 0x4B, nullptr },
    { "cls:DmgGuard", N_("Se protège"), Kind::ActionClass, 0, "DmgGuard" },
};
const Reaction kDog[] = {
    { "cls:DmgYoroke", N_("Vacille"), Kind::ActionClass, 0, "DmgYoroke" },
    { "cls:DmgZuri", N_("Recule en glissant"), Kind::ActionClass, 0, "DmgZuri" },
    { "cls:DmgButtobi", N_("Projeté"), Kind::ActionClass, 0, "DmgButtobi" },
    { "cls:DmgDown", N_("Au sol"), Kind::ActionClass, 0, "DmgDown" },
    { "cls:Fall", N_("Chute"), Kind::ActionClass, 0, "Fall" },
};
const Reaction kLicker[] = {
    { "cls:DmgS", N_("Coup reçu"), Kind::ActionClass, 0, "DmgS" },
    { "cls:DmgDown", N_("Au sol"), Kind::ActionClass, 0, "DmgDown" },
    { "cls:DmgBlown", N_("Projeté"), Kind::ActionClass, 0, "DmgBlown" },
    { "cls:DmgStruggle", N_("Se débat"), Kind::ActionClass, 0, "DmgStruggle" },
    { "cls:Fall", N_("Chute"), Kind::ActionClass, 0, "Fall" },
};
const Reaction kSpider[] = {
    { "cls:DmgS", N_("Coup reçu"), Kind::ActionClass, 0, "DmgS" },
    { "cls:DmgBlown", N_("Projeté"), Kind::ActionClass, 0, "DmgBlown" },
    { "cls:AtkCatchEnd", N_("Tombe (comme à la fin de sa saisie)"), Kind::ActionClass, 0, "AtkCatchEnd" },
};
const Reaction kKipepeo[] = {
    { "cls:DmgBack", N_("Recule"), Kind::ActionClass, 0, "DmgBack" },
    { "cls:DmgBlow", N_("Projeté"), Kind::ActionClass, 0, "DmgBlow" },
};
const Reaction kUroboros[] = {
    { "cls:DmgSmall", N_("Coup reçu"), Kind::ActionClass, 0, "DmgSmall" },
    { "cls:BeatDownF", N_("À terre (en avant)"), Kind::ActionClass, 0, "BeatDownF" },
    { "cls:BeatDownB", N_("À terre (en arrière)"), Kind::ActionClass, 0, "BeatDownB" },
};
const Reaction kAheri[] = {
    { "cls:DmgSmall", N_("Coup reçu"), Kind::ActionClass, 0, "DmgSmall" },
    { "cls:BeatDownB", N_("À terre"), Kind::ActionClass, 0, "BeatDownB" },
    { "cls:Disclose", N_("Montre son cœur"), Kind::ActionClass, 0, "Disclose" },
};
const Reaction kUem42[] = {
    { "cls:CoreDamage", N_("Cœur touché"), Kind::ActionClass, 0, "CoreDamage" },
};
const Reaction kU8[] = {
    { "cls:Damage", N_("Coup reçu"), Kind::ActionClass, 0, "Damage" },
    { "cls:DownStart", N_("À terre"), Kind::ActionClass, 0, "DownStart" },
    { "cls:RageStart", N_("Enragé"), Kind::ActionClass, 0, "RageStart" },
};
const Reaction kPopokarimu[] = {
    { "cls:Damage", N_("Coup reçu"), Kind::ActionClass, 0, "Damage" },
    { "cls:ToDown", N_("À terre"), Kind::ActionClass, 0, "ToDown" },
    { "cls:DmgFall", N_("Chute"), Kind::ActionClass, 0, "DmgFall" },
};
const Reaction kNdesu[] = {
    { "cls:Damage", N_("Coup reçu"), Kind::ActionClass, 0, "Damage" },
    { "cls:PlagaWait", N_("À genoux (son parasite sort)"), Kind::ActionClass, 0, "PlagaWait" },
};
const Reaction kIrving[] = {
    { "cls:DamageFloat", N_("Coup reçu"), Kind::ActionClass, 0, "DamageFloat" },
    { "cls:Down", N_("À terre"), Kind::ActionClass, 0, "Down" },
};
const Reaction kBike[] = {
    { "cls:Overturn", N_("Se renverse"), Kind::ActionClass, 0, "Overturn" },
};
const Reaction kCrocodile[] = {
    { "cls:DmgWater", N_("Coup reçu"), Kind::ActionClass, 0, "DmgWater" },
};

struct Reactions {
    const Reaction* list = nullptr;
    size_t count = 0;
};
template <size_t N>
constexpr Reactions R(const Reaction (&list)[N]) { return { list, N }; }

// ---- The catalogue ----
struct AttackDef {
    const char* key;   // the action class without its family part (AttackKey)
    const char* name;  // French
};
struct FamilyDef {
    const char* key;
    const char* name;
    const char* units;  // its unit classes, ' ' between
    bool weapons;       // rows by the weapon in its hand (the Majini's)
    bool majini;        // the Majini's reactions (and the axe counter)
    Reactions own;
    std::vector<AttackDef> attacks;
};

// The Majini's melee attacks (cEm10; their guns, bows, aims and reloads are not parried).
const std::vector<AttackDef>& MajiniAttacks() {
    static const std::vector<AttackDef> k = {
        { "AtkOneHand", N_("Coup d'arme à une main") },
        { "AtkBothHand", N_("Coup d'arme à deux mains") },
        { "AtkDashOneHand", N_("Ruée, arme à une main") },
        { "AtkDashBothHand", N_("Ruée, arme à deux mains") },
        { "AtkIndiPunch", N_("Coup de poing") },
        { "AtkKick", N_("Coup de pied") },
        { "AtkKick16", N_("Coup de pied (2)") },
        { "Catch", N_("Saisie") },
        { "DashCatch", N_("Saisie en courant") },
        { "AtkGunBlow", N_("Coup de crosse") },
        { "AtkStunRod", N_("Matraque électrique") },
        { "AtkDashStunRod", N_("Ruée, matraque électrique") },
        { "AtkShieldSpear", N_("Lance derrière le bouclier") },
        { "AtkShieldTackle", N_("Charge au bouclier") },
        { "AtkSpearHML", N_("Coup de lance") },
        { "AtkSpearJump", N_("Lance en sautant") },
        { "AtkSpearBigStart", N_("Grande lance (début)") },
        { "AtkSpearBig", N_("Grande lance") },
        { "AtkTorchDash", N_("Ruée à la torche") },
        { "AtkTorchRanda", N_("Coups de torche") },
        { "AtkTorchFire", N_("Torche enflammée") },
        { "AtkChain", N_("Chaîne") },
        { "AtkChainLong", N_("Chaîne (longue)") },
        { "AtkDashBomb", N_("Ruée à la dynamite") },
        { "AtkFatHandPunch", N_("Coup de poing (gros Majini)") },
        { "AtkFatHandSwing", N_("Revers (gros Majini)") },
        { "AtkPlagaH", N_("Parasite : coup horizontal") },
        { "AtkPlagaV", N_("Parasite : coup vertical") },
        { "AtkPlagaHead", N_("Parasite : coup de tête") },
        { "AtkPlagaHeadBack", N_("Parasite : coup de tête en arrière") },
        { "AtkPlagaHeadDash", N_("Parasite : ruée tête en avant") },
        { "AtkPlagaRand", N_("Parasite : coups en tous sens") },
        { "AtkPlagaSmash", N_("Parasite : écrasement") },
        { "AtkPlagaEatStart", N_("Parasite : dévore (de face)") },
        { "AtkPlagaEatBackStart", N_("Parasite : dévore (de dos)") },
        { "AtkPlagaEat", N_("Parasite : dévore") },
    };
    return k;
}

const std::vector<AttackDef>& WeskerAttacks() {
    static const std::vector<AttackDef> k = {
        { "AtkKick", N_("Coup de pied") },
        { "AtkLowKick", N_("Balayage") },
        { "AtkSH_F", N_("Ruée de face") },
        { "AtkSH_LR", N_("Ruée de côté") },
        { "AtkSH_Turn", N_("Ruée en pivotant") },
        { "AtkSH_NeeSt", N_("Coup de genou (début)") },
        { "AtkSH_Nee", N_("Coup de genou") },
        { "AtkSyutoStart", N_("Manchette (début)") },
        { "AtkSyuto", N_("Manchette") },
        { "AtkKataStart", N_("Saisie à l'épaule") },
        { "AtkMissile", N_("Roquette") },
    };
    return k;
}

const std::vector<FamilyDef>& Families() {
    static const std::vector<FamilyDef> k = [] {
        std::vector<FamilyDef> f;
        f.push_back({ "majini", N_("Majini"), "uEm10 uEm11 uEm12 uEm14 uEm1d uEm1e uEm21 uEm92", true, true, {}, MajiniAttacks() });
        f.push_back({ "majini_fat", N_("Gros Majini"), "uEm13", false, true, {},
                      { { "AtkFatHandPunch", N_("Coup de poing (gros Majini)") }, { "AtkFatHandSwing", N_("Revers (gros Majini)") },
                        { "Catch", N_("Saisie") }, { "DashCatch", N_("Saisie en courant") }, { "AtkKick", N_("Coup de pied") },
                        { "AtkOneHand", N_("Coup d'arme à une main") }, { "AtkBothHand", N_("Coup d'arme à deux mains") } } });
        f.push_back({ "majini_giant", N_("Majini géant"), "uEm24", false, true, {},
                      { { "AtkBothHand", N_("Coup d'arme à deux mains") }, { "AtkOneHand", N_("Coup d'arme à une main") },
                        { "AtkDashBothHand", N_("Ruée, arme à deux mains") }, { "Catch", N_("Saisie") },
                        { "AtkKick", N_("Coup de pied") } } });
        f.push_back({ "majini_gatling", N_("Majini Gatling"), "uEm23", false, true, {},
                      { { "AtkGunBlow", N_("Coup de crosse") }, { "AtkKick", N_("Coup de pied") }, { "Catch", N_("Saisie") } } });
        f.push_back({ "executioner", N_("Bourreau"), "uEm20 uEm26", false, false, R(kExecutioner),
                      { { "AtkTate", N_("Coup vertical (descendant)") }, { "AtkYoko", N_("Coup horizontal") },
                        { "AtkCombo2", N_("Combo de 2 coups") }, { "AtkCombo4", N_("Combo de 4 coups") },
                        { "AtkComboExtStart", N_("Long combo (début)") }, { "AtkComboExtLoop", N_("Long combo") },
                        { "AtkComboExtTate", N_("Long combo (coup vertical)") }, { "AtkComboExtEnd", N_("Long combo (fin)") },
                        { "AtkBack", N_("Coup en arrière") }, { "AtkInst", N_("Coup rapide") }, { "AtkCatch", N_("Saisie (le soulève)") },
                        { "AtkExecCatch", N_("Saisie d'exécution") } } });
        f.push_back({ "axe_man", N_("Homme à la hache (Lost in Nightmares)"), "uEm27", false, false, R(kExecutioner),
                      { { "AtkTate", N_("Coup vertical (descendant)") }, { "AtkYoko", N_("Coup horizontal") },
                        { "AtkCombo2", N_("Combo de 2 coups") }, { "AtkCombo4", N_("Combo de 4 coups") },
                        { "AtkBack", N_("Coup en arrière") }, { "AtkInst", N_("Coup rapide") }, { "AtkCatch", N_("Saisie (le soulève)") },
                        { "AtkExecCatch", N_("Saisie d'exécution") } } });
        f.push_back({ "chainsaw", N_("Majini tronçonneuse"), "uEm22", false, false, R(kChainsaw),
                      { { "AtkCut", N_("Coup") }, { "AtkTurnCut", N_("Coup en pivotant") }, { "AtkRanbu", N_("Coups en tous sens") },
                        { "AtkCutsDown", N_("Coup descendant") }, { "AtkCritical", N_("Coup mortel") },
                        { "AtkCutting", N_("Décapitation") } } });
        f.push_back({ "dog", N_("Adjule (chiens)"), "uEm30 uEm31", false, false, R(kDog),
                      { { "NeckBite", N_("Bond à la gorge") }, { "NeckBiteHit", N_("Morsure à la gorge") },
                        { "AtckTentacle", N_("Tentacule") }, { "TentacleActAttack", N_("Tentacule (attaque)") } } });
        f.push_back({ "licker", N_("Licker"), "uEm32", false, false, R(kLicker),
                      { { "AtkScratch", N_("Griffes") }, { "AtkUpper", N_("Coup vers le haut") }, { "AtkJump", N_("Bond") },
                        { "AtkWallJump", N_("Bond depuis un mur") }, { "AtkMount", N_("Bond pour le plaquer") },
                        { "AtkMountCeilToGround", N_("Bond depuis le plafond") }, { "AtkTongue", N_("Langue") },
                        { "TongueCatch", N_("Langue (saisie)") } } });
        f.push_back({ "reaper", N_("Reaper"), "uEm34 uEm3401 uEm3402 uEm3403", false, false, R(kReaper),
                      { { "Attack", N_("Coup") }, { "AtkCatch", N_("Exécution (saisie)") } } });
        f.push_back({ "spider", N_("Parasite araignée"), "uEm0b", false, false, R(kSpider),
                      { { "AtkCatch", N_("Bond (saisie)") }, { "AtkCatchHit", N_("Saisie") } } });
        f.push_back({ "kipepeo", N_("Kipepeo"), "uEm0c", false, false, R(kKipepeo),
                      { { "Attack", N_("Attaque") }, { "Catch", N_("Saisie") } } });
        f.push_back({ "parasite", N_("Parasites (têtes)"), "uEm0d uEm0e", false, false, {}, {} });
        f.push_back({ "uroboros", N_("Uroboros"), "uEm40", false, false, R(kUroboros),
                      { { "NearCatch", N_("Saisie de près") }, { "FarCatch", N_("Saisie de loin") }, { "TakeBlow", N_("Coup") } } });
        f.push_back({ "uroboros_aheri", N_("Uroboros Aheri"), "uEm41", false, false, R(kAheri),
                      { { "Punch", N_("Coup de poing") }, { "NearCatch", N_("Saisie de près") }, { "FarCatch", N_("Saisie de loin") },
                        { "Missile", N_("Projectile") }, { "MissileCatch", N_("Saisie du bras") } } });
        f.push_back({ "uem42", N_("Uroboros Mkono"), "uEm42", false, false, R(kUem42),
                      { { "Blow", N_("Coup") }, { "2ndBlow", N_("2e coup") }, { "3rdBlow", N_("3e coup") },
                        { "DeathBeat", N_("Coup mortel") } } });
        f.push_back({ "u8", N_("U-8"), "uEm43", false, false, R(kU8),
                      { { "HookA", N_("Pince 1") }, { "HookB", N_("Pince 2") }, { "HookBSecond", N_("Pince 2 (suite)") },
                        { "HeadAttack", N_("Coup de tête") }, { "BackPunch", N_("Coup en arrière") }, { "FootSand", N_("Coup de patte") },
                        { "ShakeAttack", N_("Secousse") }, { "Catch", N_("Saisie") }, { "CatchKill", N_("Saisie mortelle") },
                        { "ChildAttack", N_("Ses petits") } } });
        f.push_back({ "popokarimu", N_("Popokarimu"), "uEm44", false, false, R(kPopokarimu),
                      { { "AtckArm", N_("Coup d'aile") }, { "AtckScissor", N_("Queue en ciseaux") }, { "AtckDash", N_("Ruée") },
                        { "AtckDive", N_("Piqué") }, { "AtckJump", N_("Bond") }, { "AtckLaser", N_("Jet") }, { "Stamp", N_("Écrasement") },
                        { "PlEvent_Entwine", N_("L'enlace") } } });
        f.push_back({ "ndesu", N_("Ndesu"), "uEm45 uEm4501 uEm4502", false, false, R(kNdesu),
                      { { "Attack", N_("Attaque (coup de pied, revers, écrasement)") }, { "PoleAtk", N_("Coup de poteau") },
                        { "Tackle", N_("Charge") }, { "DeathAtk", N_("Attaque mortelle") } } });
        f.push_back({ "irving", N_("Irving (monstre)"), "uEm46", false, false, R(kIrving),
                      { { "TentacleAttack", N_("Tentacule") }, { "TentacleAttackC", N_("Tentacule (2)") },
                        { "TentacleAttackType2", N_("Tentacule (3)") }, { "GuardTentacleAttack", N_("Tentacule de garde") },
                        { "BiteAttack", N_("Morsure") }, { "BodyAttack", N_("Coup de corps") }, { "Eat", N_("L'avale") },
                        { "Eat2", N_("L'avale (2)") } } });
        f.push_back({ "bike", N_("Majini à moto"), "uEm52", false, false, R(kBike),
                      { { "Kamikaze", N_("Kamikaze") }, { "Throw", N_("Lancer") } } });
        f.push_back({ "crocodile", N_("Crocodile"), "uEm66", false, false, R(kCrocodile),
                      { { "AtkSwimBite", N_("Morsure en nageant") }, { "AtkRaftBite", N_("Morsure sur le radeau") } } });
        f.push_back({ "animal65", N_("Animal (uEm65)"), "uEm65", false, false, {},
                      { { "Attack", N_("Attaque") }, { "BoxAttack", N_("Attaque (2)") }, { "WaitAttack", N_("Attaque en attendant") } } });
        f.push_back({ "animal70", N_("Animal (uEm70)"), "uEm70", false, false, {},
                      { { "BoxAttack", N_("Attaque") }, { "JumpAttack", N_("Attaque en sautant") } } });
        f.push_back({ "wesker", N_("Wesker"), "uEm80 uEm81", false, false, R(kWesker), WeskerAttacks() });
        {
            std::vector<AttackDef> lin = WeskerAttacks();
            lin.insert(lin.end(), { { "FirstAtkBgn", N_("Fente (début)") }, { "FirstAtk", N_("Fente (saisie)") },
                                    { "MerceAtk", N_("Attaque des Mercenaires") }, { "AtkSH", N_("Ruée") },
                                    { "Syuto", N_("Manchette") }, { "Humithuke", N_("Piétinement") } });
            f.push_back({ "wesker_lin", N_("Wesker (Lost in Nightmares)"), "uEma2", false, false, R(kWesker), lin });
        }
        f.push_back({ "wesker_volcano", N_("Wesker (volcan)"), "uEm82 uEm8c", false, false, R(kWeskerVolcano),
                      { { "AtkArmAttack", N_("Coup du bras") }, { "AtkArmDancing", N_("Bras en tous sens") },
                        { "AtkDrillCatch", N_("Foreuse (saisie)") }, { "AtkGroundHitStart", N_("Frappe au sol") },
                        { "AtkJavelinThrow", N_("Javelot") }, { "AtkShield", N_("Bouclier") }, { "AtkTornado", N_("Tornade") } } });
        f.push_back({ "jill1", N_("Jill (première partie)"), "uEm83", false, false, R(kJill1),
                      { { "AtckKick", N_("Coup de pied") }, { "PinionedAtk", N_("Attaque (tenue)") } } });
        f.push_back({ "jill2", N_("Jill (deuxième partie)"), "uEm84", false, false, R(kJill2),
                      { { "AtckHiKick", N_("Coup de pied haut") }, { "AtckAshibarai", N_("Balayage") }, { "AtckSliding", N_("Glissade") },
                        { "AtckCatch", N_("Bond (saisie)") }, { "Catch", N_("Saisie") }, { "StrippedAtk", N_("Attaque (sans device)") },
                        { "DownStrippedAtk", N_("Attaque au sol (sans device)") }, { "PinionedAtk", N_("Attaque (tenue)") } } });
        f.push_back({ "projectile", N_("Projectiles"), "", false, false, {},
                      { { "uWp81", N_("Carreau d'arbalète") }, { "uWp83", N_("Roquette") }, { "uWp6c", N_("Dynamite") },
                        { "thrown", N_("Objet lancé par un Majini") } } });
        f.push_back({ "object", N_("Objets du décor"), "", false, false, {}, {} });
        return f;
    }();
    return k;
}

// The Majini's weapons (+0x1B6C's unit class), in the order shown.
struct WeaponDef {
    const char* cls;
    const char* name;
};
const WeaponDef kWeapons[] = {
    { "uWp50", N_("Hache") }, { "uWp51", N_("Faucille") }, { "uWp55", N_("Couteau") }, { "uWp57", N_("Pieu") },
    { "uWp59", N_("Gourdin à barbelés") }, { "uWp5a", N_("Bouteille") }, { "uWp65", N_("Matraque électrique") },
    { "uWp69", N_("Hache (autre modèle)") }, { "uWp72", N_("Gourdin") }, { "uWp73", N_("Clé") },
    // (user, 2026-11-30: a shovel Majini right behind him - the nearest armed Majini, 1.2 m, held a uWp53)
    { "uWp53", N_("Pelle") },
    { "uWp52", nullptr }, { "uWp5f", nullptr }, { "uWp62", nullptr }, { "uWp6a", nullptr },
    { "uWp6e", nullptr }, { "uWp6f", nullptr }, { "uWp71", nullptr },
};

bool SameClass(const std::string& a, const char* b) { return b && _stricmp(a.c_str(), b) == 0; }

const FamilyDef* FamilyByKey(const std::string& key) {
    for (const FamilyDef& f : Families())
        if (key == f.key) return &f;
    return nullptr;
}

const FamilyDef* FamilyOfUnit(const std::string& cls) {
    for (const FamilyDef& f : Families()) {
        std::istringstream units(f.units);
        std::string u;
        while (units >> u)
            if (_stricmp(u.c_str(), cls.c_str()) == 0) return &f;
    }
    return nullptr;
}

// An action class without its family's part: cEm10ActAtkOneHand -> AtkOneHand, cEm41AActMissile -> Missile, cEm4502ActDamage -> Damage,
// cEm82AtkTornado -> AtkTornado.
std::string AttackKey(const char* cls) {
    if (!cls || !*cls) return "?";
    const std::string s(cls);
    if (s.rfind("cEm", 0) != 0 || s.size() < 6) return s;
    size_t p = 5;
    if (p + 5 <= s.size() && std::isdigit(static_cast<unsigned char>(s[p])) && std::isdigit(static_cast<unsigned char>(s[p + 1])) &&
        s.compare(p + 2, 3, "Act") == 0)
        p += 2;
    else if (p + 4 <= s.size() && std::isupper(static_cast<unsigned char>(s[p])) && s.compare(p + 1, 3, "Act") == 0)
        p += 1;
    if (s.compare(p, 3, "Act") == 0) p += 3;
    return p < s.size() ? s.substr(p) : s;
}

// ---- The rows ----
struct Setting {
    std::string code;  // "" = default
    int cost = -1;
    int damage = 0;
    bool IsDefault() const { return (code.empty() || code == "default") && cost < 0 && damage == 0; }
};
struct Row {
    std::string family, weapon, attack;
    uint32_t motion = 0;
    bool variant = false;
    Setting use[kUses];
    std::vector<uint32_t> motions;  // an attack row: the motions its blows played
    bool seen = false;              // parried in play
};

std::mutex g_lock;
std::map<std::string, Row> g_rows;
std::atomic<bool> g_dirty{ false };
std::string g_lastKey;
DWORD g_lastTick = 0;
std::string g_lastText;

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "%X", v);
    return b;
}

std::string KeyOf(const std::string& family, const std::string& weapon, const std::string& attack, bool variant, uint32_t motion) {
    return family + "|" + weapon + "|" + attack + "|" + (variant ? Hex(motion) : std::string("*"));
}

Row& Ensure(const std::string& family, const std::string& weapon, const std::string& attack, bool variant, uint32_t motion) {
    const std::string key = KeyOf(family, weapon, attack, variant, motion);
    auto it = g_rows.find(key);
    if (it != g_rows.end()) return it->second;
    Row& row = g_rows[key];
    row.family = family;
    row.weapon = weapon;
    row.attack = attack;
    row.variant = variant;
    row.motion = motion;
    return row;
}

const Row* FindRow(const std::string& key) {
    auto it = g_rows.find(key);
    return it == g_rows.end() ? nullptr : &it->second;
}

std::wstring TablePath() { return logx::DataDir() + L"\\parry_reactions.txt"; }

void Save() {
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        for (const auto& [key, row] : g_rows) {
            bool keep = row.seen || !row.motions.empty();
            for (const Setting& s : row.use) keep = keep || !s.IsDefault();
            if (!keep) continue;
            std::string line = key;
            for (const Setting& s : row.use)
                line += "\t" + (s.code.empty() ? std::string("default") : s.code) + "\t" + std::to_string(s.cost) + "\t" +
                        std::to_string(s.damage);
            line += std::string("\t") + (row.seen ? "1" : "0") + "\t";
            for (size_t k = 0; k < row.motions.size(); ++k) line += (k ? "," : "") + Hex(row.motions[k]);
            lines.push_back(line);
        }
    }
    std::ofstream file(TablePath(), std::ios::trunc | std::ios::binary);
    if (!file) return;
    file << "# RE5 Trainer+ : Parade > Réactions des ennemis (famille|arme|attaque|mouvement, puis RE7 / couteau / hache : réaction coût dégâts)\n";
    for (const std::string& line : lines) file << line << "\n";
}

void Load() {
    std::ifstream file(TablePath(), std::ios::binary);
    if (!file) return;
    std::string line;
    int n = 0;
    std::lock_guard<std::mutex> lock(g_lock);
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f;
        std::stringstream ss(line);
        std::string part;
        while (std::getline(ss, part, '\t')) f.push_back(part);
        if (f.size() < 1 + 3 * kUses) continue;
        std::vector<std::string> k;
        std::stringstream ks(f[0]);
        while (std::getline(ks, part, '|')) k.push_back(part);
        if (k.size() != 4) continue;
        const bool variant = k[3] != "*";
        Row& row = Ensure(k[0], k[1], k[2], variant, variant ? static_cast<uint32_t>(std::strtoul(k[3].c_str(), nullptr, 16)) : 0);
        for (int u = 0; u < kUses; ++u) {
            row.use[u].code = f[1 + 3 * u] == "default" ? "" : f[1 + 3 * u];
            row.use[u].cost = std::clamp(std::atoi(f[2 + 3 * u].c_str()), -1, kCostBreak);
            row.use[u].damage = std::clamp(std::atoi(f[3 + 3 * u].c_str()), 0, 2);
        }
        if (f.size() > 1 + 3 * kUses) row.seen = f[1 + 3 * kUses] == "1";
        if (f.size() > 2 + 3 * kUses) {
            std::stringstream ms(f[2 + 3 * kUses]);
            while (std::getline(ms, part, ','))
                if (!part.empty()) row.motions.push_back(static_cast<uint32_t>(std::strtoul(part.c_str(), nullptr, 16)));
        }
        ++n;
    }
    LOG("parry reactions: %d rows loaded", n);
}

// The reactions offered for a family and a parry: the common ones, the axe counter (a Majini, the axe's parry), the family's own.
std::vector<const Reaction*> ReactionsFor(const FamilyDef* f, int use) {
    std::vector<const Reaction*> out;
    for (const Reaction& r : kCommon) out.push_back(&r);
    if (f && f->majini && use == kAxe) out.push_back(&kAxeCounter);
    if (f && f->majini)
        for (const Reaction& r : kMajini) out.push_back(&r);
    if (f && f->own.list)
        for (size_t k = 0; k < f->own.count; ++k) out.push_back(&f->own.list[k]);
    return out;
}

const Reaction* ReactionByCode(const FamilyDef* f, int use, const std::string& code) {
    if (code.empty() || code == "default") return nullptr;
    for (const Reaction* r : ReactionsFor(f, use))
        if (code == r->code) return r;
    return nullptr;
}

// The rows a blow's settings come from, most precise first.
std::vector<std::string> Chain(const std::string& family, const std::string& weapon, const std::string& attack, bool variant, uint32_t motion,
                               bool weapons) {
    std::vector<std::string> keys;
    std::vector<std::string> ws;
    if (weapons) {
        if (weapon != "*") ws.push_back(weapon);
        ws.push_back("*");
    } else {
        ws.push_back(weapon);
    }
    for (const std::string& w : ws) {
        if (attack != "*") {
            if (variant) keys.push_back(KeyOf(family, w, attack, true, motion));
            keys.push_back(KeyOf(family, w, attack, false, 0));
        }
        keys.push_back(KeyOf(family, w, "*", false, 0));
    }
    return keys;
}

struct Resolved {
    std::string code;
    int cost = -1;
    int damage = 0;
};
Resolved Resolve(const std::vector<std::string>& chain, int use, size_t from = 0) {
    Resolved out;
    bool code = false, cost = false, damage = false;
    for (size_t k = from; k < chain.size(); ++k) {
        const Row* row = FindRow(chain[k]);
        if (!row) continue;
        const Setting& s = row->use[use];
        if (!code && !s.code.empty() && s.code != "default") {
            out.code = s.code;
            code = true;
        }
        if (!cost && s.cost >= 0) {
            out.cost = s.cost;
            cost = true;
        }
        if (!damage && s.damage) {
            out.damage = s.damage;
            damage = true;
        }
    }
    return out;
}

struct Blow {
    std::string family, weapon, attack;
    uint32_t motion = 0;
    bool hasMotion = false;
    const FamilyDef* def = nullptr;
};

Blow Identify(uintptr_t attacker, bool melee, int action) {
    Blow b;
    const char* cls = UnitClassName(attacker);
    const std::string unit = cls ? cls : "?";
    if (melee) {
        b.def = FamilyOfUnit(unit);
        b.family = b.def ? b.def->key : unit;
        if (b.def && b.def->weapons) {
            uintptr_t weapon = 0;
            const char* held = IsMajiniEnemy(attacker) && mem::Read(attacker + 0x1B6C, weapon) && weapon ? UnitClassName(weapon) : nullptr;
            b.weapon = held && std::strncmp(held, "uWp", 3) == 0 ? held : "-";
        }
        uint32_t current = 0;
        const int act = action >= 0 ? action : mem::Read(attacker + 0x10E0, current) ? static_cast<int>(current) : -1;
        b.attack = act >= 0 && act < 0x200 ? AttackKey(ActionClass(attacker, act)) : "?";
        uint32_t motion = 0;
        if (mem::Read(attacker + 0x384, motion)) {
            b.motion = motion;
            b.hasMotion = true;
        }
        return b;
    }
    if (std::strncmp(unit.c_str(), "uWp", 3) == 0) {
        b.family = "projectile";
        b.attack = unit;
    } else if (std::strncmp(unit.c_str(), "uEm", 3) == 0) {
        b.family = "projectile";  // a Majini beyond any blow's reach: what it threw
        b.attack = "thrown";
    } else {
        b.family = "object";
        b.attack = unit;
    }
    b.def = FamilyByKey(b.family);
    return b;
}

std::string AttackName(const FamilyDef* f, const std::string& attack);  // below
std::string FamilyName(const std::string& family);
std::string WeaponName(const std::string& weapon);

// A parried blow: its row (and its variants once two motions were met) kept, shown as the last one.
void Note(const Blow& b) {
    Row& row = Ensure(b.family, b.weapon, b.attack, false, 0);
    if (!row.seen) g_dirty = true;
    row.seen = true;
    std::string last = KeyOf(b.family, b.weapon, b.attack, false, 0);
    if (b.hasMotion) {
        if (std::find(row.motions.begin(), row.motions.end(), b.motion) == row.motions.end()) {
            row.motions.push_back(b.motion);
            g_dirty = true;
        }
        if (row.motions.size() >= 2) {
            const std::vector<uint32_t> motions = row.motions;  // Ensure may move the map's nodes? (no: std::map keeps them)
            for (uint32_t m : motions) Ensure(b.family, b.weapon, b.attack, true, m);
            last = KeyOf(b.family, b.weapon, b.attack, true, b.motion);
        }
    }
    g_lastKey = last;
    g_lastTick = GetTickCount();
    g_lastText = FamilyName(b.family) + (b.weapon.empty() ? "" : " - " + WeaponName(b.weapon)) + " - " + AttackName(b.def, b.attack);
    if (b.hasMotion && row.motions.size() >= 2) {
        const auto it = std::find(row.motions.begin(), row.motions.end(), b.motion);
        g_lastText += " - " + std::string(i18n::Tr("variante")) + " " + std::to_string(it - row.motions.begin() + 1);
    }
}

// ---- Names ----
std::string FamilyName(const std::string& family) {
    if (const FamilyDef* f = FamilyByKey(family)) return i18n::Tr(f->name);
    return family;  // a unit class the catalogue does not know
}

std::string WeaponName(const std::string& weapon) {
    if (weapon == "*") return i18n::Tr("Toutes les armes");
    if (weapon == "-") return i18n::Tr("Mains nues");
    for (const WeaponDef& w : kWeapons)
        if (SameClass(weapon, w.cls)) return w.name ? std::string(i18n::Tr(w.name)) + " (" + w.cls + ")" : std::string(i18n::Tr("Arme")) + " " + w.cls;
    return std::string(i18n::Tr("Arme")) + " " + weapon;
}

std::string AttackName(const FamilyDef* f, const std::string& attack) {
    if (attack == "*") return i18n::Tr("Toutes ses attaques");
    if (attack == "?") return i18n::Tr("Attaque inconnue");
    if (f)
        for (const AttackDef& a : f->attacks)
            if (attack == a.key) return i18n::Tr(a.name);
    if (f && f->weapons)  // a Majini group of a weapon: the Majini's names
        for (const AttackDef& a : MajiniAttacks())
            if (attack == a.key) return i18n::Tr(a.name);
    return attack;
}

}  // namespace

bool ActionIs(const char* actionClass, const char* key) { return actionClass && key && AttackKey(actionClass) == key; }

Plan PlanFor(uintptr_t attacker, bool melee, int action, int use, bool record) {
    Plan plan;
    if (!attacker || use < 0 || use >= kUses) return plan;
    const Blow b = Identify(attacker, melee, action);
    std::lock_guard<std::mutex> lock(g_lock);
    if (record) Note(b);
    const Row* row = FindRow(KeyOf(b.family, b.weapon, b.attack, false, 0));
    const bool variant = b.hasMotion && row && row->motions.size() >= 2;
    const Resolved r = Resolve(Chain(b.family, b.weapon, b.attack, variant, b.motion, b.def && b.def->weapons), use);
    plan.reaction = ReactionByCode(b.def, use, r.code);
    plan.cost = r.cost;
    plan.damage = r.damage;
    if (record)
        LOG("parry reactions: %s | %s | %s | %X (use %d): %s, cost %d, damage %d", b.family.c_str(), b.weapon.c_str(), b.attack.c_str(),
            b.motion, use, plan.reaction ? plan.reaction->code : "default", plan.cost, plan.damage);
    return plan;
}

namespace {

// ---- The sub-tab ----
char g_filter[64] = {};
bool g_onlySeen = false;
std::string g_openFamily;  // "Voir" on the last parry: that family's header opened

bool Matches(const std::string& text) {
    if (!g_filter[0]) return true;
    std::string a = text, b = g_filter;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return a.find(b) != std::string::npos;
}

const char* const kDamage[3] = { N_("Dégâts : défaut"), N_("Dégâts : oui"), N_("Dégâts : non") };

// One parry's cell: its reaction, its durability cost, the riposte's damage; "Par défaut" shows what it takes from the rows above.
bool DrawUse(Row& row, const FamilyDef* f, int use) {
    bool changed = false;
    Setting& s = row.use[use];
    const std::vector<std::string> chain =
        Chain(row.family, row.weapon, row.attack, row.variant, row.motion, f && f->weapons);
    const Resolved above = Resolve(chain, use, 1);
    const Reaction* current = ReactionByCode(f, use, s.code);
    const Reaction* inherited = ReactionByCode(f, use, above.code);
    std::string preview = current ? i18n::Tr(current->label)
                                  : inherited ? std::string(i18n::Tr("Par défaut")) + " (" + i18n::Tr(inherited->label) + ")"
                                              : std::string(i18n::Tr("Par défaut"));
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##reaction", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (const Reaction* r : ReactionsFor(f, use)) {
            const bool selected = current ? current == r : r->kind == Kind::Default;
            if (ImGui::Selectable(i18n::Tr(r->label), selected)) {
                s.code = r->kind == Kind::Default ? "" : r->code;
                changed = true;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    // A slider from 0 to "casse l'arme" (kCostBreak, far right; user, 2026-11-29: "the top of the slider reaches a break"), logarithmic (the
    // usual costs, a few units to a hundred, take most of it); a click without dragging types a number. No "défaut" (user: "default is
    // useless, the base game has no durability"): a row never set shows the wear it gives - the row above's, else the parry's own (the knife
    // parry's "Durabilité du couteau" wear, the axe's too; none for the RE7 guard) - and becomes its own once moved.
    ImGui::SetNextItemWidth(130.0f);
    const int given = above.cost >= 0 ? above.cost : use == kRe7 ? 0 : static_cast<int>(std::lround(KnifeParryWearNormal()));
    int cost = std::clamp(s.cost >= 0 ? s.cost : given, 0, kCostBreak);
    const std::string format = cost >= kCostBreak ? std::string(i18n::Tr("usure")) + " : " + i18n::Tr("casse l'arme")
                                                  : std::string(i18n::Tr("usure")) + " %d";
    const ImGuiID costId = ImGui::GetID("##cost");
    const bool typing = ImGui::TempInputIsActive(costId);
    const int before = cost;
    bool costChanged = ImGui::SliderInt("##cost", &cost, 0, kCostBreak, format.c_str(),
                                        ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    float typed = static_cast<float>(cost);
    if (widgets::detail::ClickToType(costId, typing, static_cast<float>(before), typed)) {
        cost = static_cast<int>(typed);
        costChanged = true;
    }
    if (costChanged) {
        s.cost = std::clamp(cost, 0, kCostBreak);
        changed = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", i18n::Tr("Points de durabilité du couteau (ou de la hache) que la parade retire, de 0 (aucune usure) à « casse "
                                         "l'arme » tout à droite : la parade casse l'arme à coup sûr, sauf si sa durabilité est infinie. "
                                         "Une ligne jamais réglée montre l'usure qu'elle donne : celle de la ligne au-dessus, sinon celle "
                                         "de la parade (Durabilité du couteau). Un clic sans glisser pour taper un nombre (3001 = casse "
                                         "l'arme)."));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const int shown = s.damage ? s.damage : 0;
    if (ImGui::BeginCombo("##damage", i18n::Tr(kDamage[shown]))) {
        for (int k = 0; k < 3; ++k)
            if (ImGui::Selectable(i18n::Tr(kDamage[k]), k == s.damage)) {
                s.damage = k;
                changed = true;
            }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", i18n::Tr("Les dégâts de la riposte sur l'ennemi. Défaut : ceux de la parade (la parade parfaite seulement sur "
                                         "un ennemi à mains nues, une saisie parée au couteau les dégâts du couteau ; rien quand la "
                                         "réaction est « Ignoré »). Oui : toujours (ceux de la parade parfaite de la Mêlée libre, ou du "
                                         "couteau sur une saisie). Non : jamais."));
    return changed;
}

void DrawRow(Row& row, const FamilyDef* f, const std::string& label, bool& changed) {
    ImGui::TableNextRow();
    const std::string key = KeyOf(row.family, row.weapon, row.attack, row.variant, row.motion);
    const bool last = key == g_lastKey && g_lastTick;
    if (last) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImVec4(0.55f, 0.40f, 0.05f, 0.45f)));
    ImGui::PushID(key.c_str());
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    if (row.variant) ImGui::Indent(14.0f);
    ImGui::TextUnformatted(label.c_str());
    if (row.variant) ImGui::Unindent(14.0f);
    if (!row.seen && !row.variant && row.attack != "*") {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", i18n::Tr("(pas encore parée)"));
    }
    for (int use = 0; use < kUses; ++use) {
        ImGui::TableSetColumnIndex(1 + use);
        ImGui::PushID(use);
        changed = DrawUse(row, f, use) || changed;
        ImGui::PopID();
    }
    ImGui::PopID();
}

// An attack row and its variants.
void DrawAttack(const std::string& family, const std::string& weapon, const std::string& attack, const FamilyDef* f, bool& changed) {
    Row& row = Ensure(family, weapon, attack, false, 0);
    const std::string name = AttackName(f, attack);
    if (g_onlySeen && !row.seen && attack != "*") return;
    DrawRow(row, f, name, changed);
    if (row.motions.size() < 2) return;
    for (size_t k = 0; k < row.motions.size(); ++k) {
        Row& v = Ensure(family, weapon, attack, true, row.motions[k]);
        char label[96];
        std::snprintf(label, sizeof(label), "%s %u (%s 0x%X)", i18n::Tr("variante"), static_cast<unsigned>(k + 1), i18n::Tr("mouv."),
                      static_cast<unsigned>(row.motions[k] & 0xFFFF));
        DrawRow(v, f, std::string("> ") + label, changed);
    }
}

bool BeginRows(const char* id) {
    if (!ImGui::BeginTable(id, 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersOuter |
                                      ImGuiTableFlags_SizingStretchProp))
        return false;
    ImGui::TableSetupColumn(i18n::Tr("Attaque"), ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn(i18n::Tr("Parade RE7 (garde de Wesker)"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(i18n::Tr("Parade au couteau"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(i18n::Tr("Parade au couteau avec la hache"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableHeadersRow();
    return true;
}

// The attacks of a family (a weapon's group for the Majini): "Toutes ses attaques", the catalogue's, the ones met.
void DrawGroup(const std::string& family, const std::string& weapon, const FamilyDef* f, bool catalogue, bool& changed) {
    std::vector<std::string> attacks;
    if (catalogue && f)
        for (const AttackDef& a : f->attacks) attacks.push_back(a.key);
    for (const auto& [key, row] : g_rows)
        if (row.family == family && row.weapon == weapon && !row.variant && row.attack != "*" &&
            std::find(attacks.begin(), attacks.end(), row.attack) == attacks.end())
            attacks.push_back(row.attack);
    const std::string id = family + "|" + weapon;
    if (!BeginRows(id.c_str())) return;
    DrawAttack(family, weapon, "*", f, changed);
    for (const std::string& a : attacks)
        if (Matches(AttackName(f, a)) || Matches(FamilyName(family)) || Matches(WeaponName(weapon))) DrawAttack(family, weapon, a, f, changed);
    ImGui::EndTable();
    // A weapon's group: an attack added by hand (the Majini's list), before it is met.
    if (f && f->weapons && weapon != "*") {
        ImGui::SetNextItemWidth(320.0f);
        if (ImGui::BeginCombo(("##add" + id).c_str(), i18n::Tr("Ajouter une attaque à cette arme..."))) {
            for (const AttackDef& a : MajiniAttacks()) {
                if (std::find(attacks.begin(), attacks.end(), a.key) != attacks.end()) continue;
                if (ImGui::Selectable(i18n::Tr(a.name))) {
                    Ensure(family, weapon, a.key, false, 0);
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
    }
}

void DrawFamily(const std::string& family, const FamilyDef* f, bool& changed) {
    const std::string name = FamilyName(family);
    if (g_openFamily == family) {
        ImGui::SetNextItemOpen(true);
        ImGui::SetScrollHereY(0.0f);
    }
    if (!ImGui::CollapsingHeader((name + "##fam" + family).c_str())) return;
    if (g_openFamily == family) g_openFamily.clear();
    ImGui::PushID(family.c_str());
    if (f && f->units[0]) ImGui::TextDisabled("%s %s", i18n::Tr("Classes du jeu :"), f->units);
    if (!f || !f->weapons) {
        DrawGroup(family, f && f->weapons ? "*" : "", f, true, changed);
        ImGui::PopID();
        return;
    }
    // The Majini by weapon: every weapon first, bare hands, the known weapons, the others met.
    std::vector<std::string> weapons = { "*", "-" };
    for (const WeaponDef& w : kWeapons) weapons.push_back(w.cls);
    for (const auto& [key, row] : g_rows)
        if (row.family == family && !row.weapon.empty() &&
            std::find_if(weapons.begin(), weapons.end(), [&](const std::string& w) { return SameClass(w, row.weapon.c_str()); }) == weapons.end())
            weapons.push_back(row.weapon);
    for (const std::string& w : weapons) {
        bool met = false;
        for (const auto& [key, row] : g_rows) met = met || (row.family == family && SameClass(row.weapon, w.c_str()) && row.seen);
        const std::string label = WeaponName(w) + (met ? "" : std::string("  ") + i18n::Tr("(pas encore rencontrée)"));
        if (g_lastTick && g_lastKey.rfind(family + "|" + w + "|", 0) == 0 && g_openFamily.empty()) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        if (ImGui::TreeNode((label + "##w" + w).c_str())) {
            DrawGroup(family, w, f, w == "*", changed);
            ImGui::TreePop();
        }
    }
    ImGui::PopID();
}

}  // namespace

void DrawTab() {
    ImGui::TextWrapped("%s", i18n::Tr("Pour chaque ennemi et chacune de ses attaques (les Majini selon l'arme qu'ils tiennent, les projectiles "
                                      "selon leur type) : la réaction que provoquent la parade RE7 (garde de Wesker), la parade au couteau "
                                      "et la parade au couteau faite avec une hache de RE9, la durabilité qu'elles coûtent et les dégâts "
                                      "de la riposte. « Par défaut » reprend la ligne au-dessus (la variante son attaque, une arme ses "
                                      "« Toutes ses attaques », puis « Toutes les armes »), sinon les réactions par défaut plus bas. Une "
                                      "attaque qui joue plusieurs mouvements reçoit une ligne par variante dès que deux ont été parées ; la "
                                      "dernière attaque parée est surlignée. La parade RE6 garde ses propres réglages."));
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (g_lastTick) {
            ImGui::Text("%s %s", i18n::Tr("Dernière attaque parée :"), g_lastText.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(i18n::Tr("Voir"))) {
                const size_t bar = g_lastKey.find('|');
                g_openFamily = g_lastKey.substr(0, bar);
            }
        } else {
            ImGui::TextDisabled("%s", i18n::Tr("Dernière attaque parée : aucune pour l'instant."));
        }
    }
    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##filter", i18n::Tr("Chercher un ennemi, une arme, une attaque"), g_filter, sizeof(g_filter));
    ImGui::SameLine();
    ImGui::Checkbox(i18n::Tr("Seulement les attaques déjà parées"), &g_onlySeen);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        std::vector<std::string> shown;
        for (const FamilyDef& f : Families()) {
            shown.push_back(f.key);
            bool any = Matches(FamilyName(f.key));
            if (!any)
                for (const AttackDef& a : f.attacks) any = any || Matches(i18n::Tr(a.name));
            if (!any && f.weapons)
                for (const AttackDef& a : MajiniAttacks()) any = any || Matches(i18n::Tr(a.name));
            if (!any && f.weapons)
                for (const WeaponDef& w : kWeapons) any = any || Matches(WeaponName(w.cls));
            if (any) DrawFamily(f.key, &f, changed);
        }
        // Families the catalogue does not know (by their unit class), met in play.
        std::set<std::string> others;
        for (const auto& [key, row] : g_rows)
            if (std::find(shown.begin(), shown.end(), row.family) == shown.end()) others.insert(row.family);
        for (const std::string& o : others)
            if (Matches(o)) DrawFamily(o, nullptr, changed);
    }
    if (changed) g_dirty = true;
}

void Register() {
    Load();
    // Saved from the render thread (a parry only marks it).
    OnFrame([] {
        static DWORD last = 0;
        if (!g_dirty.load(std::memory_order_relaxed) || GetTickCount() - last < 1000) return;
        last = GetTickCount();
        g_dirty = false;
        Save();
    });
}

}  // namespace parry_reactions
}  // namespace features
